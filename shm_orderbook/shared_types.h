#pragma once
// =============================================================================
// shared_types.h — Data types shared between publisher and subscriber
//
// DESIGN PHILOSOPHY:
//   Both the publisher (market data feed handler) and subscriber (strategy
//   process) map the same shared memory region. This header defines the
//   structs that live IN that shared memory, so both processes agree on
//   layout, sizes, and alignment.
//
//   Rule #1: never use pointers inside shared memory structs — pointers are
//   virtual addresses, and two processes have different address spaces. The
//   same mmap'd region will appear at DIFFERENT virtual addresses in each
//   process, so a pointer written by the publisher would be garbage in the
//   subscriber. Use indices or offsets instead.
// =============================================================================
#include <cstdint>
#include <cstring>

// ─── Why fixed-point prices? ──────────────────────────────────────────────────
// In HFT you NEVER use float or double for prices. Reasons:
//   1. Floating-point comparisons are imprecise: 185.0 * 100 might give 18499.9999
//      which rounds the wrong way in a price-level lookup.
//   2. IEEE 754 arithmetic is non-deterministic across compiler optimizations.
//   3. Integer arithmetic is faster (no FPU pipeline latency).
//
// Convention: store prices as integers scaled by PRICE_SCALE.
//   Real price $185.0001 → stored as 1850001 (int64)
//   To display: divide by PRICE_SCALE = 10000.
// ─────────────────────────────────────────────────────────────────────────────
static constexpr int64_t PRICE_SCALE = 10000;   // 1 unit = $0.0001

// Side of the order book
enum class Side : uint8_t {
    BID = 0,    // buy-side: price levels where buyers are willing to pay
    ASK = 1     // ask/offer-side: price levels where sellers are willing to sell
};

// What operation this update represents
enum class Action : uint8_t {
    ADD    = 0,  // add quantity to a price level (or create it)
    MODIFY = 1,  // replace quantity at a price level
    DELETE = 2   // remove a price level entirely
};

// =============================================================================
// PriceUpdate — one "tick" of market data written into the ring buffer
//
// WHY alignas(64)?
//   A CPU cache line is 64 bytes on all modern x86/ARM CPUs.
//   If a struct crosses a cache line boundary, reading it requires TWO
//   cache line fetches instead of one, doubling memory latency.
//
//   alignas(64) guarantees the struct starts on a 64-byte boundary.
//   We also SIZE it to exactly 64 bytes, so slot[i] and slot[i+1] are on
//   DIFFERENT cache lines — the CPU can fetch them independently, which
//   matters when producer and consumer are touching adjacent slots.
//
// WHY explicit _pad?
//   Fields: sequence(8) + price(8) + quantity(4) + side(1) + action(1) + symbol(8)
//         = 30 bytes.
//   We need 34 bytes of explicit padding to reach exactly 64 bytes.
//   We could let the compiler add trailing padding via alignas, but explicit
//   padding documents our intent and lets us static_assert the size.
// =============================================================================
struct alignas(64) PriceUpdate {
    uint64_t sequence;      // monotonically increasing counter; gap = dropped msg
    int64_t  price;         // fixed-point price (divide by PRICE_SCALE to display)
    uint32_t quantity;      // number of shares/contracts at this price level
    Side     side;          // BID or ASK
    Action   action;        // ADD / MODIFY / DELETE
    char     symbol[8];     // null-padded ticker, e.g. "AAPL\0\0\0\0"
    uint8_t  _pad[34];      // explicit padding: 30 + 34 = 64 bytes total
};

// Compile-time enforcement: if we ever add a field and forget to adjust _pad,
// this assertion fires — preventing subtle cache-line-straddling bugs.
static_assert(sizeof(PriceUpdate) == 64,
    "PriceUpdate must be exactly one cache line (64 bytes)");
static_assert(alignof(PriceUpdate) == 64,
    "PriceUpdate must be cache-line aligned");
