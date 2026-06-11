#include "../include/OrderBook.h"
#include <iostream>
#include <iomanip>

namespace hft {

// ============================================================
// OrderBook.cpp — Implementation of matching engine logic
// ============================================================

OrderId OrderBook::addOrder(
    Price       price,
    Quantity    quantity,
    Side        side,
    OrderType   orderType,
    TimeInForce tif,
    Timestamp   timestamp
) noexcept {

    // Basic validation — reject bad orders before touching book
    if (quantity == 0)             return INVALID_ORDER_ID;
    if (price == 0 && orderType == OrderType::Limit) return INVALID_ORDER_ID;

    // Allocate Order from pool — NO malloc on hot path
    Order* order = pool_.allocate(
        nextOrderId_,
        price,
        quantity,
        side,
        orderType,
        tif,
        timestamp
    );

    if (order == nullptr) [[unlikely]] {
        // Pool exhausted — should never happen in normal operation
        // In production: alert the risk system, reject order
        return INVALID_ORDER_ID;
    }

    const OrderId assignedId = nextOrderId_++;
    // WHY const? assignedId never changes after this line.
    // Makes intent clear — this is a snapshot of the ID.

    // Register in lookup map for O(1) cancellation
    orderLookup_[assignedId] = order;

    // -------------------------------------------------------
    // MARKET ORDER HANDLING
    // Market orders have no price — match at any available price.
    // They are IOC by definition — can't rest on book.
    // -------------------------------------------------------
    if (orderType == OrderType::Market) {
        matchOrder(order);
        // if not fully filled — market order cancelled (can't rest)
        if (!order->isFilled()) {
            order->cancel();
        }
        // clean up lookup — order is done
        orderLookup_.erase(assignedId);
        pool_.deallocate(order);
        return assignedId;
    }

    // -------------------------------------------------------
    // LIMIT ORDER MATCHING
    // Try to match against opposite side first.
    // Whatever remains goes on the book (unless IOC/FOK).
    // -------------------------------------------------------
    const Quantity filled = matchOrder(order);
    // WHY const? filled is a result — we read it, never change it.
    (void)filled;  // suppress unused variable warning

    // Handle TimeInForce after matching attempt
    if (order->isFilled()) {
        // fully filled — clean up
        orderLookup_.erase(assignedId);
        pool_.deallocate(order);
    }
    else if (tif == TimeInForce::IOC || tif == TimeInForce::FOK) {
        // IOC: cancel remainder
        // FOK: if we're here, it wasn't fully filled — cancel all
        // NOTE: For FOK, we should ideally check BEFORE matching
        // whether full fill is possible. Simplified here for clarity.
        order->cancel();
        orderLookup_.erase(assignedId);
        pool_.deallocate(order);
    }
    else {
        // GTC or DAY — add remainder to resting book
        addToBook(order);
    }

    return assignedId;
}

// -------------------------------------------------------
// cancelOrder — find and remove resting order
// -------------------------------------------------------
bool OrderBook::cancelOrder(OrderId orderId) noexcept {
    // O(1) lookup — unordered_map
    auto it = orderLookup_.find(orderId);
    if (it == orderLookup_.end()) return false;

    Order* order = it->second;
    // WHY it->second and not a copy?
    // it->second is already Order* (pointer). Just reading the pointer.

    const Side  side  = order->getSide();
    const Price price = order->getPrice();

    // Find the price level
    if (side == Side::Buy) {
        auto levelIt = bids_.find(price);
        if (levelIt != bids_.end()) {
            levelIt->second.removeOrder(orderId);
            cleanEmptyLevels(side, price);
        }
    } else {
        auto levelIt = asks_.find(price);
        if (levelIt != asks_.end()) {
            levelIt->second.removeOrder(orderId);
            cleanEmptyLevels(side, price);
        }
    }

    order->cancel();
    orderLookup_.erase(it);
    pool_.deallocate(order);
    return true;
}

// -------------------------------------------------------
// matchOrder — core matching loop
//
// Takes Order* — we modify the incoming order (fill it)
// Returns total quantity matched
// -------------------------------------------------------
Quantity OrderBook::matchOrder(Order* incomingOrder) noexcept {
    Quantity totalFilled = 0;

    const bool isBuyOrder = incomingOrder->isBuy();
    const Price incomingPrice = incomingOrder->getPrice();

    // -------------------------------------------------------
    // WHY auto& for the map reference?
    // We're aliasing either bids_ or asks_ depending on side.
    // Using a reference — no copy, just an alias.
    // auto& deduces the correct type (map with proper comparator).
    // -------------------------------------------------------

    if (isBuyOrder) {
        // Buy order matches against asks — lowest ask first
        // A buy order at price P matches asks where ask_price <= P
        while (!asks_.empty() && incomingOrder->getRemainingQuantity() > 0) {
            auto& [askPrice, askLevel] = *asks_.begin();
            // WHY structured binding (auto& [k,v])?
            // Cleaner than .first/.second. The & means we're
            // directly referencing the map element — no copy.

            // Check if prices cross — does our buy price reach the best ask?
            if (incomingOrder->getOrderType() == OrderType::Limit &&
                incomingPrice < askPrice) {
                break;  // no more matches possible — buy price too low
            }

            const Quantity filled = askLevel.executeAgainst(incomingOrder);
            totalFilled += filled;

            if (filled > 0) {
                // Notify fills — in real system, sends reports to trader
                // We approximate: report fill at ask price
                notifyFill(
                    incomingOrder->getOrderId(),
                    0,  // placeholder — in prod, track which resting orders filled
                    askPrice,
                    filled
                );
            }

            // clean up empty level
            if (askLevel.isEmpty()) {
                asks_.erase(asks_.begin());
            } else {
                break;  // level not empty, incoming order must be filled
            }
        }
    } else {
        // Sell order matches against bids — highest bid first
        // A sell order at price P matches bids where bid_price >= P
        while (!bids_.empty() && incomingOrder->getRemainingQuantity() > 0) {
            auto& [bidPrice, bidLevel] = *bids_.begin();

            if (incomingOrder->getOrderType() == OrderType::Limit &&
                incomingPrice > bidPrice) {
                break;  // sell price too high — no match
            }

            const Quantity filled = bidLevel.executeAgainst(incomingOrder);
            totalFilled += filled;

            if (filled > 0) {
                notifyFill(
                    0,
                    incomingOrder->getOrderId(),
                    bidPrice,
                    filled
                );
            }

            if (bidLevel.isEmpty()) {
                bids_.erase(bids_.begin());
            } else {
                break;
            }
        }
    }

    return totalFilled;
}

// -------------------------------------------------------
// addToBook — add resting order to correct price level
// -------------------------------------------------------
void OrderBook::addToBook(Order* order) noexcept {
    const Price price = order->getPrice();
    const Side  side  = order->getSide();

    if (side == Side::Buy) {
        // try_emplace — constructs PriceLevel only if price not already in map
        // WHY try_emplace over operator[]?
        // operator[] default-constructs PriceLevel even if key exists.
        // try_emplace only constructs if key is absent — more efficient.
        auto [it, inserted] = bids_.try_emplace(price, price);
        it->second.addOrder(order);
    } else {
        auto [it, inserted] = asks_.try_emplace(price, price);
        it->second.addOrder(order);
    }
}

// -------------------------------------------------------
// MARKET DATA QUERIES
// All const — read-only access to book state
// -------------------------------------------------------

std::optional<Price> OrderBook::getBestBid() const noexcept {
    if (bids_.empty()) return std::nullopt;
    return bids_.begin()->first;
    // bids_ sorted descending — begin() = highest price = best bid
}

std::optional<Price> OrderBook::getBestAsk() const noexcept {
    if (asks_.empty()) return std::nullopt;
    return asks_.begin()->first;
    // asks_ sorted ascending — begin() = lowest price = best ask
}

std::optional<Quantity> OrderBook::getBidQtyAt(Price price) const noexcept {
    const auto it = bids_.find(price);
    if (it == bids_.end()) return std::nullopt;
    return it->second.getTotalQty();
}

std::optional<Quantity> OrderBook::getAskQtyAt(Price price) const noexcept {
    const auto it = asks_.find(price);
    if (it == asks_.end()) return std::nullopt;
    return it->second.getTotalQty();
}

std::optional<Price> OrderBook::getSpread() const noexcept {
    const auto bid = getBestBid();
    const auto ask = getBestAsk();
    if (!bid || !ask) return std::nullopt;
    return *ask - *bid;
}

// -------------------------------------------------------
// notifyFill — invoke callback if registered
// -------------------------------------------------------
void OrderBook::notifyFill(
    OrderId  buyId,
    OrderId  sellId,
    Price    price,
    Quantity qty
) noexcept {
    if (!fillCallback_) return;
    // WHY check before calling?
    // std::function::operator() on empty function throws std::bad_function_call.
    // We're noexcept — can't throw. Check first.

    const Fill fill{ buyId, sellId, price, qty, 0 };
    fillCallback_(fill);
}

void OrderBook::cleanEmptyLevels(Side side, Price price) noexcept {
    if (side == Side::Buy) {
        const auto it = bids_.find(price);
        if (it != bids_.end() && it->second.isEmpty()) {
            bids_.erase(it);
        }
    } else {
        const auto it = asks_.find(price);
        if (it != asks_.end() && it->second.isEmpty()) {
            asks_.erase(it);
        }
    }
}

// -------------------------------------------------------
// print — human readable order book for debugging
// -------------------------------------------------------
void OrderBook::print() const noexcept {
    std::cout << "\n=== Order Book: " << symbol_ << " ===\n";
    std::cout << std::setw(12) << "ASKS" << "\n";
    std::cout << std::string(30, '-') << "\n";

    // Print asks in reverse (highest ask first visually)
    for (auto it = asks_.rbegin(); it != asks_.rend(); ++it) {
        std::cout << std::setw(10) << toDisplayPrice(it->first)
                  << "  |  " << std::setw(8) << it->second.getTotalQty() << "\n";
    }

    std::cout << std::string(30, '-') << "\n";

    // Print bids (highest bid first — already sorted that way)
    for (const auto& [price, level] : bids_) {
        std::cout << std::setw(10) << toDisplayPrice(price)
                  << "  |  " << std::setw(8) << level.getTotalQty() << "\n";
    }

    std::cout << std::string(30, '-') << "\n";

    if (const auto bid = getBestBid(); bid.has_value())
        std::cout << "Best Bid: " << toDisplayPrice(*bid) << "\n";
    if (const auto ask = getBestAsk(); ask.has_value())
        std::cout << "Best Ask: " << toDisplayPrice(*ask) << "\n";
    if (const auto spread = getSpread(); spread.has_value())
        std::cout << "Spread:   " << toDisplayPrice(*spread) << "\n";

    std::cout << "Orders in flight: " << orderLookup_.size() << "\n\n";
}

} // namespace hft
