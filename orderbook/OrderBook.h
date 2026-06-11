#pragma once

#include "Types.h"
#include "Order.h"
#include "PriceLevel.h"
#include "OrderPool.h"
#include <map>
#include <unordered_map>
#include <functional>
#include <optional>
#include <string>

// ============================================================
// OrderBook.h — The core matching engine data structure
//
// STRUCTURE:
//
//   BUY SIDE (bids)              SELL SIDE (asks)
//   std::map<Price, PriceLevel>  std::map<Price, PriceLevel>
//   sorted DESCENDING            sorted ASCENDING
//   highest bid first            lowest ask first
//
//   $150.05 -> [100, 50]
//   $150.00 -> [200]             $150.10 -> [75, 25]
//   $149.95 -> [300, 100]        $150.15 -> [500]
//        ^                            ^
//    best bid                      best ask
//
// MATCHING RULE:
// A buy order matches if its price >= best ask
// A sell order matches if its price <= best bid
// ============================================================

namespace hft {

// -------------------------------------------------------
// Fill notification — what gets reported when a match occurs
// Kept as a simple struct — easy to serialize, log, send over wire
// -------------------------------------------------------
struct Fill {
    OrderId  buyOrderId;    // 8 bytes
    OrderId  sellOrderId;   // 8 bytes
    Price    price;         // 8 bytes — price at which fill occurred
    Quantity quantity;      // 4 bytes — quantity filled
    uint32_t pad_;          // 4 bytes explicit padding
};
static_assert(sizeof(Fill) == 32);

// Callback type for fill notifications
// WHY std::function?
// Allows any callable (lambda, function ptr, functor).
// In ultra-low-latency prod, replace with template parameter
// to avoid std::function overhead (heap alloc + virtual call).
// For a portfolio project, std::function is fine.
using FillCallback = std::function<void(const Fill&)>;

class OrderBook {
public:

    // -------------------------------------------------------
    // CONSTRUCTOR
    // Takes symbol by value then moves — optimal for string param
    //
    // WHY pass by value then move?
    // If caller passes lvalue:  1 copy (into param) + 1 move (into member)
    // If caller passes rvalue:  1 move (into param) + 1 move (into member)
    // Alternative (const ref): 1 copy always — worse for rvalue case
    // This pattern is the modern C++ recommended approach for
    // "sink" parameters (parameters you intend to store/own).
    // -------------------------------------------------------
    explicit OrderBook(std::string symbol) noexcept
        : symbol_{ std::move(symbol) }  // move from param into member — no copy
    {}

    // Register callback for fill notifications
    // Takes by value then moves — same reasoning as constructor
    void setFillCallback(FillCallback callback) noexcept {
        fillCallback_ = std::move(callback);
    }

    // -------------------------------------------------------
    // addOrder — primary entry point for new orders
    //
    // Parameters taken by value for primitives (register-sized)
    // Returns OrderId — INVALID_ORDER_ID if rejected
    //
    // [[nodiscard]] — caller MUST check if order was accepted.
    // Silently ignoring the return value is a bug.
    // -------------------------------------------------------
    [[nodiscard]] OrderId addOrder(
        Price       price,
        Quantity    quantity,
        Side        side,
        OrderType   orderType,
        TimeInForce tif,
        Timestamp   timestamp
    ) noexcept;

    // cancelOrder — remove resting order from book
    // Returns true if found and cancelled, false if not found
    [[nodiscard]] bool cancelOrder(OrderId orderId) noexcept;

    // -------------------------------------------------------
    // MARKET DATA QUERIES — all const, all return by value or const ref
    //
    // const at end of function = "this function does not modify
    // the OrderBook". Allows calling on const OrderBook&.
    //
    // Return primitives by value — they fit in registers.
    // Return optional<Price> for best bid/ask — might not exist
    // (empty book). std::optional clearly expresses "might be absent".
    // -------------------------------------------------------
    [[nodiscard]] std::optional<Price>    getBestBid()  const noexcept;
    [[nodiscard]] std::optional<Price>    getBestAsk()  const noexcept;
    [[nodiscard]] std::optional<Quantity> getBidQtyAt(Price price) const noexcept;
    [[nodiscard]] std::optional<Quantity> getAskQtyAt(Price price) const noexcept;
    [[nodiscard]] std::size_t             getBidLevelCount() const noexcept { return bids_.size(); }
    [[nodiscard]] std::size_t             getAskLevelCount() const noexcept { return asks_.size(); }
    [[nodiscard]] bool                    isEmpty()          const noexcept { return bids_.empty() && asks_.empty(); }

    // Returns const ref to symbol — it's a string (large), don't copy
    [[nodiscard]] const std::string& getSymbol() const noexcept { return symbol_; }

    // Spread in price ticks — 0 if no best bid or ask
    [[nodiscard]] std::optional<Price> getSpread() const noexcept;

    // Print order book to stdout — useful for debugging
    void print() const noexcept;

private:
    // -------------------------------------------------------
    // DATA STRUCTURES
    //
    // WHY std::map for price levels?
    // std::map is sorted — gives us O(log n) insert/find/erase
    // and O(1) access to best bid (rbegin) and best ask (begin).
    //
    // Bids sorted DESCENDING — highest price = best bid = rbegin()
    // std::map<Price, PriceLevel, std::greater<Price>>
    //
    // Asks sorted ASCENDING — lowest price = best ask = begin()
    // std::map<Price, PriceLevel>
    //
    // Alternative: sorted array / skip list / van Emde Boas tree
    // for better cache performance. std::map nodes are scattered
    // on heap — poor cache locality. Production HFT uses custom
    // price level arrays. For portfolio project, std::map is fine.
    // -------------------------------------------------------
    std::map<Price, PriceLevel, std::greater<Price>> bids_;  // buy side, descending
    std::map<Price, PriceLevel>                      asks_;  // sell side, ascending

    // -------------------------------------------------------
    // WHY unordered_map for order lookup?
    // We need to find an order by ID for cancellation — O(1) average.
    // std::map would be O(log n).
    // In HFT, cancellation is on hot path — must be O(1).
    //
    // Stores Order* — pointer into pool. Not owning.
    // -------------------------------------------------------
    std::unordered_map<OrderId, Order*> orderLookup_;

    std::string    symbol_;          // which instrument this book is for
    OrderId        nextOrderId_{ 1 };// auto-incrementing order ID
    FillCallback   fillCallback_;    // called when a fill occurs
    DefaultOrderPool pool_;          // pre-allocated order memory

    // -------------------------------------------------------
    // PRIVATE HELPERS
    // -------------------------------------------------------

    // Match incoming order against the opposite side of the book
    // Returns total quantity filled
    Quantity matchOrder(Order* incomingOrder) noexcept;

    // Add order to resting book after matching
    void addToBook(Order* order) noexcept;

    // Notify fill — checks if callback registered before calling
    void notifyFill(OrderId buyId, OrderId sellId, Price price, Quantity qty) noexcept;

    // Remove empty price levels — keeps book clean
    void cleanEmptyLevels(Side side, Price price) noexcept;
};

} // namespace hft
