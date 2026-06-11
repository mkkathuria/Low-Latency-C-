#pragma once

#include "Order.h"
#include "Types.h"
#include <array>
#include <cstdint>
#include <cassert>

// ============================================================
// OrderPool.h — Pre-allocated pool of Order objects
//
// WHY A MEMORY POOL?
// In HFT, malloc/new on the hot path is NEVER acceptable.
// malloc:
//   - calls into OS kernel in worst case
//   - acquires locks (heap is shared between threads)
//   - non-deterministic latency — could take microseconds
//   - causes heap fragmentation over time
//
// Memory pool:
//   - all memory allocated ONCE at startup
//   - acquiring an Order = pointer arithmetic, O(1), ~nanoseconds
//   - no locks needed if pool is per-thread
//   - deterministic latency — always the same cost
//   - cache friendly — all Orders in contiguous memory
//
// This is one of the most important patterns in HFT C++.
// ============================================================

namespace hft {

template<std::size_t PoolSize = 100000>
class OrderPool {
public:

    OrderPool() noexcept
        : nextFreeIndex_{ 0 }
        , allocatedCount_{ 0 }
    {
        // Initialize free list — each slot points to next slot
        // This is a classic free-list allocator pattern
        for (std::size_t i = 0; i < PoolSize - 1; ++i) {
            freeList_[i] = i + 1;
        }
        freeList_[PoolSize - 1] = INVALID_INDEX;
    }

    // -------------------------------------------------------
    // allocate — get a free Order slot from the pool
    // Returns Order* — pointer into pre-allocated array
    // Returns nullptr if pool is exhausted (handle this in prod!)
    //
    // WHY variadic template + perfect forwarding?
    // So we can call: pool.allocate(id, price, qty, side, ...)
    // Arguments forwarded directly to Order constructor.
    // No temporary Order created — constructed in-place.
    // -------------------------------------------------------
    template<typename... Args>
    [[nodiscard]] Order* allocate(Args&&... args) noexcept {
        if (nextFreeIndex_ == INVALID_INDEX) [[unlikely]] {
            // [[unlikely]] — hints to branch predictor this path
            // is almost never taken. Pool exhaustion is rare.
            // Compiler generates cold path code for this branch.
            return nullptr;
        }

        const std::size_t idx = nextFreeIndex_;
        nextFreeIndex_ = freeList_[idx];
        ++allocatedCount_;

        // Placement new — construct Order in pre-allocated memory
        // WHY placement new?
        // We can't use 'new Order()' — that would heap allocate.
        // Placement new constructs the object at a given address
        // (our pool slot) without any memory allocation.
        return new (&pool_[idx]) Order(std::forward<Args>(args)...);
    }

    // -------------------------------------------------------
    // deallocate — return Order slot back to pool
    // Takes Order* — we need the pointer to find the pool index
    //
    // WHY pointer arithmetic to find index?
    // The pool is a contiguous array. index = (ptr - &pool_[0])
    // This is O(1) — no search needed.
    // -------------------------------------------------------
    void deallocate(Order* order) noexcept {
        assert(order != nullptr);
        assert(isFromPool(order));  // debug check — catch dangling pointer bugs

        // explicitly call destructor (paired with placement new)
        order->~Order();

        // find index of this slot
        const std::size_t idx = static_cast<std::size_t>(order - pool_.data());

        // return to free list
        freeList_[idx] = nextFreeIndex_;
        nextFreeIndex_ = idx;
        --allocatedCount_;
    }

    // -------------------------------------------------------
    // QUERY FUNCTIONS — return primitives by value
    // -------------------------------------------------------
    [[nodiscard]] std::size_t getAllocatedCount() const noexcept { return allocatedCount_; }
    [[nodiscard]] std::size_t getFreeCount()      const noexcept { return PoolSize - allocatedCount_; }
    [[nodiscard]] bool        isFull()            const noexcept { return nextFreeIndex_ == INVALID_INDEX; }
    [[nodiscard]] bool        isEmpty()           const noexcept { return allocatedCount_ == 0; }

private:
    // -------------------------------------------------------
    // MEMORY LAYOUT
    //
    // pool_ — contiguous array of Orders
    // WHY std::array instead of std::vector?
    // std::array is stack/static allocated — size known at compile time.
    // std::vector heap allocates. We want all pool memory in one
    // contiguous block, allocated once, never moved.
    //
    // alignas(64) on the array — ensures first Order is cache aligned.
    // Since each Order is 64 bytes, all Orders are cache aligned.
    // -------------------------------------------------------
    alignas(64) std::array<Order, PoolSize> pool_;

    // Free list — freeList_[i] = index of next free slot after i
    // Using std::array<size_t> — same reasoning as pool_
    std::array<std::size_t, PoolSize> freeList_;

    std::size_t nextFreeIndex_;   // index of first free slot
    std::size_t allocatedCount_;  // how many orders currently allocated

    static constexpr std::size_t INVALID_INDEX = std::numeric_limits<std::size_t>::max();

    // Check if pointer belongs to this pool — debug builds only
    [[nodiscard]] bool isFromPool(const Order* order) const noexcept {
        return order >= pool_.data() && order < pool_.data() + PoolSize;
    }
};

// Default pool size for typical trading session
// 100k orders in-flight simultaneously is very generous for most strategies
using DefaultOrderPool = OrderPool<100000>;

} // namespace hft
