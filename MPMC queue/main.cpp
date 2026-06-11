#include "mpmc_queue.hpp"

#include <thread>
#include <vector>
#include <atomic>
#include <iostream>
#include <chrono>
#include <numeric>      // std::iota
#include <algorithm>    // std::sort
#include <cassert>

// ---------------------------------------------------------------------------
// Test 1 — Correctness: every pushed value must be popped exactly once
//
// Strategy:
//   - N_PRODUCERS threads each push a disjoint range of integers.
//   - N_CONSUMERS threads pop everything into per-thread buckets.
//   - After joining, we merge and sort all buckets and verify we got
//     exactly the integers [0, TOTAL).
//
// This catches:
//   - Lost items      (write won but seq store was skipped)
//   - Duplicate items (two consumers claimed the same slot)
//   - Corrupted items (data visible before seq store — ordering bug)
// ---------------------------------------------------------------------------
static void test_correctness() {
    constexpr int    N_PRODUCERS  = 4;
    constexpr int    N_CONSUMERS  = 4;
    constexpr int    ITEMS_EACH   = 50'000;
    constexpr int    TOTAL        = N_PRODUCERS * ITEMS_EACH;
    constexpr size_t QUEUE_CAP    = 256;   // deliberately small to force backpressure

    MPMCQueue<int, QUEUE_CAP> q;

    std::vector<std::vector<int>> buckets(N_CONSUMERS);

    // Launch consumers first so they're ready before producers start.
    std::vector<std::thread> consumers;
    std::atomic<int> total_popped{0};

    for (int c = 0; c < N_CONSUMERS; c++) {
        consumers.emplace_back([&, c] {
            // Each consumer pops until TOTAL items have been collected globally.
            // We use a shared counter so consumers stop as soon as all items
            // are accounted for — no sentinel values needed.
            while (total_popped.load(std::memory_order_relaxed) < TOTAL) {
                if (auto v = q.try_pop()) {
                    buckets[c].push_back(*v);
                    total_popped.fetch_add(1, std::memory_order_relaxed);
                }
            }
        });
    }

    std::vector<std::thread> producers;
    for (int p = 0; p < N_PRODUCERS; p++) {
        producers.emplace_back([&, p] {
            int base = p * ITEMS_EACH;
            for (int i = 0; i < ITEMS_EACH; i++)
                q.push(base + i);
        });
    }

    for (auto& t : producers) t.join();
    for (auto& t : consumers) t.join();

    // Merge all consumer buckets and verify.
    std::vector<int> got;
    got.reserve(TOTAL);
    for (auto& b : buckets)
        got.insert(got.end(), b.begin(), b.end());

    std::sort(got.begin(), got.end());

    assert((int)got.size() == TOTAL && "lost or duplicated items");
    for (int i = 0; i < TOTAL; i++)
        assert(got[i] == i && "wrong value at position");

    std::cout << "[PASS] correctness: " << TOTAL << " items, "
              << N_PRODUCERS << " producers, "
              << N_CONSUMERS << " consumers\n";
}

// ---------------------------------------------------------------------------
// Test 2 — Throughput
//
// Measures million ops/sec for a given producer/consumer count.
// The queue is kept small to maximise contention (worst-case scenario).
//
// We time how long it takes to push+pop TOTAL items and divide.
// ---------------------------------------------------------------------------
static void test_throughput(int n_producers, int n_consumers) {
    constexpr int    ITEMS_EACH = 200'000;
    constexpr size_t QUEUE_CAP  = 1024;

    const int total = n_producers * ITEMS_EACH;

    MPMCQueue<int, QUEUE_CAP> q;

    std::atomic<int> popped{0};

    auto t0 = std::chrono::steady_clock::now();

    std::vector<std::thread> consumers;
    for (int c = 0; c < n_consumers; c++) {
        consumers.emplace_back([&] {
            while (popped.load(std::memory_order_relaxed) < total) {
                if (q.try_pop())
                    popped.fetch_add(1, std::memory_order_relaxed);
            }
        });
    }

    std::vector<std::thread> producers;
    for (int p = 0; p < n_producers; p++) {
        producers.emplace_back([&, p] {
            for (int i = 0; i < ITEMS_EACH; i++)
                q.push(p * ITEMS_EACH + i);
        });
    }

    for (auto& t : producers) t.join();
    for (auto& t : consumers) t.join();

    auto t1 = std::chrono::steady_clock::now();
    double ms  = std::chrono::duration<double, std::milli>(t1 - t0).count();
    double mops = (double)total / ms / 1000.0;  // million ops/sec

    std::cout << "[THROUGHPUT] "
              << n_producers << "P/" << n_consumers << "C  →  "
              << total << " items  in  " << ms << " ms  ("
              << mops << " Mops/s)\n";
}

// ---------------------------------------------------------------------------
// Test 3 — Single-threaded sanity
//
// Before trusting multithreaded results, verify the queue works when there's
// no concurrency at all. This isolates the sequence-number logic itself.
// ---------------------------------------------------------------------------
static void test_single_threaded() {
    MPMCQueue<int, 8> q;

    // Fill to capacity.
    for (int i = 0; i < 8; i++)
        assert(q.try_push(i) && "push should succeed on empty queue");

    // Queue is full — next push must fail.
    assert(!q.try_push(99) && "push on full queue should return false");

    // Drain and verify order.
    for (int i = 0; i < 8; i++) {
        auto v = q.try_pop();
        assert(v.has_value() && *v == i && "FIFO order broken");
    }

    // Queue is empty — next pop must fail.
    assert(!q.try_pop().has_value() && "pop on empty queue should return nullopt");

    // Verify re-use: push again after draining (exercises the lap-counter logic).
    for (int i = 0; i < 8; i++)
        assert(q.try_push(i * 10));
    for (int i = 0; i < 8; i++)
        assert(q.try_pop() == i * 10);

    std::cout << "[PASS] single-threaded sanity (FIFO order, full/empty boundaries, re-use)\n";
}

int main() {
    test_single_threaded();
    test_correctness();

    // Throughput across common producer/consumer configurations.
    test_throughput(1, 1);
    test_throughput(2, 2);
    test_throughput(4, 4);
    test_throughput(1, 4);   // single producer, many consumers
    test_throughput(4, 1);   // many producers, single consumer

    return 0;
}
