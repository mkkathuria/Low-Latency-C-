#include "book_processor.hpp"
#include <iostream>
#include <cassert>

// ---------------------------------------------------------------------------
// We test four scenarios that cover every real-world case:
//
//   Scenario 1: Normal flow — snapshot then contiguous incrementals
//   Scenario 2: Incrementals arrive BEFORE snapshot (startup race)
//   Scenario 3: Gap in incrementals → triggers snapshot recovery
//   Scenario 4: Two snapshots arrive — newer one wins
// ---------------------------------------------------------------------------

static void separator(const char* title) {
    std::cout << "\n========================================\n";
    std::cout << "  " << title << "\n";
    std::cout << "========================================\n";
}

// ---------------------------------------------------------------------------
// Scenario 1: Normal happy path
//
// Exchange sends:  Snapshot@5, Inc@6, Inc@7, Inc@8
//
// Expected:
//   Snapshot sets base state.
//   Each incremental applies its delta in order.
//   Final state = snapshot + sum of all deltas.
// ---------------------------------------------------------------------------
static void scenario_normal_flow() {
    separator("Scenario 1: Normal flow");

    BookProcessor bp;

    // Simulate exchange: snapshot arrives first, then incrementals.
    bp.snap_queue.push({ .seq=5, .bid=100.00, .ask=100.05, .size=500 });
    bp.inc_queue .push({ .seq=6, .bid_delta=+0.05, .ask_delta=+0.05, .size_delta=-100 });
    bp.inc_queue .push({ .seq=7, .bid_delta=+0.05, .ask_delta=+0.05, .size_delta=+200 });
    bp.inc_queue .push({ .seq=8, .bid_delta=-0.10, .ask_delta=-0.10, .size_delta=0    });

    bp.drain();

    const Book& b = bp.get_book();
    assert(b.valid);
    assert(b.last_seq == 8);

    // bid:  100.00 + 0.05 + 0.05 - 0.10 = 100.00
    // ask:  100.05 + 0.05 + 0.05 - 0.10 = 100.05
    // size: 500    - 100  + 200  + 0     = 600
    std::cout << "\nFinal book: bid=" << b.bid
              << " ask=" << b.ask
              << " size=" << b.size
              << " valid=" << b.valid << "\n";

    assert(std::abs(b.bid  - 100.00) < 0.001);
    assert(std::abs(b.ask  - 100.05) < 0.001);
    assert(b.size == 600);
    std::cout << "[PASS]\n";
}

// ---------------------------------------------------------------------------
// Scenario 2: Incrementals arrive BEFORE snapshot
//
// This happens at startup, or after reconnecting to the feed.
// The incremental channel starts streaming immediately.
// The snapshot channel takes a moment to respond.
//
// Exchange sends:  Inc@1, Inc@2, Inc@3  (before snapshot)
//                  Snapshot@3           (snapshot taken at seq=3)
//                  Inc@4, Inc@5         (after snapshot)
//
// Expected:
//   Inc@1, Inc@2, Inc@3 are BUFFERED (no base state yet).
//   Snapshot@3 arrives → apply snapshot.
//   Replay buffer: Inc@1,@2,@3 are seq <= 3 → DISCARD (baked into snapshot).
//   Inc@4, Inc@5 apply normally.
// ---------------------------------------------------------------------------
static void scenario_incs_before_snapshot() {
    separator("Scenario 2: Incrementals arrive before snapshot");

    BookProcessor bp;

    // These arrive before any snapshot — must be buffered, not applied.
    bp.inc_queue.push({ .seq=1, .bid_delta=+1.0, .ask_delta=+1.0, .size_delta=100 });
    bp.inc_queue.push({ .seq=2, .bid_delta=+1.0, .ask_delta=+1.0, .size_delta=100 });
    bp.inc_queue.push({ .seq=3, .bid_delta=+1.0, .ask_delta=+1.0, .size_delta=100 });

    // Snapshot arrives — it already reflects seq 1,2,3.
    // bid=103, ask=103.05, size=800 = starting state + all three deltas applied.
    bp.snap_queue.push({ .seq=3, .bid=103.00, .ask=103.05, .size=800 });

    // These arrive after the snapshot — valid, should apply.
    bp.inc_queue.push({ .seq=4, .bid_delta=+0.05, .ask_delta=+0.05, .size_delta=-50 });
    bp.inc_queue.push({ .seq=5, .bid_delta=+0.05, .ask_delta=+0.05, .size_delta=-50 });

    bp.drain();

    const Book& b = bp.get_book();
    assert(b.valid);
    assert(b.last_seq == 5);

    // bid:  103.00 + 0.05 + 0.05 = 103.10
    // size: 800    - 50   - 50   = 700
    std::cout << "\nFinal book: bid=" << b.bid
              << " ask=" << b.ask
              << " size=" << b.size << "\n";

    assert(std::abs(b.bid - 103.10) < 0.001);
    assert(b.size == 700);
    std::cout << "[PASS]\n";
}

// ---------------------------------------------------------------------------
// Scenario 3: Gap in incrementals → recovery via snapshot
//
// Exchange sends:  Snapshot@10, Inc@11, Inc@12,  (Inc@13 LOST),  Inc@14
//
// Inc@13 is lost — packet dropped, network glitch, whatever.
// We receive Inc@14 but last_seq=12 so we expect 13. GAP!
//
// Expected:
//   Snapshot@10 + Inc@11 + Inc@12 applied normally.
//   Inc@14 arrives → gap detected → book marked INVALID.
//   Inc@14 buffered.
//   Recovery snapshot arrives at seq=14 → apply.
//   Buffered Inc@14: seq <= 14 → discard (baked in).
//   Inc@15 applies normally.
// ---------------------------------------------------------------------------
static void scenario_gap_recovery() {
    separator("Scenario 3: Gap detection and snapshot recovery");

    BookProcessor bp;

    bp.snap_queue.push({ .seq=10, .bid=200.00, .ask=200.10, .size=1000 });
    bp.inc_queue .push({ .seq=11, .bid_delta=+0.10, .ask_delta=+0.10, .size_delta=0 });
    bp.inc_queue .push({ .seq=12, .bid_delta=+0.10, .ask_delta=+0.10, .size_delta=0 });
    // seq=13 intentionally missing — simulates packet loss

    // seq=14 arrives — consumer will detect the gap (expected 13, got 14).
    bp.inc_queue.push({ .seq=14, .bid_delta=+0.10, .ask_delta=+0.10, .size_delta=0 });

    bp.drain();

    // At this point book should be INVALID — gap was detected.
    assert(!bp.get_book().valid);
    std::cout << "\nBook correctly marked invalid after gap.\n";

    // Now the recovery snapshot arrives.
    // In reality this is triggered by a snapshot request we'd have sent.
    // The snapshot at seq=14 reflects the full state including the lost seq=13.
    bp.snap_queue.push({ .seq=14, .bid=200.40, .ask=200.50, .size=1000 });

    // More incrementals after recovery.
    bp.inc_queue.push({ .seq=15, .bid_delta=+0.10, .ask_delta=+0.10, .size_delta=0 });

    bp.drain();

    const Book& b = bp.get_book();
    assert(b.valid);
    assert(b.last_seq == 15);

    // bid: 200.40 + 0.10 = 200.50
    std::cout << "\nFinal book after recovery: bid=" << b.bid
              << " ask=" << b.ask
              << " valid=" << b.valid << "\n";

    assert(std::abs(b.bid - 200.50) < 0.001);
    std::cout << "[PASS]\n";
}

// ---------------------------------------------------------------------------
// Scenario 4: Two snapshots arrive — newer one must win
//
// Exchange sometimes sends multiple overlapping snapshots (e.g. from
// different servers, or a retry). Whichever has the higher seq is newer.
//
// Exchange sends:  Snapshot@20, Snapshot@25, Inc@26
//
// Expected:
//   Snapshot@20 applied.
//   Snapshot@25 applied (supersedes @20, even though book was valid).
//   Inc@26 applies from base of @25.
//
// Note: in our implementation this works automatically because we always
// apply any snapshot we receive, regardless of current book state.
// ---------------------------------------------------------------------------
static void scenario_double_snapshot() {
    separator("Scenario 4: Two snapshots — newer wins");

    BookProcessor bp;

    // First snapshot.
    bp.snap_queue.push({ .seq=20, .bid=300.00, .ask=300.10, .size=2000 });
    bp.drain();

    assert(bp.get_book().valid);
    assert(bp.get_book().last_seq == 20);
    std::cout << "\nAfter first snapshot: bid=" << bp.get_book().bid << "\n";

    // Second (newer) snapshot arrives — maybe from a backup feed or correction.
    bp.snap_queue.push({ .seq=25, .bid=305.00, .ask=305.10, .size=1500 });
    bp.inc_queue .push({ .seq=26, .bid_delta=+0.05, .ask_delta=+0.05, .size_delta=0 });

    bp.drain();

    const Book& b = bp.get_book();
    assert(b.valid);
    assert(b.last_seq == 26);

    // bid: 305.00 + 0.05 = 305.05
    std::cout << "After second snapshot + Inc@26: bid=" << b.bid << "\n";
    assert(std::abs(b.bid - 305.05) < 0.001);
    std::cout << "[PASS]\n";
}

int main() {
    scenario_normal_flow();
    scenario_incs_before_snapshot();
    scenario_gap_recovery();
    scenario_double_snapshot();

    std::cout << "\n\nAll scenarios passed.\n";
    return 0;
}
