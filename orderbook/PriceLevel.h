#pragma once

#include "Types.h"
#include "Order.h"
#include <vector>
#include <cstdint>

// ============================================================
// PriceLevel.h — All orders at a single price point
//
// A price level is a queue of orders at the same price.
// Orders within a level are matched FIFO (first in, first out)
// — standard exchange priority rules.
//
// e.g. Price level $150.00 on the buy side:
//   [Order#1: 100 shares] [Order#2: 50 shares] [Order#3: 200 shares]
//    ^ matched first        ^ matched second     ^ matched third
// ============================================================

namespace hft {

// -------------------------------------------------------
// WHY NOT alignas(64) here?
// PriceLevel contains a vector — already heap allocated.
// The vector's internal buffer is on heap, not in this struct.
// alignas(64) on the struct itself wouldn't help much.
// We focus cache alignment at the Order level instead.
// -------------------------------------------------------
class PriceLevel {
public:

    // -------------------------------------------------------
    // CONSTRUCTOR
    // Takes Price by value — it's uint64_t, fits in register.
    // explicit keyword prevents accidental implicit conversion:
    //   PriceLevel pl = 15000; // compile error with explicit
    //   PriceLevel pl(15000);  // fine
    // In HFT, accidental implicit conversions cause silent bugs.
    // -------------------------------------------------------
    explicit PriceLevel(Price price) noexcept
        : price_       { price }
        , totalQty_    { 0     }
    {
        // WHY reserve here?
        // Typical price level has ~5-20 orders.
        // Pre-allocating avoids reallocation on hot path.
        // Reallocation = malloc = latency spike = unacceptable.
        orders_.reserve(16);
    }

    // -------------------------------------------------------
    // GETTERS — return primitives by value, containers by const ref
    //
    // Price, Quantity — primitives, return by value (register)
    // orders_ vector — large object, return by const ref
    //   WHY const ref? Caller can iterate/inspect orders
    //   but cannot modify the internal vector directly.
    //   Protects invariants (e.g. totalQty_ stays in sync).
    // -------------------------------------------------------
    [[nodiscard]] Price    getPrice()    const noexcept { return price_;    }
    [[nodiscard]] Quantity getTotalQty() const noexcept { return totalQty_; }
    [[nodiscard]] bool     isEmpty()     const noexcept { return orders_.empty(); }
    [[nodiscard]] std::size_t getOrderCount() const noexcept { return orders_.size(); }

    // Returns const ref — large object, no copy
    // Caller can read but not modify
    [[nodiscard]] const std::vector<Order*>& getOrders() const noexcept {
        return orders_;
    }

    // -------------------------------------------------------
    // WHY store Order* pointers instead of Order objects?
    //
    // Orders are owned by the OrderPool (see OrderPool.h).
    // PriceLevel just holds references to them.
    // This means:
    // 1. No copying of 64-byte Order structs into the vector
    // 2. One source of truth — Order object exists once
    // 3. OrderBook and PriceLevel both point to same Order
    //    so status updates are immediately visible everywhere
    //
    // The pointer is 8 bytes vs 64 bytes for the Order.
    // For a level with 20 orders: 160 bytes vs 1280 bytes.
    // -------------------------------------------------------

    // addOrder — takes raw pointer, non-owning
    // WHY Order* and not Order&?
    // We need to store it in a vector. You can't store references
    // in standard containers — must use pointer.
    void addOrder(Order* order) noexcept {
        // assert in debug, skip in release for zero overhead
        assert(order != nullptr);
        assert(order->getPrice() == price_);

        orders_.push_back(order);       // O(1) amortized
        totalQty_ += order->getRemainingQuantity();
        order->activate();
    }

    // removeOrder — find and remove by orderId
    // WHY take OrderId by value?
    // It's uint64_t — same size as a pointer. No benefit to ref.
    // Returns bool — did we find and remove it?
    // [[nodiscard]] — caller should check if removal succeeded
    [[nodiscard]] bool removeOrder(OrderId orderId) noexcept {
        for (auto it = orders_.begin(); it != orders_.end(); ++it) {
            if ((*it)->getOrderId() == orderId) {
                totalQty_ -= (*it)->getRemainingQuantity();
                orders_.erase(it);  // O(n) — acceptable, levels are small
                return true;
            }
        }
        return false;
    }

    // -------------------------------------------------------
    // executeAgainst — core matching logic
    // Takes incoming order by pointer — modifies it (fills it)
    // Returns quantity filled in this call
    //
    // WHY pointer not reference for incomingOrder?
    // We modify it — reduce remainingQuantity_, update status.
    // Could use reference too — design choice. Pointer makes
    // mutation more explicit at the call site.
    // -------------------------------------------------------
    Quantity executeAgainst(Order* incomingOrder) noexcept {
        Quantity totalFilled = 0;

        // iterate FIFO — front of queue matched first
        while (!orders_.empty() && incomingOrder->getRemainingQuantity() > 0) {
            Order* restingOrder = orders_.front();

            // how much can we fill?
            const Quantity fillQty = std::min(
                restingOrder->getRemainingQuantity(),
                incomingOrder->getRemainingQuantity()
            );
            // WHY const? fillQty never changes after this line.
            // const on local variables is good habit — prevents
            // accidental modification, compiler can optimize better.

            // execute the fill on both sides
            restingOrder->fill(fillQty);
            incomingOrder->fill(fillQty);

            totalQty_   -= fillQty;
            totalFilled += fillQty;

            // remove fully filled resting order from level
            if (restingOrder->isFilled()) {
                orders_.erase(orders_.begin());  // remove front — O(n)
                // NOTE: In ultra-low-latency production systems,
                // use a circular buffer / deque here for O(1) front removal
                // std::deque<Order*> or a custom ring buffer
            }
        }

        return totalFilled;
    }

    // Update totalQty when an order at this level is partially filled
    // externally (e.g. during matching). Keeps our cached qty in sync.
    void reduceQty(Quantity qty) noexcept {
        // guard against underflow — defensive programming
        totalQty_ = (qty <= totalQty_) ? totalQty_ - qty : 0;
    }

private:
    Price               price_;      // 8 bytes — the price of this level
    Quantity            totalQty_;   // 4 bytes — sum of all resting order qty
    // 4 bytes implicit padding here before vector (vector needs 8-byte alignment)
    std::vector<Order*> orders_;     // FIFO queue of orders at this price

    // WHY cache totalQty_?
    // Computing sum of all order qtys on every market data update
    // would mean iterating the entire orders_ vector.
    // Caching it means O(1) access — critical for market data publishing.
    // We pay for it by keeping it in sync on every add/remove/fill.
};

} // namespace hft
