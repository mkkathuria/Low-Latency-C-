#pragma once
// =============================================================================
// ring_buffer.h — Lock-free SPSC Ring Buffer in Shared Memory
//
// WHAT IS A RING BUFFER?
//   An array of N slots used as a circular queue. Two indices track position:
//   - write_idx: next slot the producer will write to
//   - read_idx:  next slot the consumer will read from
//
//   The buffer is:
//     - FULL  when write_idx - read_idx == N  (producer is N ahead of consumer)
//     - EMPTY when write_idx == read_idx       (producer hasn't written anything new)
//
//   Indices NEVER wrap around (they grow forever as uint64_t). To find the actual
//   array slot we use: index & (N-1). This works only if N is a power of 2.
//
// WHAT IS SPSC?
//   Single Producer, Single Consumer. Exactly ONE thread/process writes, exactly
//   ONE thread/process reads. This constraint is the key to lock-freedom:
//
//   - The producer is the SOLE OWNER of write_idx. No one else writes it.
//   - The consumer is the SOLE OWNER of read_idx.  No one else writes it.
//   - Each party only READS the other's index (to check full/empty).
//
//   This means we need NO compare-and-swap (CAS). CAS is an expensive atomic
//   read-modify-write operation (~20ns on x86). Our design only needs:
//     - Atomic LOADS  (~5ns, same as a regular load with a memory barrier)
//     - Atomic STORES (~5ns)
//
//   In a MPSC or MPMC queue, multiple producers race to claim a slot, requiring
//   CAS to do so atomically. That's 3-4x more expensive per operation.
//
// WHY NOT A MUTEX?
//   A mutex calls futex(FUTEX_WAIT) when contended → OS puts thread to sleep →
//   context switch → OS wakes thread later = 10,000–100,000 ns of latency.
//   Our entire message round-trip budget is ~100 ns. Mutex is 100-1000x too slow.
// =============================================================================

#include <atomic>
#include <cstddef>
#include <cstdint>
#include "shared_types.h"

// ─── Buffer size choice ───────────────────────────────────────────────────────
// Must be a power of 2. Why?
//   To map index → slot, we need: slot = index % SIZE
//   Integer division/modulo is slow: ~20-40 clock cycles on x86.
//   If SIZE = 2^k, we can use bitmasking: slot = index & (SIZE-1) = ~1 cycle.
//   At 10 million messages/sec, saving 20ns per message = 200ms/sec CPU saved.
//
// Size 1024: holds 1024 * 64 bytes = 64 KB of in-flight messages.
// Tuning guidance:
//   - Too small → producer stalls waiting for consumer to drain → latency spikes
//   - Too large → wastes memory; cold cache lines reduce throughput
//   1024 fits entirely in L2 cache (typically 256KB–1MB) on most server CPUs.
// ─────────────────────────────────────────────────────────────────────────────
static constexpr size_t RING_CAPACITY = 1024;
static constexpr size_t RING_MASK     = RING_CAPACITY - 1;  // bitmask for fast modulo

static_assert((RING_CAPACITY & RING_MASK) == 0,
    "RING_CAPACITY must be a power of 2");

// =============================================================================
// SPSCRingBuffer — the object that lives in shared memory
//
// MEMORY LAYOUT (each row = one 64-byte cache line):
//
//  ┌──────────────────────────────────────┐  offset 0
//  │ write_idx (8B) │ padding (56B)       │  ← Cache line 1: PRODUCER-OWNED
//  ├──────────────────────────────────────┤  offset 64
//  │ read_idx  (8B) │ padding (56B)       │  ← Cache line 2: CONSUMER-OWNED
//  ├──────────────────────────────────────┤  offset 128
//  │ publisher_done (1B) │ padding (63B)  │  ← Cache line 3: termination flag
//  ├──────────────────────────────────────┤  offset 192
//  │ slots[0]  (64B)                      │
//  │ slots[1]  (64B)                      │
//  │  ...                                 │
//  │ slots[1023] (64B)                    │
//  └──────────────────────────────────────┘  offset 192 + 1024*64 = 65,728
//
// WHY SEPARATE CACHE LINES FOR write_idx AND read_idx? — FALSE SHARING
//
//   Modern CPUs maintain cache coherence at cache-line granularity.
//   When a CPU writes to memory, it INVALIDATES that entire 64-byte cache
//   line on ALL other CPU cores (MESI protocol: Modified state).
//
//   Problem WITHOUT padding:
//     write_idx and read_idx are adjacent → they share a cache line.
//     - Producer writes write_idx → cache line INVALIDATED on consumer's CPU
//     - Consumer must re-fetch the cache line from L3 (or RAM) to read read_idx
//     - Consumer writes read_idx → cache line INVALIDATED on producer's CPU
//     - This "ping-pong" happens on EVERY message → ~200ns penalty each time
//
//   Solution WITH padding:
//     Each index occupies its OWN 64-byte cache line.
//     - Producer's CPU keeps write_idx hot in L1 cache always
//     - Consumer's CPU keeps read_idx hot in L1 cache always
//     - They NEVER invalidate each other's cache lines
//     - Each access is ~4ns (L1 hit) instead of ~200ns (cache miss)
//
//   This is called "false sharing" — two unrelated variables sharing a line.
//   It's one of the most common performance bugs in concurrent C++ code.
// =============================================================================
struct SPSCRingBuffer {

    // ── Cache line 1: PRODUCER writes, consumer reads (to check fullness) ──
    alignas(64) std::atomic<uint64_t> write_idx{0};
    // Explicit padding to fill the rest of this 64-byte cache line.
    // sizeof(std::atomic<uint64_t>) = 8, so we need 64-8 = 56 bytes of pad.
    char _pad_producer[64 - sizeof(std::atomic<uint64_t>)];

    // ── Cache line 2: CONSUMER writes, producer reads (to check emptiness) ──
    alignas(64) std::atomic<uint64_t> read_idx{0};
    char _pad_consumer[64 - sizeof(std::atomic<uint64_t>)];

    // ── Cache line 3: termination signal ─────────────────────────────────────
    // Publisher sets this true when it's done producing.
    // Subscriber polls this to know when to print final summary and exit.
    // Separate cache line so it doesn't interfere with the hot read/write path.
    alignas(64) std::atomic<bool> publisher_done{false};
    char _pad_done[64 - sizeof(std::atomic<bool>)];

    // ── Data slots ────────────────────────────────────────────────────────────
    // Each slot is exactly 64 bytes (one cache line), so no slot straddles
    // a cache line boundary. When consumer reads slot[i], it fetches exactly
    // ONE cache line — no wasted bandwidth.
    PriceUpdate slots[RING_CAPACITY];
};

// =============================================================================
// MEMORY ORDERING CHEAT SHEET (referenced in publisher.cpp / subscriber.cpp):
//
//  memory_order_relaxed  — no ordering guarantees; just atomicity.
//                          Cheapest. Use when you only need the value itself,
//                          not to synchronize any OTHER memory accesses.
//
//  memory_order_release  — on a STORE: all prior writes are visible to any
//                          thread that does an acquire load of the same variable.
//                          "I'm done writing; here's the signal."
//
//  memory_order_acquire  — on a LOAD: all subsequent reads will see the
//                          writes that happened before the matching release store.
//                          "I saw your signal; now I can safely read the data."
//
//  The ACQUIRE/RELEASE PAIR creates a "happens-before" relationship:
//    Producer: write slot data  →  release store write_idx
//    Consumer: acquire load write_idx  →  read slot data
//  This guarantees consumer sees the complete slot data, not a partial write.
//
//  WHY NOT seq_cst (sequential consistency)?
//    seq_cst is the strongest ordering — all threads see all atomic ops in
//    the same total order. It adds a MFENCE instruction on x86 stores (~100 cycles).
//    We don't need total order. We only need the producer-consumer pair to agree
//    on ordering of writes to a specific slot. acquire/release is sufficient
//    and ~10x cheaper.
// =============================================================================

// =============================================================================
// try_publish — write one message into the ring buffer (called by PRODUCER)
//
// Returns: true  if message was written successfully
//          false if buffer is full (backpressure — caller decides what to do)
//
// WHY return bool instead of blocking?
//   "Never block in the hot path." If the consumer is slow, we want the
//   producer to make a CONSCIOUS DECISION: drop the message, log an alert,
//   or apply backpressure upstream. Silently blocking hides the problem.
// =============================================================================
inline bool try_publish(SPSCRingBuffer* rb, const PriceUpdate& update) {

    // Load our OWN write_idx. We're the only writer, so relaxed is fine.
    // No need to observe any other thread's memory writes through this load.
    const uint64_t wpos = rb->write_idx.load(std::memory_order_relaxed);
    const uint64_t slot = wpos & RING_MASK;  // fast bitmask modulo

    // ── Fullness check ────────────────────────────────────────────────────
    // Buffer full when: write_idx - read_idx == RING_CAPACITY
    // (We've wrapped all the way around and would overwrite unread data.)
    //
    // Why ACQUIRE when loading read_idx?
    //   We need to see the consumer's LATEST read_idx value after it has
    //   finished reading slot data. The consumer does:
    //     read slot → release store read_idx
    //   We do:
    //     acquire load read_idx → check fullness
    //   This ensures we don't see a stale read_idx that says "buffer full"
    //   when the consumer has actually advanced but the store hasn't propagated.
    const uint64_t rpos = rb->read_idx.load(std::memory_order_acquire);

    if (wpos - rpos >= RING_CAPACITY) {
        return false;  // full — consumer is lagging behind
    }

    // ── Write the data ────────────────────────────────────────────────────
    // Write into the slot BEFORE publishing the incremented write_idx.
    // At this point we use no explicit ordering on the slot write itself —
    // the RELEASE store of write_idx below acts as the publish fence:
    // it guarantees this slot write is visible BEFORE the write_idx increment.
    rb->slots[slot] = update;

    // ── Publish: advance write_idx with RELEASE semantics ─────────────────
    // The release store says: "Everything I wrote before this store
    // (especially the slot data above) is now safe to read."
    //
    // On x86: this compiles to a plain MOV instruction (x86's TSO model
    // makes all stores release by default). Zero extra cost.
    // On ARM: this compiles to STLR (store-release). One instruction.
    rb->write_idx.store(wpos + 1, std::memory_order_release);

    return true;
}

// =============================================================================
// try_consume — read one message from the ring buffer (called by CONSUMER)
//
// Returns: true  if a message was read into `out`
//          false if buffer is empty (caller should spin or yield)
// =============================================================================
inline bool try_consume(SPSCRingBuffer* rb, PriceUpdate& out) {

    // Load OUR OWN read_idx. We're the only writer, so relaxed is fine.
    const uint64_t rpos = rb->read_idx.load(std::memory_order_relaxed);

    // ── Emptiness check ───────────────────────────────────────────────────
    // Buffer empty when: read_idx == write_idx
    //
    // Why ACQUIRE when loading write_idx?
    //   We need to see the producer's slot write BEFORE we read the slot.
    //   The producer does:
    //     write slot  →  release store write_idx
    //   We do:
    //     acquire load write_idx  →  read slot
    //   The acquire/release pair guarantees: we see the complete slot data
    //   that the producer wrote BEFORE its release store of write_idx.
    //   Without this, on weakly-ordered CPUs (ARM, POWER), our CPU might
    //   execute the slot READ before it sees the updated write_idx.
    const uint64_t wpos = rb->write_idx.load(std::memory_order_acquire);

    if (rpos == wpos) {
        return false;  // empty
    }

    const uint64_t slot = rpos & RING_MASK;

    // Read the slot data. Because we did an acquire load of write_idx above,
    // we're guaranteed to see the producer's completed write to this slot.
    out = rb->slots[slot];

    // ── Advance read_idx with RELEASE semantics ───────────────────────────
    // The release store says: "I've finished reading this slot. The producer
    // can now safely reuse it."
    //
    // The producer does: acquire load read_idx → checks fullness
    // We do:             finish reading slot → release store read_idx
    // This ensures the producer sees our progress only AFTER we've truly
    // consumed the slot (not while we're still reading it).
    rb->read_idx.store(rpos + 1, std::memory_order_release);

    return true;
}
