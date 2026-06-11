#pragma once

#include <atomic>
#include <cstddef>
#include <optional>
#include <thread> // std::this_thread::yield

// ---------------------------------------------------------------------------
// Lock-free Multi-Producer Multi-Consumer (MPMC) ring buffer
//
// Algorithm: "sequence number" technique, popularised by Dmitry Vyukov.
//   https://www.1024cores.net/home/lock-free-algorithms/queues/bounded-mpsc-queue
//
// Core idea
// ---------
// Every slot carries an atomic "sequence" counter.
// The buffer starts with slot[i].seq = i.
//
// To PUSH at position p:
//   - A producer claims slot p by CAS-ing write_pos  p -> p+1.
//   - It then waits until slot[p % N].seq == p        (prev consumer finished).
//   - Writes data, then sets slot[p % N].seq = p + 1  (signals consumers).
//
// To POP at position p:
//   - A consumer claims slot p by CAS-ing read_pos  p -> p+1.
//   - It then waits until slot[p % N].seq == p + 1   (producer finished writing).
//   - Reads data, then sets slot[p % N].seq = p + N   (signals producers: slot reusable).
//
// The sequence counter is the synchronisation point — no mutex, no ABA problem.
// ---------------------------------------------------------------------------

// 64 bytes is the cache line size on virtually every modern x86/ARM CPU.
// Using the std:: constant would require --param flags on GCC; hardcode is safer.
static constexpr size_t kCacheLine = 64;

template <typename T, size_t N>
class MPMCQueue
{
    // N must be a power of two so we can use bit-masking instead of modulo.
    // Modulo on a non-power-of-two requires a division, which costs ~20-40 cycles.
    static_assert(N >= 2 && (N & (N - 1)) == 0,
                  "MPMCQueue capacity must be a power of two and >= 2");

    // ------------------------------------------------------------------
    // Slot
    // ------------------------------------------------------------------
    // We keep seq and data in the same struct so a producer writing to a
    // slot touches only ONE cache line (seq + data together).
    //
    // The struct is aligned to a full cache line so that two adjacent slots
    // never share a line — a consumer reading slot[i] won't dirty slot[i+1].
    // (This is called "false sharing" and serialises otherwise-independent ops.)
    // ------------------------------------------------------------------
    struct alignas(kCacheLine) Slot
    {
        std::atomic<size_t> seq;
        T data;

        Slot() = default;

        // Slots are not copyable — the atomic makes copy semantics ambiguous.
        Slot(const Slot &) = delete;
        Slot &operator=(const Slot &) = delete;
    };

    // ------------------------------------------------------------------
    // Buffer
    // ------------------------------------------------------------------
    // Stored as a plain array (not std::array) because we need the
    // alignas on individual slots, not the outer container.
    // ------------------------------------------------------------------
    Slot buffer[N];

    // ------------------------------------------------------------------
    // Cursors
    // ------------------------------------------------------------------
    // write_pos is written by ALL producers on every push → put it on its
    // own cache line so producers don't thrash each other's L1.
    //
    // read_pos is written by ALL consumers on every pop → same reason.
    //
    // Separating them also means a producer spinning in try_push never
    // invalidates the consumer's read_pos line.
    // ------------------------------------------------------------------
    alignas(kCacheLine) std::atomic<size_t> write_pos{0};
    alignas(kCacheLine) std::atomic<size_t> read_pos{0};

public:
    // ------------------------------------------------------------------
    // Constructor
    // ------------------------------------------------------------------
    // Initialise each slot's sequence to its index.
    // This means slot[0] is "ready for the first writer" (seq == 0 == write_pos),
    // slot[1] is ready for the second writer, etc.
    // ------------------------------------------------------------------
    MPMCQueue()
    {
        for (size_t i = 0; i < N; i++)
            buffer[i].seq.store(i, std::memory_order_relaxed);
        // relaxed: no other threads exist yet; we just need the value written.
    }

    // Destructor is trivial — no heap allocation.
    ~MPMCQueue() = default;

    // Not copyable or movable: the atomics make it unsafe to copy mid-flight.
    MPMCQueue(const MPMCQueue &) = delete;
    MPMCQueue &operator=(const MPMCQueue &) = delete;

    // ------------------------------------------------------------------
    // try_push  (non-blocking)
    // ------------------------------------------------------------------
    // Returns true if the item was enqueued, false if the queue was full.
    //
    // Step-by-step:
    //  1. Load write_pos (relaxed — we'll CAS it shortly).
    //  2. Check the slot's sequence number.
    //     - seq == pos  → slot is free, try to claim it with CAS.
    //     - seq  < pos  → queue is full (this slot not yet consumed). Return false.
    //     - seq  > pos  → another producer grabbed pos already; re-load and retry.
    //  3. After a successful CAS we own the slot exclusively.
    //  4. Write data, then advance seq to pos+1 to signal consumers.
    // ------------------------------------------------------------------
    bool try_push(const T &item)
    {
        size_t pos = write_pos.load(std::memory_order_relaxed);

        for (;;)
        {
            Slot &slot = buffer[pos & (N - 1)];

            // acquire: if seq == pos, we need to see all prior seq stores
            // (e.g. a consumer just freed this slot and wrote seq = pos + N,
            // which wraps back to pos for the next lap).
            size_t seq = slot.seq.load(std::memory_order_acquire);

            // Signed difference is critical: if pos > seq we want a negative
            // result so we can distinguish "full" from "stale read".
            auto diff = static_cast<ptrdiff_t>(seq) - static_cast<ptrdiff_t>(pos);

            if (diff == 0)
            {
                // Slot is free. Race with other producers to claim it.
                // CAS: write_pos: pos -> pos+1
                // On failure, another producer won; reload pos and retry.
                if (write_pos.compare_exchange_weak(
                        pos, pos + 1,
                        std::memory_order_release,  // success: as we are writing to write_pos
                        std::memory_order_relaxed)) // failure: just reload
                {
                    // We own the slot. Write data.
                    slot.data = item;

                    // release: makes the data write visible before seq is advanced.
                    // Consumers doing acquire on seq will now see valid data.
                    slot.seq.store(pos + 1, std::memory_order_release);
                    return true;
                }
                // CAS failed: pos was updated by compare_exchange_weak, retry.
            }
            else if (diff < 0)
            {
                // seq < pos: the slot has not been consumed yet from the previous lap.
                // Queue is full from this producer's perspective.
                return false;
            }
            else
            {
                // diff > 0: seq > pos. Another producer already incremented write_pos
                // past pos. Reload write_pos and try the new position.
                pos = write_pos.load(std::memory_order_relaxed);
            }
        }
    }

    // ------------------------------------------------------------------
    // try_pop  (non-blocking)
    // ------------------------------------------------------------------
    // Mirror of try_push.
    //
    //  1. Load read_pos.
    //  2. Check the slot's sequence number.
    //     - seq == pos+1  → producer finished writing, try to claim with CAS.
    //     - seq  < pos+1  → queue is empty (producer hasn't written yet).
    //     - seq  > pos+1  → another consumer claimed this slot; retry.
    //  3. Read data, then advance seq to pos+N to signal producers
    //     (the slot is now free for a write N positions in the future).
    // ------------------------------------------------------------------
    std::optional<T> try_pop()
    {
        size_t pos = read_pos.load(std::memory_order_relaxed);

        for (;;)
        {
            Slot &slot = buffer[pos & (N - 1)];

            size_t seq = slot.seq.load(std::memory_order_acquire);

            // Producers store seq = pos+1 when done. That's the "ready" signal.
            auto diff = static_cast<ptrdiff_t>(seq) - static_cast<ptrdiff_t>(pos + 1);

            if (diff == 0)
            {
                // Data is ready. Race with other consumers.
                if (read_pos.compare_exchange_weak(
                        pos, pos + 1,
                        std::memory_order_relaxed,
                        std::memory_order_relaxed))
                {
                    T item = slot.data;

                    // Advance seq by N: tells producers this slot is reusable
                    // on the next lap of the ring.
                    // release: data read must complete before we signal producers.
                    slot.seq.store(pos + N, std::memory_order_release);
                    return item;
                }
                // Lost the race; pos reloaded by CAS, retry.
            }
            else if (diff < 0)
            {
                // seq < pos+1: producer hasn't written here yet. Empty.
                return std::nullopt;
            }
            else
            {
                // Another consumer already took this slot. Reload pos.
                pos = read_pos.load(std::memory_order_relaxed);
            }
        }
    }

    // ------------------------------------------------------------------
    // Blocking wrappers (spin + yield)
    // ------------------------------------------------------------------
    // These are thin wrappers — the real logic is in try_push / try_pop.
    // yield() gives up the time-slice so other threads (producer/consumer)
    // can make progress instead of burning a full core.
    //
    // For latency-critical paths replace yield() with _mm_pause() (x86)
    // or __builtin_ia32_pause() — it tells the CPU we're spinning and
    // reduces power + pipeline pressure without a full context switch.
    // ------------------------------------------------------------------
    void push(const T &item)
    {
        while (!try_push(item))
            std::this_thread::yield();
    }

    T pop()
    {
        for (;;)
        {
            if (auto item = try_pop())
                return *item;
            std::this_thread::yield();
        }
    }

    // ------------------------------------------------------------------
    // size()  — approximate
    // ------------------------------------------------------------------
    // Not exact: write_pos and read_pos are read non-atomically relative
    // to each other. Useful for monitoring/debugging, not for control flow.
    // ------------------------------------------------------------------
    size_t size() const
    {
        size_t w = write_pos.load(std::memory_order_relaxed);
        size_t r = read_pos.load(std::memory_order_relaxed);
        return w > r ? w - r : 0;
    }
};
