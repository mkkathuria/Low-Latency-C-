#pragma once
// =============================================================================
// order_book.h — Local Order Book (subscriber-side, NOT in shared memory)
//
// This is the subscriber's LOCAL state. It does NOT live in shared memory —
// only the ring buffer does. The subscriber reads PriceUpdates from the ring
// buffer and applies them to this local OrderBook.
//
// WHAT IS AN ORDER BOOK?
//   A real-time data structure showing ALL outstanding buy (bid) and sell (ask)
//   orders at each price level for a single instrument.
//
//   Example for AAPL:
//
//     ASK (sellers)      ← best ask is LOWEST ask price
//     $185.0400  x 200
//     $185.0300  x 500
//     $185.0200  x 800   ← best ask (top of book)
//     ────── SPREAD ──────  ← bid-ask spread = best ask - best bid
//     $185.0100  x 600   ← best bid (top of book)
//     $185.0000  x 1000
//     $184.9900  x 300
//     BID (buyers)       ← best bid is HIGHEST bid price
//
// DATA STRUCTURE CHOICE: std::map
//   - Bids: std::map with std::greater comparator → sorted DESCENDING (best bid first)
//   - Asks: std::map with default comparator      → sorted ASCENDING  (best ask first)
//   - Operations: O(log N) insert, delete, lookup
//
// PRODUCTION ALTERNATIVE:
//   Real HFT order books use flat arrays indexed by price ticks with a min/max
//   tracker for top-of-book. This gives O(1) insert/delete/lookup at the cost
//   of a fixed price range. But std::map is readable and correct for learning.
// =============================================================================

#include <map>
#include <functional>
#include <iostream>
#include <iomanip>
#include <string>
#include "shared_types.h"

class OrderBook {
public:
    // Bids: DESCENDING order (highest price = best bid = index 0)
    // std::greater<int64_t> reverses the default ascending sort
    std::map<int64_t, uint32_t, std::greater<int64_t>> bids;

    // Asks: ASCENDING order (lowest price = best ask = index 0)
    std::map<int64_t, uint32_t> asks;

    // Statistics counters for diagnostics
    uint64_t total_updates  = 0;
    uint64_t total_adds     = 0;
    uint64_t total_modifies = 0;
    uint64_t total_deletes  = 0;

    // ==========================================================================
    // apply — incorporate one PriceUpdate into the order book
    //
    // This is called by the subscriber on every message consumed from the
    // ring buffer. It must be fast — we're in a busy-poll loop.
    // ==========================================================================
    void apply(const PriceUpdate& upd) {
        ++total_updates;

        if (upd.side == Side::BID) {
            apply_update(bids, upd);
        } else {
            apply_update(asks, upd);
        }
    }

    // ==========================================================================
    // print — display the current state of the order book
    // ==========================================================================
    void print(const std::string& symbol) const {
        // Top 5 ask levels (ascending: show lowest ask first going UP)
        std::cout << "\n  ┌─────────────── " << symbol << " ───────────────┐\n";
        std::cout << "  │        ASKS (sellers want at least this)      │\n";
        std::cout << "  │  Price ($)     Quantity                       │\n";
        std::cout << "  │─────────────────────────────────────────────  │\n";

        // Asks are ascending: we want to show them from HIGH to LOW
        // (so the visual has asks above the spread and bids below)
        // Collect up to 5 ask levels, print in reverse
        std::vector<std::pair<int64_t, uint32_t>> ask_levels;
        int n = 0;
        for (auto& [price, qty] : asks) {
            if (n++ >= 5) break;
            ask_levels.push_back({price, qty});
        }
        // Print asks from worst to best (highest to lowest) for visual clarity
        for (auto it = ask_levels.rbegin(); it != ask_levels.rend(); ++it) {
            std::cout << "  │  " << std::setw(10) << std::fixed << std::setprecision(4)
                      << (it->first / (double)PRICE_SCALE)
                      << "   " << std::setw(6) << it->second
                      << "                         │\n";
        }

        // Spread
        if (!bids.empty() && !asks.empty()) {
            double spread = (asks.begin()->first - bids.begin()->first) / (double)PRICE_SCALE;
            std::cout << "  │─── SPREAD = $" << std::setw(8) << std::fixed
                      << std::setprecision(4) << spread
                      << " ───────────────────────│\n";
        } else {
            std::cout << "  │──────────── SPREAD ────────────────────────   │\n";
        }

        // Bids: already descending — print from best to worst (top 5)
        std::cout << "  │  Price ($)     Quantity                       │\n";
        n = 0;
        for (auto& [price, qty] : bids) {
            if (n++ >= 5) break;
            std::cout << "  │  " << std::setw(10) << std::fixed << std::setprecision(4)
                      << (price / (double)PRICE_SCALE)
                      << "   " << std::setw(6) << qty
                      << "                         │\n";
        }
        std::cout << "  │        BIDS (buyers willing to pay up to)     │\n";
        std::cout << "  └───────────────────────────────────────────────┘\n";
        std::cout << "  Updates: " << total_updates
                  << "  (add=" << total_adds
                  << " mod=" << total_modifies
                  << " del=" << total_deletes << ")\n";
    }

private:
    // Template so we can use the same logic for both the bid map
    // (which has std::greater comparator) and the ask map (std::less)
    template<typename Map>
    void apply_update(Map& m, const PriceUpdate& upd) {
        switch (upd.action) {
            case Action::ADD:
                // ADD is cumulative: if the level exists, add quantity on top
                // This models new orders arriving at an existing price level
                m[upd.price] += upd.quantity;
                ++total_adds;
                break;

            case Action::MODIFY:
                // MODIFY replaces the quantity (e.g., order amended)
                // operator[] creates the entry if it doesn't exist (qty=0 then assigned)
                m[upd.price] = upd.quantity;
                ++total_modifies;
                break;

            case Action::DELETE:
                // DELETE removes the price level entirely
                // (all orders at this price were filled or cancelled)
                m.erase(upd.price);
                ++total_deletes;
                break;
        }
    }
};
