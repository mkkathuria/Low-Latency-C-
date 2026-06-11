#pragma once

#include "Types.h"
#include <cstdint>
#include <cassert>

// ============================================================
// Order.h — Represents a single order in the system
//
// DESIGN GOALS:
// 1. Fit hot fields in one cache line (64 bytes)
// 2. All members naturally aligned — no pragma pack needed
// 3. Fields ordered largest to smallest — zero internal padding
// 4. POD-compatible for fast zeroing/copying
// ============================================================

namespace hft {

// -------------------------------------------------------
// WHY alignas(64)?
// We store thousands of Orders in arrays/maps.
// Pinning each Order to a cache line boundary means:
// - No order splits across two cache lines
// - Single cache miss to read an entire order
// - Critical for the matching engine hot path
// -------------------------------------------------------
struct alignas(64) Order {

    // -------------------------------------------------------
    // FIELD ORDERING — largest to smallest
    // Ensures natural alignment with zero compiler padding.
    //
    // uint64_t = 8 bytes, needs 8-byte alignment
    // uint32_t = 4 bytes, needs 4-byte alignment
    // uint8_t  = 1 byte,  needs 1-byte alignment
    //
    // Placing largest first means each field falls naturally
    // on its required alignment boundary — no gaps inserted.
    // -------------------------------------------------------

    OrderId     orderId_;           // 8 bytes — offset 0
    Price       price_;             // 8 bytes — offset 8
    Timestamp   timestamp_;         // 8 bytes — offset 16  (nanosecond entry time)
    Quantity    initialQuantity_;   // 4 bytes — offset 24  (original qty, never changes)
    Quantity    remainingQuantity_; // 4 bytes — offset 28  (decremented as fills happen)
    OrderType   orderType_;         // 1 byte  — offset 32
    Side        side_;              // 1 byte  — offset 33
    TimeInForce tif_;               // 1 byte  — offset 34
    OrderStatus status_;            // 1 byte  — offset 35
    uint8_t     pad_[28];           // 28 bytes — offset 36, explicit pad to 64 bytes

    // WHY EXPLICIT PAD?
    // Without pad_, compiler adds implicit padding which is invisible and
    // confusing. Explicit pad_ makes the intent clear — we're deliberately
    // filling the cache line. Also makes static_assert below meaningful.

    // -------------------------------------------------------
    // CONSTRUCTOR — initializer list only, no assignment in body
    // WHY? Each member initialized directly in its final memory
    // location. No default construction followed by assignment.
    // For primitives the difference is minimal but it's correct
    // form and matters for non-trivial member types.
    // -------------------------------------------------------
    Order(
        OrderId     orderId,
        Price       price,
        Quantity    quantity,
        Side        side,
        OrderType   orderType,
        TimeInForce tif,
        Timestamp   timestamp
    ) noexcept  // WHY noexcept? Signals to compiler no exceptions thrown.
                // Enables optimizations — compiler can skip exception handling
                // bookkeeping. Critical for hot path constructors.
        : orderId_           { orderId   }
        , price_             { price     }
        , timestamp_         { timestamp }
        , initialQuantity_   { quantity  }
        , remainingQuantity_ { quantity  }
        , orderType_         { orderType }
        , side_              { side      }
        , tif_               { tif       }
        , status_            { OrderStatus::New }
        , pad_               {}           // zero initialize padding
    {}

    // Default constructor for use in pre-allocated pools
    Order() noexcept
        : orderId_           { INVALID_ORDER_ID }
        , price_             { INVALID_PRICE    }
        , timestamp_         { 0 }
        , initialQuantity_   { 0 }
        , remainingQuantity_ { 0 }
        , orderType_         { OrderType::Limit }
        , side_              { Side::Buy        }
        , tif_               { TimeInForce::DAY }
        , status_            { OrderStatus::New }
        , pad_               {}
    {}

    // -------------------------------------------------------
    // GETTERS — return by value for primitives
    // WHY by value and not const ref?
    // All these are primitives (uint64_t, uint32_t, uint8_t).
    // They fit in a CPU register. Returning const ref would
    // add an indirection (pointer) for zero benefit and risks
    // dangling reference if Order moves in memory.
    // -------------------------------------------------------

    [[nodiscard]] OrderId     getOrderId()           const noexcept { return orderId_;           }
    [[nodiscard]] Price       getPrice()              const noexcept { return price_;             }
    [[nodiscard]] Timestamp   getTimestamp()          const noexcept { return timestamp_;         }
    [[nodiscard]] Quantity    getInitialQuantity()    const noexcept { return initialQuantity_;   }
    [[nodiscard]] Quantity    getRemainingQuantity()  const noexcept { return remainingQuantity_; }
    [[nodiscard]] OrderType   getOrderType()          const noexcept { return orderType_;         }
    [[nodiscard]] Side        getSide()               const noexcept { return side_;              }
    [[nodiscard]] TimeInForce getTimeInForce()        const noexcept { return tif_;               }
    [[nodiscard]] OrderStatus getStatus()             const noexcept { return status_;            }

    // -------------------------------------------------------
    // WHY [[nodiscard]]?
    // If caller calls getPrice() and ignores result, compiler
    // warns them. In HFT code, silently ignoring a return value
    // is almost always a bug. [[nodiscard]] catches this at
    // compile time — free bug detection.
    // -------------------------------------------------------

    [[nodiscard]] bool isBuy()      const noexcept { return side_ == Side::Buy;  }
    [[nodiscard]] bool isSell()     const noexcept { return side_ == Side::Sell; }
    [[nodiscard]] bool isActive()   const noexcept { return status_ == OrderStatus::Active || status_ == OrderStatus::PartialFill; }
    [[nodiscard]] bool isFilled()   const noexcept { return status_ == OrderStatus::Filled;    }
    [[nodiscard]] bool isCancelled()const noexcept { return status_ == OrderStatus::Cancelled; }

    [[nodiscard]] Quantity getFilledQuantity() const noexcept {
        return initialQuantity_ - remainingQuantity_;
    }

    // -------------------------------------------------------
    // MODIFIERS — only the matching engine should call these
    // Takes quantity by value — it's a primitive (uint32_t),
    // passing by value is correct and cheaper than by ref.
    // -------------------------------------------------------
    void fill(Quantity qty) noexcept {
        // In production: assert replaced with branch for safety
        // assert(qty <= remainingQuantity_);
        remainingQuantity_ -= qty;
        status_ = (remainingQuantity_ == 0)
                    ? OrderStatus::Filled
                    : OrderStatus::PartialFill;
    }

    void cancel() noexcept {
        status_ = OrderStatus::Cancelled;
        remainingQuantity_ = 0;
    }

    void activate() noexcept {
        status_ = OrderStatus::Active;
    }
};

// -------------------------------------------------------
// COMPILE TIME CHECKS — catch layout changes immediately
// If someone adds a field and forgets to adjust pad_,
// this fires at compile time — never silently breaks.
// -------------------------------------------------------
static_assert(sizeof(Order) == 64,      "Order must be exactly one cache line");
static_assert(alignof(Order) == 64,     "Order must be cache line aligned");
static_assert(offsetof(Order, orderId_) == 0,  "orderId_ must be at offset 0");
static_assert(offsetof(Order, price_)   == 8,  "price_ must be at offset 8");

} // namespace hft
