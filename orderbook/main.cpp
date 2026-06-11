#include "../include/OrderBook.h"
#include <iostream>
#include <chrono>
#include <random>
#include <iomanip>

// ============================================================
// main.cpp — Demonstrates and tests the order book
//
// Shows:
// 1. Basic order book operations
// 2. Matching scenarios
// 3. Performance benchmark (latency measurement)
// ============================================================

using namespace hft;

// -------------------------------------------------------
// Helper — get current timestamp in nanoseconds
// WHY this instead of just 0?
// In real HFT, timestamp = hardware clock (RDTSC or PTP).
// Here we use std::chrono as a portable approximation.
// -------------------------------------------------------
static Timestamp nowNs() noexcept {
    return static_cast<Timestamp>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::high_resolution_clock::now().time_since_epoch()
        ).count()
    );
}

// -------------------------------------------------------
// TEST 1 — Basic limit order book building
// -------------------------------------------------------
void testBasicOrderBook() {
    std::cout << "\n========== TEST 1: Basic Order Book ==========\n";

    OrderBook book("AAPL");

    // Register fill callback — lambda captures nothing (stateless = no heap alloc)
    book.setFillCallback([](const Fill& fill) {
        std::cout << "[FILL] Price: " << toDisplayPrice(fill.price)
                  << "  Qty: " << fill.quantity << "\n";
    });

    // Add buy orders at different prices
    // toInternalPrice converts double → uint64_t once, on entry
    book.addOrder(toInternalPrice(149.95), 300, Side::Buy,  OrderType::Limit, TimeInForce::GTC, nowNs());
    book.addOrder(toInternalPrice(150.00), 200, Side::Buy,  OrderType::Limit, TimeInForce::GTC, nowNs());
    book.addOrder(toInternalPrice(150.05), 100, Side::Buy,  OrderType::Limit, TimeInForce::GTC, nowNs());

    // Add sell orders
    book.addOrder(toInternalPrice(150.10), 75,  Side::Sell, OrderType::Limit, TimeInForce::GTC, nowNs());
    book.addOrder(toInternalPrice(150.15), 500, Side::Sell, OrderType::Limit, TimeInForce::GTC, nowNs());
    book.addOrder(toInternalPrice(150.20), 250, Side::Sell, OrderType::Limit, TimeInForce::GTC, nowNs());

    book.print();
}

// -------------------------------------------------------
// TEST 2 — Order matching
// -------------------------------------------------------
void testMatching() {
    std::cout << "\n========== TEST 2: Order Matching ==========\n";

    OrderBook book("MSFT");

    book.setFillCallback([](const Fill& fill) {
        std::cout << "[FILL] Price: $" << toDisplayPrice(fill.price)
                  << "  Qty: " << fill.quantity << "\n";
    });

    // Set up resting sell orders
    book.addOrder(toInternalPrice(200.00), 100, Side::Sell, OrderType::Limit, TimeInForce::GTC, nowNs());
    book.addOrder(toInternalPrice(200.05), 200, Side::Sell, OrderType::Limit, TimeInForce::GTC, nowNs());

    std::cout << "Book before aggressive buy:\n";
    book.print();

    // Aggressive buy order — price crosses the spread, will match
    std::cout << "Sending aggressive BUY 150 @ $200.05 (should match 100 @ 200.00 and 50 @ 200.05)\n";
    book.addOrder(toInternalPrice(200.05), 150, Side::Buy, OrderType::Limit, TimeInForce::GTC, nowNs());

    std::cout << "Book after aggressive buy:\n";
    book.print();
}

// -------------------------------------------------------
// TEST 3 — IOC order
// -------------------------------------------------------
void testIOC() {
    std::cout << "\n========== TEST 3: IOC Order ==========\n";

    OrderBook book("GOOG");

    book.setFillCallback([](const Fill& fill) {
        std::cout << "[FILL] Price: $" << toDisplayPrice(fill.price)
                  << "  Qty: " << fill.quantity << "\n";
    });

    book.addOrder(toInternalPrice(100.00), 50,  Side::Sell, OrderType::Limit, TimeInForce::GTC, nowNs());
    book.addOrder(toInternalPrice(100.05), 100, Side::Sell, OrderType::Limit, TimeInForce::GTC, nowNs());

    std::cout << "Sending IOC BUY 200 @ $100.00 (only 50 available at that price)\n";
    // IOC: fills 50, cancels remaining 150 — does NOT rest on book
    book.addOrder(toInternalPrice(100.00), 200, Side::Buy, OrderType::Limit, TimeInForce::IOC, nowNs());

    std::cout << "Book after IOC (remaining 150 should be cancelled, NOT on book):\n";
    book.print();
}

// -------------------------------------------------------
// TEST 4 — Cancel order
// -------------------------------------------------------
void testCancel() {
    std::cout << "\n========== TEST 4: Cancel Order ==========\n";

    OrderBook book("TSLA");

    // Add orders and capture IDs
    const OrderId id1 = book.addOrder(toInternalPrice(250.00), 100, Side::Buy, OrderType::Limit, TimeInForce::GTC, nowNs());
    const OrderId id2 = book.addOrder(toInternalPrice(249.95), 200, Side::Buy, OrderType::Limit, TimeInForce::GTC, nowNs());

    std::cout << "Book before cancel:\n";
    book.print();

    // Cancel first order
    const bool cancelled = book.cancelOrder(id1);
    std::cout << "Cancel order " << id1 << ": " << (cancelled ? "SUCCESS" : "FAILED") << "\n";

    std::cout << "Book after cancel:\n";
    book.print();

    // Try to cancel already-cancelled order — should return false
    const bool cancelled2 = book.cancelOrder(id1);
    std::cout << "Cancel same order again: " << (cancelled2 ? "SUCCESS" : "FAILED (expected)") << "\n";
}

// -------------------------------------------------------
// TEST 5 — Latency benchmark
// Measures how fast we can process orders
// -------------------------------------------------------
void testLatency() {
    std::cout << "\n========== TEST 5: Latency Benchmark ==========\n";

    OrderBook book("BENCH");

    // Pre-seed book with resting orders so matching actually happens
    for (int i = 0; i < 100; ++i) {
        book.addOrder(toInternalPrice(100.0 + i * 0.01), 1000,
                      Side::Sell, OrderType::Limit, TimeInForce::GTC, nowNs());
    }

    constexpr int NUM_ORDERS = 10000;
    // WHY constexpr? NUM_ORDERS used as loop bound — compile time constant
    // allows compiler to optimize the loop more aggressively.

    const auto start = std::chrono::high_resolution_clock::now();

    for (int i = 0; i < NUM_ORDERS; ++i) {
        // Alternate buy/sell to avoid draining the book
        if (i % 2 == 0) {
            book.addOrder(toInternalPrice(99.50), 10,
                          Side::Buy, OrderType::Limit, TimeInForce::GTC, nowNs());
        } else {
            book.addOrder(toInternalPrice(101.00), 10,
                          Side::Sell, OrderType::Limit, TimeInForce::GTC, nowNs());
        }
    }

    const auto end = std::chrono::high_resolution_clock::now();
    const auto totalNs = std::chrono::duration_cast<std::chrono::nanoseconds>(end - start).count();

    std::cout << "Orders processed:     " << NUM_ORDERS << "\n";
    std::cout << "Total time:           " << totalNs / 1000 << " microseconds\n";
    std::cout << "Average per order:    " << totalNs / NUM_ORDERS << " nanoseconds\n";
    std::cout << "Throughput:           " << (NUM_ORDERS * 1000000000LL / totalNs) << " orders/second\n";
}

int main() {
    testBasicOrderBook();
    testMatching();
    testIOC();
    testCancel();
    testLatency();

    std::cout << "\nAll tests complete.\n";
    return 0;
}
