// =============================================================================
// publisher.cpp — Market Data Feed Handler (Producer Process)
//
// This process:
//   1. Creates a POSIX shared memory object (/dev/shm/orderbook_shm)
//   2. Maps it into its address space
//   3. Constructs the SPSCRingBuffer in that memory
//   4. Simulates a market data feed (in production: reads from UDP multicast)
//   5. Writes PriceUpdate messages into the ring buffer via try_publish()
//
// POSIX SHARED MEMORY WORKFLOW:
//   shm_open()    → create/open a named shm object (like a file in /dev/shm/)
//   ftruncate()   → set the object's size (it starts at 0 bytes)
//   mmap()        → map the object into THIS process's virtual address space
//   close(fd)     → file descriptor not needed after mmap (mapping stays alive)
//   munmap()      → unmap when done (frees virtual address space)
//   shm_unlink()  → delete the shm object from /dev/shm/ (like unlink() for files)
//
// The SUBSCRIBER does the same steps EXCEPT shm_open without O_CREAT,
// ftruncate (publisher already sized it), and NO placement-new (already inited).
// =============================================================================

#include <sys/mman.h>      // mmap, munmap, PROT_*, MAP_*
#include <sys/stat.h>      // mode constants
#include <fcntl.h>         // O_CREAT, O_RDWR, O_TRUNC
#include <unistd.h>        // ftruncate, close, sleep
#include <csignal>         // signal, SIGINT
#include <cstring>         // strncpy, memset
#include <cstdlib>         // rand, srand
#include <ctime>           // time (for srand seed)
#include <iostream>
#include <chrono>
#include <thread>

#include "ring_buffer.h"

// ─── Shared memory name ───────────────────────────────────────────────────────
// Leading slash is POSIX standard. The object appears as /dev/shm/orderbook_shm
// on Linux. Both publisher and subscriber use this same string to find it.
static constexpr const char* SHM_NAME = "/orderbook_shm";

// Global pointer for signal handler cleanup
static SPSCRingBuffer* g_rb  = nullptr;
static void*           g_addr = nullptr;

// =============================================================================
// Signal handler: clean up shared memory when Ctrl+C is pressed
//
// WHY clean up shared memory?
//   POSIX shared memory objects persist until explicitly unlinked OR the
//   system reboots. If we don't shm_unlink, /dev/shm/orderbook_shm survives
//   across runs and the next publisher run gets stale data (non-zero indices).
//   We use O_TRUNC in shm_open to handle this, but explicit unlink is cleaner.
// =============================================================================
static void on_signal(int) {
    std::cout << "\n[Publisher] Caught signal, cleaning up...\n";
    if (g_rb) {
        g_rb->publisher_done.store(true, std::memory_order_release);
    }
    if (g_addr) {
        munmap(g_addr, sizeof(SPSCRingBuffer));
    }
    shm_unlink(SHM_NAME);
    std::exit(0);
}

int main() {
    signal(SIGINT, on_signal);
    srand(static_cast<unsigned>(time(nullptr)));

    // ─── Step 1: Create the shared memory object ──────────────────────────
    // O_CREAT: create if not already present
    // O_RDWR:  open for both read and write (needed by mmap PROT_WRITE)
    // O_TRUNC: if it exists from a previous run, truncate to 0 first (clean slate)
    //          Without O_TRUNC, we'd map stale data with non-zero indices → bugs
    // 0666:    permission bits: rw-rw-rw- (everyone can read/write)
    // ─────────────────────────────────────────────────────────────────────
    int fd = shm_open(SHM_NAME, O_CREAT | O_RDWR | O_TRUNC, 0666);
    if (fd < 0) {
        perror("[Publisher] shm_open failed");
        return 1;
    }

    // ─── Step 2: Size the shared memory object ────────────────────────────
    // A newly created shm object has size 0. ftruncate() sets its actual size.
    // We MUST do this before mmap. If we skip it, mmap succeeds but any access
    // to the memory triggers SIGBUS (bus error) because there's no backing storage.
    //
    // sizeof(SPSCRingBuffer) = 2 index cache lines + 1 flag cache line + 1024 slots
    //                        = 3*64 + 1024*64 = 192 + 65536 = 65728 bytes ≈ 64 KB
    // ─────────────────────────────────────────────────────────────────────
    if (ftruncate(fd, sizeof(SPSCRingBuffer)) < 0) {
        perror("[Publisher] ftruncate failed");
        shm_unlink(SHM_NAME);
        return 1;
    }

    // ─── Step 3: Map shared memory into our address space ─────────────────
    // nullptr:              let kernel choose the virtual address
    // sizeof(SPSCRingBuffer): how many bytes to map
    // PROT_READ|PROT_WRITE: we both read (check read_idx) and write (slots, write_idx)
    // MAP_SHARED:           changes are visible to OTHER processes with the same mapping
    //                       (contrast with MAP_PRIVATE = copy-on-write, useless for IPC)
    // fd:                   the shm file descriptor
    // 0:                    map from the start of the shm object
    // ─────────────────────────────────────────────────────────────────────
    void* addr = mmap(nullptr, sizeof(SPSCRingBuffer),
                      PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);

    if (addr == MAP_FAILED) {
        perror("[Publisher] mmap failed");
        shm_unlink(SHM_NAME);
        return 1;
    }

    // File descriptor no longer needed after mmap succeeds.
    // The mapping is maintained by the kernel independently of the fd.
    // Closing fd DOES NOT unmap the memory.
    close(fd);

    // ─── Step 4: Construct SPSCRingBuffer in the shared memory ────────────
    // We CANNOT just cast `addr` to SPSCRingBuffer* and use it:
    //   - The memory is raw (uninitialized) — std::atomic members require
    //     construction to initialize their internal state to known values.
    //   - Without construction, write_idx and read_idx contain garbage,
    //     which would cause the producer to immediately think the buffer
    //     is full (or the consumer to see phantom messages).
    //
    // PLACEMENT NEW: runs the constructor on already-allocated memory.
    //   `new (addr) SPSCRingBuffer()` calls the constructor at address `addr`
    //   without allocating new memory. The {0} initializers in the struct
    //   zero-initialize write_idx, read_idx, and publisher_done.
    //
    // SUBSCRIBER: must NOT do placement new — the publisher already initialized
    //   the object. Re-constructing would reset indices to 0 → corrupts state.
    // ─────────────────────────────────────────────────────────────────────
    SPSCRingBuffer* rb = new (addr) SPSCRingBuffer();
    g_rb   = rb;
    g_addr = addr;

    std::cout << "[Publisher] Shared memory created: " << SHM_NAME << "\n";
    std::cout << "[Publisher] Ring buffer size: "
              << sizeof(SPSCRingBuffer) / 1024 << " KB ("
              << RING_CAPACITY << " slots x " << sizeof(PriceUpdate) << " bytes)\n";
    std::cout << "[Publisher] Starting to publish. Press Ctrl+C to stop.\n\n";

    // ─── Market data simulation ────────────────────────────────────────────
    // In a real system this would be a tight loop reading from a UDP socket
    // connected to an exchange feed (NASDAQ ITCH, CME MDP3, ICE iMpact, etc.)
    // Each received packet would be decoded and written to the ring buffer.
    // ─────────────────────────────────────────────────────────────────────
    const char*  symbols[]     = { "AAPL",    "MSFT",    "GOOG",    "AMZN"    };
    int64_t      base_bid[]    = { 1849500,   3749500,   1399500,   1799500   }; // in ticks
    int64_t      base_ask[]    = { 1850500,   3750500,   1400500,   1800500   };

    uint64_t sequence     = 0;
    uint64_t published    = 0;
    uint64_t dropped      = 0;
    const uint64_t TARGET = 3000;  // publish this many messages then exit cleanly

    while (published < TARGET) {
        for (int sym = 0; sym < 4 && published < TARGET; ++sym) {

            // Simulate price walk: small random moves in bid and ask
            // In production: exchange sends exact level updates (add/cancel/fill)
            int64_t bid_move = (rand() % 5 - 2) * 100;  // ±$0.02 in ticks
            int64_t ask_move = (rand() % 5 - 2) * 100;
            base_bid[sym] += bid_move;
            base_ask[sym] += ask_move;

            // Enforce a minimum spread (ask must be > bid)
            if (base_ask[sym] <= base_bid[sym]) {
                base_ask[sym] = base_bid[sym] + 100;
            }

            // Publish a BID update
            PriceUpdate bid_upd{};
            bid_upd.sequence = ++sequence;
            bid_upd.price    = base_bid[sym];
            bid_upd.quantity = 100 + (rand() % 900);  // 100–1000 shares
            bid_upd.side     = Side::BID;
            // Occasionally delete or modify a level to exercise all code paths
            if (rand() % 20 == 0)       bid_upd.action = Action::DELETE;
            else if (rand() % 10 == 0)  bid_upd.action = Action::MODIFY;
            else                         bid_upd.action = Action::ADD;
            std::memset(bid_upd.symbol,0,8); 
            std::memcpy(bid_upd.symbol,symbols[sym],strlen(symbols[sym]));

            // ── Publish with retry ────────────────────────────────────────
            // We spin-retry up to 10000 times if buffer is full.
            // In production: you'd use _mm_pause() in the spin body to:
            //   1. Hint to the CPU that this is a spin-wait loop
            //   2. Reduce power consumption
            //   3. Improve memory order speculation efficiency
            // ─────────────────────────────────────────────────────────────
            bool ok = false;
            for (int retry = 0; retry < 10000 && !ok; ++retry) {
                ok = try_publish(rb, bid_upd);
                if (!ok) std::this_thread::yield();
            }
            if (ok) ++published; else ++dropped;

            // Publish an ASK update
            PriceUpdate ask_upd{};
            ask_upd.sequence = ++sequence;
            ask_upd.price    = base_ask[sym];
            ask_upd.quantity = 100 + (rand() % 900);
            ask_upd.side     = Side::ASK;
            if (rand() % 20 == 0)       ask_upd.action = Action::DELETE;
            else if (rand() % 10 == 0)  ask_upd.action = Action::MODIFY;
            else                         ask_upd.action = Action::ADD;
            std::memset(ask_upd.symbol,0,8); std::memcpy(ask_upd.symbol,symbols[sym],strlen(symbols[sym]));

            ok = false;
            for (int retry = 0; retry < 10000 && !ok; ++retry) {
                ok = try_publish(rb, ask_upd);
                if (!ok) std::this_thread::yield();
            }
            if (ok) ++published; else ++dropped;
        }

        // Throttle to ~4000 updates/sec (2 updates * 4 symbols * 500/sec)
        // In real HFT: NO sleep — you'd process as fast as the feed arrives.
        // We sleep here only so the terminal output is readable.
        std::this_thread::sleep_for(std::chrono::microseconds(500));
    }

    // ─── Signal subscriber that we're done ────────────────────────────────
    // We set publisher_done BEFORE doing the final munmap/shm_unlink.
    // The subscriber will read this flag after draining remaining messages.
    // Using release semantics so the subscriber sees all our prior writes.
    rb->publisher_done.store(true, std::memory_order_release);

    std::cout << "\n[Publisher] Done. Published=" << published
              << " Dropped=" << dropped
              << " Sequence=" << sequence << "\n";
    std::cout << "[Publisher] Ring buffer utilization peak: "
              << (rb->write_idx.load() - rb->read_idx.load())
              << "/" << RING_CAPACITY << " slots\n";

    // Give subscriber time to drain the remaining messages
    std::this_thread::sleep_for(std::chrono::seconds(2));

    // ─── Cleanup ──────────────────────────────────────────────────────────
    // munmap: removes this process's mapping (doesn't delete the shm object)
    // shm_unlink: deletes the shm object from /dev/shm/
    //   - Other processes that already mapped it can still USE their mapping
    //   - New processes cannot shm_open it after unlink (just like file unlink)
    // ─────────────────────────────────────────────────────────────────────
    munmap(addr, sizeof(SPSCRingBuffer));
    shm_unlink(SHM_NAME);

    std::cout << "[Publisher] Shared memory unlinked. Exiting.\n";
    return 0;
}
