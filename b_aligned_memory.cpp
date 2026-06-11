#include <cstdlib>
#include <cstddef>
#include <stdexcept>
#include <iostream>
#include <cstdint>

void *aligned_malloc(size_t S, size_t B)
{

    // ── validate: B must be power of 2 ──
    if (B == 0 || (B & (B - 1)) != 0)
        throw std::invalid_argument("Alignment must be a power of 2");

    if (S == 0)
        return nullptr;

    // ── allocate extra space ──
    // sizeof(void*) → to store original pointer before aligned address
    // B - 1         → enough slack to find a B-aligned address inside
    size_t total = S + B - 1 + sizeof(void *);
    void *raw = malloc(total);

    if (!raw)
        return nullptr; // malloc failed

    // ── find next B-aligned address AFTER the space reserved for storing raw ──
    //
    // raw_addr + sizeof(void*) ensures we have room to store the original ptr
    // then we round up to the next B-aligned address
    //
    uintptr_t raw_addr = reinterpret_cast<uintptr_t>(raw);
    uintptr_t offset_addr = raw_addr + sizeof(void *);         // skip space for ptr storage
    uintptr_t aligned_addr = (offset_addr + B - 1) & ~(B - 1); // round up to alignment

    void *aligned = reinterpret_cast<void *>(aligned_addr);

    // ── store original pointer just before the aligned address ──
    // so aligned_free can retrieve it and call free(original)
    void **store = reinterpret_cast<void **>(aligned_addr - sizeof(void *));
    *store = raw;

    return aligned;
}

void aligned_free(void *ptr)
{
    if (!ptr)
        return;

    // ── retrieve original pointer stored just before aligned address ──
    void **store = reinterpret_cast<void **>(
        reinterpret_cast<uintptr_t>(ptr) - sizeof(void *));
    free(*store);
}