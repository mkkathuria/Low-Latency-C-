#pragma once
#include <atomic>
#include <optional>
#include <thread>
#include <cstddef>

// ---------------------------------------------------------------------------
// MARKET DATA TYPES
// ---------------------------------------------------------------------------

// Every message from the feed has a sequence number.
// Sequence numbers are strictly increasing integers: 1, 2, 3, 4 ...
// If you receive seq=5 but your last processed was seq=3, you have a GAP.
// A gap means you MISSED seq=4 and your state is now unreliable.
using SeqNum = uint64_t;

// An incremental update = "something changed, apply this delta"
// Example: "AAPL best bid moved from 150.00 to 150.05"
// You MUST apply incrementals IN ORDER. Out-of-order = wrong state.
struct Incremental {
    SeqNum seq;         // which sequence number this update is
    double bid_delta;   // how much the bid changed  (e.g. +0.05)
    double ask_delta;   // how much the ask changed
    int    size_delta;  // how much the size changed
};

// A snapshot = "forget everything you know, here is the FULL current state"
// Example: "AAPL: bid=150.10, ask=150.15, size=500 as of seq=100"
// After applying a snapshot at seq=N, you should only apply incrementals
// with seq > N. Everything before N is already baked into the snapshot.
struct Snapshot {
    SeqNum seq;         // the seq at which this snapshot was taken
    double bid;         // complete current bid price
    double ask;         // complete current ask price
    int    size;        // complete current size
};

// The "book" is the current state of the instrument we're tracking.
// In real HFT this would be a full order book, but a single price level
// is enough to illustrate the logic.
struct Book {
    SeqNum last_seq = 0;      // last sequence number we successfully applied
    double bid      = 0.0;
    double ask      = 0.0;
    int    size     = 0;
    bool   valid    = false;  // false = we haven't received a snapshot yet,
                              // do NOT trade on this data
};

// ---------------------------------------------------------------------------
// SIMPLE MPSC RING BUFFER  (Multiple Producer Single Consumer)
// ---------------------------------------------------------------------------
// We use MPSC (not MPMC) because:
//   - Multiple feed handler threads PUSH updates (producers)
//   - ONE consumer thread processes the book (consumer)
// This lets the consumer use a plain load instead of a CAS — faster.
//
// This is a stripped-down version without the sequence-number technique
// because MPSC doesn't need it: only one consumer, so no consumer-side race.
// ---------------------------------------------------------------------------

template<typename T, size_t N>
class MPSCQueue {
    static_assert((N & (N-1)) == 0, "N must be power of 2");

    // Each slot: data + a "ready" flag telling the consumer it's written.
    // We use a sequence number (not bool) to distinguish laps.
    struct alignas(64) Slot {
        std::atomic<size_t> seq{0};
        T data;
    };

    Slot buffer[N];

    alignas(64) std::atomic<size_t> write_pos{0};  // producers race on this
    alignas(64) size_t read_pos{0};                // ONLY consumer touches this
                                                   // so plain size_t, no atomic needed

public:
    MPSCQueue() {
        for (size_t i = 0; i < N; i++)
            buffer[i].seq.store(i, std::memory_order_relaxed);
    }

    // Called by producer threads. Returns false if queue full.
    bool try_push(const T& item) {
        size_t pos = write_pos.load(std::memory_order_relaxed);
        for (;;) {
            Slot& slot = buffer[pos & (N-1)];
            size_t seq = slot.seq.load(std::memory_order_acquire);
            auto diff  = (ptrdiff_t)seq - (ptrdiff_t)pos;

            if (diff == 0) {
                // Slot free. Race other producers for it.
                if (write_pos.compare_exchange_weak(pos, pos+1,
                        std::memory_order_relaxed, std::memory_order_relaxed)) {
                    slot.data = item;
                    slot.seq.store(pos + 1, std::memory_order_release);
                    return true;
                }
            } else if (diff < 0) {
                return false;  // full
            } else {
                pos = write_pos.load(std::memory_order_relaxed);
            }
        }
    }

    // Called ONLY by the single consumer thread.
    std::optional<T> try_pop() {
        size_t pos  = read_pos;   // plain read — only we write read_pos
        Slot&  slot = buffer[pos & (N-1)];

        // Wait for producer to finish writing this slot.
        // seq == pos+1 means "producer wrote here and signalled done".
        size_t seq = slot.seq.load(std::memory_order_acquire);
        if (seq != pos + 1)
            return std::nullopt;   // not written yet → queue empty

        T item = slot.data;

        // Advance seq by N: tells producers this slot is free for the next lap.
        slot.seq.store(pos + N, std::memory_order_release);
        read_pos++;
        return item;
    }

    void push(const T& item) {
        while (!try_push(item)) std::this_thread::yield();
    }
};
