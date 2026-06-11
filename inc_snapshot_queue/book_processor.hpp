#pragma once
#include "types.hpp"
#include <vector>
#include <algorithm>
#include <cmath>
#include <iostream>

// ---------------------------------------------------------------------------
// BookProcessor
// ---------------------------------------------------------------------------
// This is the CONSUMER side. It runs on a single thread and processes
// both incremental and snapshot updates coming from the feed.
//
// The two queues:
//   inc_queue   — high-frequency, every price change comes through here
//   snap_queue  — low-frequency, only on startup or after a gap
//
// The tricky part: snapshots and incrementals are published on SEPARATE
// channels by the exchange. The incremental feed never stops, even while
// a snapshot is being sent. So by the time you receive a snapshot at seq=100,
// you may already have incrementals for seq=101, 102, 103 sitting in the
// inc_queue. Those are VALID and must be applied after the snapshot.
// ---------------------------------------------------------------------------

class BookProcessor {
public:
    // The two separate channels.
    // Size 1024 for incrementals (high volume), size 4 for snapshots (rare).
    MPSCQueue<Incremental, 1024> inc_queue;
    MPSCQueue<Snapshot,    4>    snap_queue;

private:
    Book book;

    // ---------------------------------------------------------------------------
    // Gap recovery state
    // ---------------------------------------------------------------------------
    // When we detect a gap (missed a seq number), we:
    //   1. Stop applying incrementals (they'd give wrong state).
    //   2. Set waiting_for_snapshot = true.
    //   3. Buffer any incrementals that arrive while waiting.
    //   4. When snapshot arrives, apply it, then replay buffered incrementals
    //      that have seq > snapshot.seq (they're valid post-snapshot data).
    // ---------------------------------------------------------------------------
    bool waiting_for_snapshot = true;   // start true: need snapshot before anything

    // Incrementals that arrived while we were waiting for a snapshot.
    // We keep them because some may be valid (seq > snapshot.seq).
    std::vector<Incremental> buffered_incs;

    // ---------------------------------------------------------------------------
    // apply_snapshot
    // ---------------------------------------------------------------------------
    // Resets the book to the state described by the snapshot, then replays
    // any buffered incrementals that are newer than the snapshot.
    // ---------------------------------------------------------------------------
    void apply_snapshot(const Snapshot& snap) {
        std::cout << "  [SNAP] Applying snapshot @ seq=" << snap.seq
                  << "  bid=" << snap.bid
                  << "  ask=" << snap.ask
                  << "  size=" << snap.size << "\n";

        // Reset book state to the snapshot's values.
        book.bid      = snap.bid;
        book.ask      = snap.ask;
        book.size     = snap.size;
        book.last_seq = snap.seq;
        book.valid    = true;

        // We're no longer waiting — we have a valid base state.
        waiting_for_snapshot = false;

        // ---------------------------------------------------------------------------
        // Replay buffered incrementals
        // ---------------------------------------------------------------------------
        // While we were waiting for this snapshot, incrementals kept arriving.
        // Some of them have seq <= snap.seq → already baked into snapshot, DISCARD.
        // Some of them have seq >  snap.seq → valid new updates, APPLY IN ORDER.
        //
        // Example:
        //   snap.seq = 100
        //   buffered: Inc@98, Inc@99, Inc@101, Inc@102, Inc@103
        //   → discard 98, 99 (already in snapshot)
        //   → apply 101, 102, 103 IF they are contiguous from 100
        // ---------------------------------------------------------------------------

        // Sort buffered incrementals by seq so we can apply them in order.
        // (They may have arrived out of order if pushed from multiple threads.)
        std::sort(buffered_incs.begin(), buffered_incs.end(),
                  [](const Incremental& a, const Incremental& b){
                      return a.seq < b.seq;
                  });

        for (const auto& inc : buffered_incs) {
            // Discard anything at or before the snapshot.
            if (inc.seq <= snap.seq) {
                std::cout << "    [REPLAY] Discarding stale Inc@" << inc.seq
                          << " (already in snapshot)\n";
                continue;
            }

            // Check for gap in the replay sequence.
            // If Inc@102 arrives but last_seq=100, we missed Inc@101.
            // Even in replay we can't skip — the state would be wrong.
            if (inc.seq != book.last_seq + 1) {
                std::cout << "    [REPLAY] Gap in buffered incs! "
                          << "expected=" << book.last_seq + 1
                          << " got=" << inc.seq
                          << " — requesting another snapshot\n";
                // The buffer itself has a gap. Need another snapshot.
                // In practice you'd trigger another snapshot request here.
                waiting_for_snapshot = true;
                buffered_incs.clear();
                return;
            }

            // Apply this incremental — it's valid and contiguous.
            apply_incremental_to_book(inc);
        }

        buffered_incs.clear();
    }

    // ---------------------------------------------------------------------------
    // apply_incremental_to_book
    // ---------------------------------------------------------------------------
    // Actually mutates the book state. Separated so it can be called both
    // from the normal processing path and the buffered-replay path.
    // ---------------------------------------------------------------------------
    void apply_incremental_to_book(const Incremental& inc) {
        book.bid      += inc.bid_delta;
        book.ask      += inc.ask_delta;
        book.size     += inc.size_delta;
        book.last_seq  = inc.seq;

        std::cout << "  [INC ] Applied Inc@" << inc.seq
                  << "  bid=" << book.bid
                  << "  ask=" << book.ask
                  << "  size=" << book.size << "\n";
    }

public:
    // ---------------------------------------------------------------------------
    // process_one  —  call this in a tight loop on the consumer thread
    // ---------------------------------------------------------------------------
    // The priority order is critical:
    //   1. Check snapshot queue FIRST — a snapshot makes all old incs irrelevant.
    //   2. Then process incrementals.
    //
    // Why check snapshot first?
    //   Imagine the inc_queue has 500 stale incrementals backed up, and a fresh
    //   snapshot just arrived. If we process incs first, we waste 500 operations
    //   on data that the snapshot will overwrite anyway. In HFT, that latency
    //   matters — we'd be making trading decisions on stale state.
    // ---------------------------------------------------------------------------
    void process_one() {
        // ---- PRIORITY 1: Snapshot ----
        if (auto snap = snap_queue.try_pop()) {
            // A snapshot arrived.
            // If we were waiting for one — great, apply it.
            // If we weren't waiting — still apply it! A new snapshot is always
            // more authoritative than any incremental state we've built up.
            // (The exchange may have corrected an error in the feed.)
            apply_snapshot(*snap);
            return;  // return immediately: don't process incs this tick,
                     // let the caller loop back so snapshot takes full effect
        }

        // ---- PRIORITY 2: Incremental ----
        if (auto inc = inc_queue.try_pop()) {

            // If we don't have a valid base state yet, we cannot apply incrementals.
            // We don't know what we're incrementing FROM.
            if (waiting_for_snapshot) {
                // Buffer it. It might be valid after the snapshot arrives
                // (if its seq > snapshot.seq).
                std::cout << "  [INC ] Buffering Inc@" << inc->seq
                          << " (waiting for snapshot)\n";
                buffered_incs.push_back(*inc);
                return;
            }

            // Gap detection: is this incremental the one we expect?
            // last_seq=100, we expect seq=101. If we get seq=103, we missed 101+102.
            if (inc->seq != book.last_seq + 1) {

                if (inc->seq <= book.last_seq) {
                    // Duplicate or old message. The exchange sometimes resends.
                    // Simply discard — do NOT apply, it would corrupt state.
                    std::cout << "  [INC ] Discarding duplicate Inc@" << inc->seq
                              << " (already applied up to " << book.last_seq << ")\n";
                    return;
                }

                // seq > last_seq + 1: genuine gap.
                std::cout << "  [GAP] Gap detected! expected="
                          << book.last_seq + 1 << " got=" << inc->seq
                          << " — marking book invalid, buffering, requesting snapshot\n";

                // Mark book invalid immediately.
                // Trading logic must check book.valid before using prices.
                book.valid           = false;
                waiting_for_snapshot = true;

                // Buffer this incremental — it may be valid after snapshot arrives.
                buffered_incs.push_back(*inc);

                // In a real system you'd send a retransmission request or
                // subscribe to the snapshot channel here.
                return;
            }

            // Happy path: seq is exactly what we expected. Apply it.
            apply_incremental_to_book(*inc);
        }
    }

    // Drain everything currently in both queues.
    // Runs until several consecutive iterations produce no progress.
    // We need multiple quiet iterations because process_one() returns early
    // after a snapshot (to re-prioritise the snapshot channel next loop),
    // and buffered-inc replay may unlock more work on the very next call.
    void drain() {
        int quiet = 0;
        while (quiet < 8) {
            SeqNum before     = book.last_seq;
            bool   was_valid  = book.valid;
            process_one();
            bool changed = (book.last_seq != before) || (book.valid != was_valid);
            quiet = changed ? 0 : quiet + 1;
        }
    }

    const Book& get_book() const { return book; }
};
