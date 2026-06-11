#pragma once

#include <cstdint>
#include <cstddef>
#include <limits>

// ============================================================
// Types.h — All fundamental types for the order book
//
// WHY A SEPARATE TYPES FILE?
// In HFT systems, types are used everywhere — order book,
// matching engine, risk, networking. Centralizing them means
// one change propagates everywhere and we avoid circular deps.
// ============================================================

namespace hft {

// -------------------------------------------------------
// WHY uint64_t INSTEAD OF int?
// Fixed-width types guaranteed same size on every platform.
// 'int' is platform-dependent — dangerous for wire protocols
// and cross-system communication.
// -------------------------------------------------------

// Unique identifier for each order — uint64_t gives us
// 18 quintillion unique IDs before overflow. Never runs out.
using OrderId   = uint64_t;

// Price stored as integer (fixed point) — NOT double
// WHY? Floating point arithmetic is non-deterministic across
// platforms and compilers. Two machines computing the same
// double price can get different bits. In HFT, price comparison
// must be exact. We store price as integer ticks.
// e.g. $150.25 stored as 15025 with implied 2 decimal places
using Price     = uint64_t;

// Quantity of shares/contracts
using Quantity  = uint32_t;  // uint32_t enough — max ~4 billion qty per order

// Timestamp in nanoseconds since epoch
// WHY uint64_t? nanosecond timestamps overflow uint32_t in ~4 seconds
// uint64_t handles ~584 years of nanoseconds
using Timestamp = uint64_t;

// -------------------------------------------------------
// ENUMS — always specify underlying type explicitly
// WHY uint8_t? Side and OrderType have very few values.
// uint8_t = 1 byte. Default enum = 4 bytes (int).
// When packed into structs processed millions of times/sec,
// this saves cache line space.
// -------------------------------------------------------

enum class Side : uint8_t {
    Buy  = 0,
    Sell = 1
};

enum class OrderType : uint8_t {
    Market = 0,  // execute immediately at best available price
    Limit  = 1,  // execute only at specified price or better
    Stop   = 2   // becomes market order when price hits stop level
};

enum class TimeInForce : uint8_t {
    GTC = 0,  // Good Till Cancel — persists until filled or cancelled
    IOC = 1,  // Immediate or Cancel — fill what you can, cancel rest
    FOK = 2,  // Fill or Kill — fill everything or cancel everything
    DAY = 3   // Day order — cancelled at market close
};

enum class OrderStatus : uint8_t {
    New         = 0,  // just received, not yet on book
    Active      = 1,  // resting on order book
    PartialFill = 2,  // partially filled, remainder still active
    Filled      = 3,  // completely filled
    Cancelled   = 4,  // cancelled by trader or system
    Rejected    = 5   // rejected by risk checks
};

// -------------------------------------------------------
// CONSTANTS
// WHY constexpr instead of #define?
// constexpr is type-safe, scoped, debuggable.
// #define is just text substitution — no type, no scope.
// In HFT code, type safety catches bugs at compile time.
// -------------------------------------------------------

// Sentinel value for invalid/uninitialized IDs
// Using max value of uint64_t as sentinel — will never be a real ID
inline constexpr OrderId   INVALID_ORDER_ID = std::numeric_limits<OrderId>::max();
inline constexpr Price     INVALID_PRICE    = std::numeric_limits<Price>::max();
inline constexpr Quantity  INVALID_QUANTITY = std::numeric_limits<Quantity>::max();

// Price precision — prices stored as integer with 4 implied decimal places
// $150.2500 stored as 1502500
// WHY 4 decimal places? Most equity exchanges use up to 4 decimal places.
// Futures/crypto might need more — adjust PRICE_SCALE accordingly.
inline constexpr uint64_t PRICE_SCALE = 10000ULL;

// Maximum price levels to track per side
// WHY fixed limit? Avoids unbounded memory growth.
// In practice, order books rarely have more than a few thousand levels.
inline constexpr std::size_t MAX_PRICE_LEVELS = 10000;

// -------------------------------------------------------
// HELPER — convert double price to integer representation
// Called ONCE when order arrives — all internal logic uses
// integer prices. Never convert back to double on hot path.
// -------------------------------------------------------
[[nodiscard]] inline constexpr Price toInternalPrice(double price) noexcept {
    return static_cast<Price>(price * PRICE_SCALE + 0.5);  // +0.5 for rounding
}

[[nodiscard]] inline constexpr double toDisplayPrice(Price price) noexcept {
    return static_cast<double>(price) / PRICE_SCALE;
}

} // namespace hft
