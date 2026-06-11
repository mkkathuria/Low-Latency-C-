// =============================================================================
// subscriber.cpp — Strategy/Consumer Process
//
// This process:
//   1. Waits for and attaches to the shared memory created by the publisher
//   2. Busy-polls the ring buffer for new PriceUpdate messages
//   3. Applies each update to its LOCAL order book
//   4. Periodically prints order book snapshots
//   5. Detects sequence gaps (dropped messages) and reports them
//
// IMPORTANT: this process does NOT call placement new on the ring buffer.
//   The publisher already constructed it. We just cast the mapped pointer.
//
// WHY BUSY-POLL?
//   This is the core latency tradeoff in HFT:
//
//   BLOCKING (futex/condvar/pipe):
//     - Subscriber sleeps when buffer is empty
//     - Producer writes → wakes subscriber via futex(FUTEX_WAKE)
//     - Wake latency: 10,000–100,000 ns (OS scheduler latency)
//     - Jitter: high (OS decides when to schedule us back)
//     - CPU usage: 0% when idle
//
//   BUSY-POLLING (spin loop):
//     - Subscriber continuously checks write_idx in a tight loop
//     - When producer writes → subscriber sees it in the NEXT iteration
//     - Latency: 10–50 ns (cache coherence propagation time)
//     - Jitter: very low (no OS involvement)
//     - CPU usage: 100% of one dedicated core
//
//   In HFT, that 100x–10000x latency difference MATTERS. A firm with 50ns
//   edge over a competitor with 5000ns consistently wins order fills.
//   The CPU core cost is accepted — cores are cheap, alpha is not.
// =============================================================================

#include <sys/mman.h>
#include <fcntl.h>
#include <unistd.h>
#include <csignal>
#include <iostream>
#include <iomanip>
#include <map>
#include <string>
#include <chrono>
#include <thread>
#include <vector>

#include "ring_buffer.h"
#include "order_book.h"

static constexpr const char* SHM_NAME = "/orderbook_shm";

static void* g_addr = nullptr;

static void on_signal(int) {
    std::cout << "\n[Subscriber] Caught signal, exiting.\n";
    if (g_addr) munmap(g_addr, sizeof(SPSCRingBuffer));
    std::exit(0);
}

int main() {
    signal(SIGINT, on_signal);

    // ─── Step 1: Wait for publisher to create the shared memory ───────────
    // Publisher must run first (creates + sizes + maps + constructs).
    // We retry with a delay until shm_open succeeds.
    //
    // Why NO O_CREAT here?
    //   We're a consumer. We must NOT create the shm — if we did, we'd get
    //   a fresh zero-byte object, then fail to map it (size = 0).
    //   We want to attach to the publisher's already-initialized object.
    //
    // Why O_RDWR instead of O_RDONLY?
    //   mmap with PROT_READ|PROT_WRITE requires the fd to be opened with
    //   WRITE permission, even though we only CONSUME messages. The kernel
    //   enforces this. Without O_RDWR, mmap returns EACCES.
    //   (Some platforms allow O_RDONLY + MAP_SHARED + PROT_READ for read-only
    //   consumers — fine if the consumer never writes back, but our struct
    //   has read_idx which we write. So we need full O_RDWR.)
    // ─────────────────────────────────────────────────────────────────────
    int fd = -1;
    std::cout << "[Subscriber] Waiting for publisher to create shared memory...\n";
    for (int attempt = 0; fd < 0 && attempt < 30; ++attempt) {
        fd = shm_open(SHM_NAME, O_RDWR, 0666);
        if (fd < 0) {
            std::this_thread::sleep_for(std::chrono::milliseconds(200));
        }
    }

    if (fd < 0) {
        std::cerr << "[Subscriber] Timed out waiting for publisher. Is it running?\n";
        return 1;
    }
    std::cout << "[Subscriber] Attached to shared memory: " << SHM_NAME << "\n";

    // ─── Step 2: Map shared memory into our address space ─────────────────
    void* addr = mmap(nullptr, sizeof(SPSCRingBuffer),
                      PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (addr == MAP_FAILED) {
        perror("[Subscriber] mmap failed");
        return 1;
    }
    close(fd);  // fd no longer needed
    g_addr = addr;

    // ─── Step 3: Attach to the already-constructed ring buffer ────────────
    // reinterpret_cast: tells the compiler "treat this address as SPSCRingBuffer*"
    // No construction: the publisher already ran placement new here.
    // If we called `new (addr) SPSCRingBuffer()` here, we'd RESET write_idx
    // and read_idx to 0, losing all messages already in the buffer.
    // ─────────────────────────────────────────────────────────────────────
    SPSCRingBuffer* rb = reinterpret_cast<SPSCRingBuffer*>(addr);

    std::cout << "[Subscriber] Ring buffer attached. Starting busy-poll loop.\n";
    std::cout << "[Subscriber] Will print order book snapshot every 500 messages.\n\n";

    // ─── Local state (NOT in shared memory) ───────────────────────────────
    std::map<std::string, OrderBook> books;  // one OrderBook per symbol
    uint64_t last_seq        = 0;
    uint64_t total_consumed  = 0;
    uint64_t sequence_gaps   = 0;

    // Track latency: wall-clock time from our perspective
    // (For real nanosecond latency measurement, use RDTSC — see comments below)
    auto start_time = std::chrono::high_resolution_clock::now();

    // ==========================================================================
    // MAIN CONSUME LOOP — this is the "hot path"
    //
    // This loop runs as fast as the CPU allows, continuously checking for
    // new messages. There is NO sleep, NO yield, NO system call here.
    //
    // In production HFT:
    //   - This thread is pinned to a specific CPU core (pthread_setaffinity_np)
    //   - That core is "isolated" from the OS scheduler (kernel boot param isolcpus=N)
    //   - The OS will NOT preempt this thread unless a higher-priority event occurs
    //   - Result: pure user-space polling with no OS interference
    //
    // The tight spin means: latency = time for cache coherence to propagate
    // the producer's store to our CPU's L1 cache ≈ 10–50 ns (same NUMA node)
    // ==========================================================================
    while (true) {
        PriceUpdate upd{};

        if (try_consume(rb, upd)) {
            ++total_consumed;

            // ── Sequence gap detection ────────────────────────────────────
            // If we see sequence 5 after sequence 3, we know message 4 was
            // DROPPED (ring buffer was full and producer gave up).
            // In production this triggers an alert and potentially a resync
            // request to the exchange.
            if (last_seq != 0 && upd.sequence != last_seq + 1) {
                ++sequence_gaps;
                std::cerr << "[Subscriber] *** SEQUENCE GAP! Expected="
                          << last_seq + 1 << " Got=" << upd.sequence
                          << " (dropped " << (upd.sequence - last_seq - 1)
                          << " messages) ***\n";
            }
            last_seq = upd.sequence;

            // ── Apply to local order book ─────────────────────────────────
            // Build symbol string (null-padded, up to 8 chars)
            std::string sym(upd.symbol, strnlen(upd.symbol, 8));
            books[sym].apply(upd);

            // ── Periodic snapshot ─────────────────────────────────────────
            // Print order book state every 500 messages.
            // We don't print every message — terminal I/O is ~microseconds,
            // which would dominate our latency measurements.
            if (total_consumed % 500 == 0) {
                auto now     = std::chrono::high_resolution_clock::now();
                double secs  = std::chrono::duration<double>(now - start_time).count();
                double rate  = total_consumed / secs;

                std::cout << "\n╔══════════════════════════════════════════════╗\n";
                std::cout << "║  ORDER BOOK SNAPSHOT — " << total_consumed
                          << " messages consumed\n";
                std::cout << "║  Throughput: " << std::fixed << std::setprecision(0)
                          << rate << " msg/sec\n";
                std::cout << "║  Sequence gaps: " << sequence_gaps << "\n";
                std::cout << "╚══════════════════════════════════════════════╝\n";

                for (auto& [symbol, book] : books) {
                    book.print(symbol);
                }
            }

        } else {
            // Buffer is empty. Two choices:
            //
            // OPTION A (chosen here for demo): check if publisher is done
            //   If publisher_done and buffer is empty → we've consumed everything.
            //
            // OPTION B (production hot path): use _mm_pause()
            //   _mm_pause() (x86 PAUSE instruction) is inserted in spin loops to:
            //   1. Tell the CPU "this is a spin-wait, not an infinite loop"
            //   2. Allows the CPU to not speculate too aggressively on memory
            //   3. Reduces power consumption (~2W less per core in spin)
            //   4. On Hyper-Threading: yields execution resources to sibling thread
            //   Usage: #include <immintrin.h> then call _mm_pause();
            //
            // ─────────────────────────────────────────────────────────────
            bool done = rb->publisher_done.load(std::memory_order_acquire);
            if (done) {
                // Drain any remaining messages (there might be a few left
                // between publisher setting done=true and us seeing it)
                PriceUpdate drain{};
                while (try_consume(rb, drain)) {
                    ++total_consumed;
                    std::string sym(drain.symbol, strnlen(drain.symbol, 8));
                    books[sym].apply(drain);
                }
                break;  // Exit consume loop
            }
            // else: publisher is still running, just buffer temporarily empty
            // In production: _mm_pause() here
        }
    }

    // ==========================================================================
    // FINAL SUMMARY
    // ==========================================================================
    auto end_time  = std::chrono::high_resolution_clock::now();
    double elapsed = std::chrono::duration<double>(end_time - start_time).count();

    std::cout << "\n\n╔══════════════════════════════════════════════════════╗\n";
    std::cout << "║              FINAL ORDER BOOK STATE                 ║\n";
    std::cout << "╚══════════════════════════════════════════════════════╝\n";
    std::cout << "Total messages consumed : " << total_consumed  << "\n";
    std::cout << "Sequence gaps detected  : " << sequence_gaps   << "\n";
    std::cout << "Elapsed time            : " << std::fixed << std::setprecision(3)
              << elapsed << " seconds\n";
    std::cout << "Average throughput      : " << std::fixed << std::setprecision(0)
              << (total_consumed / elapsed) << " msg/sec\n\n";

    for (auto& [symbol, book] : books) {
        book.print(symbol);
    }

    // ─── NANOSECOND LATENCY NOTE ───────────────────────────────────────────
    // What we measured above is THROUGHPUT (messages/second), not LATENCY.
    //
    // To measure TRUE one-way latency (producer write → consumer read):
    //   1. Embed a timestamp in PriceUpdate (add uint64_t timestamp_tsc field)
    //   2. Producer writes: upd.timestamp_tsc = __rdtsc()  (CPU cycle counter)
    //   3. Consumer reads:  uint64_t recv_tsc = __rdtsc()
    //   4. Latency in cycles = recv_tsc - upd.timestamp_tsc
    //   5. Convert to ns: latency_ns = cycles * (1e9 / CPU_freq_hz)
    //
    // Why RDTSC instead of clock_gettime()?
    //   clock_gettime is a vDSO call (~20ns overhead itself).
    //   RDTSC is a single CPU instruction (~1-5ns), giving truer timestamps.
    //   Modern CPUs have invariant TSC (doesn't change with frequency scaling).
    //
    // Expected results for this ring buffer:
    //   p50 latency:  ~15–30 ns   (same NUMA node, same socket)
    //   p99 latency:  ~50–100 ns  (occasional cache miss or branch misprediction)
    //   p999 latency: ~200–500 ns (rare: OS interrupt, TLB miss, etc.)
    // ─────────────────────────────────────────────────────────────────────

    munmap(addr, sizeof(SPSCRingBuffer));
    return 0;
}
