#include <iostream>
#include <cstddef>
#include <cassert>

class MemoryAllocator
{

    // sits before every chunk in the pool
    struct Header
    {
        size_t size; // size of the data region (NOT including header)
        bool is_free;
        Header *next; // next header in the linked list
    };

    unsigned char *pool; // raw memory
    size_t capacity;
    Header *head; // first header in the list

public:
    // ── constructor: pre-allocate the pool ──
    MemoryAllocator(size_t pool_size) : capacity(pool_size)
    {
        pool = new unsigned char[pool_size];

        // place the first header at the start of the pool
        head = reinterpret_cast<Header *>(pool);
        head->size = pool_size - sizeof(Header); // all space is free
        head->is_free = true;
        head->next = nullptr;
    }

    ~MemoryAllocator()
    {
        delete[] pool;
    }

    // ── allocate: first-fit search ──
    void *allocate(size_t size)
    {
        // align size to 8 bytes — avoids misaligned access after header
        size = align(size);

        Header *curr = head;

        while (curr != nullptr)
        {
            if (curr->is_free && curr->size >= size)
            {

                // split the block if leftover is big enough to be useful
                // need at least sizeof(Header) + 1 byte for a new block
                if (curr->size >= size + sizeof(Header) + 1)
                {
                    split(curr, size);
                }

                curr->is_free = false;
                return reinterpret_cast<void *>(curr + 1); // data starts after header
            }
            curr = curr->next;
        }

        return nullptr; // out of memory
    }

    // ── free: mark block free and merge neighbours ──
    void deallocate(void *ptr)
    {
        if (!ptr)
            return;

        // header sits just before the data pointer
        Header *header = reinterpret_cast<Header *>(ptr) - 1;
        header->is_free = true;

        merge(); // coalesce adjacent free blocks
    }

    // ── debug: print pool state ──
    void print() const
    {
        Header *curr = head;
        int i = 0;
        while (curr)
        {
            std::cout << "Block " << i++
                      << " | size: " << curr->size
                      << " | " << (curr->is_free ? "FREE" : "USED")
                      << "\n";
            curr = curr->next;
        }
        std::cout << "---\n";
    }

private:
    // align to 8 bytes
    size_t align(size_t size)
    {
        return (size + 7) & ~7;
    }

    // split one big free block into two:
    // [curr: size=requested] [new_block: size=remainder]
    void split(Header *curr, size_t size)
    {
        // new header sits right after curr's data region
        unsigned char *new_block_addr =
            reinterpret_cast<unsigned char *>(curr + 1) + size;

        Header *new_block = reinterpret_cast<Header *>(new_block_addr);
        new_block->size = curr->size - size - sizeof(Header);
        new_block->is_free = true;
        new_block->next = curr->next;

        curr->size = size;
        curr->next = new_block;
    }

    // merge consecutive free blocks into one
    void merge()
    {
        Header *curr = head;
        while (curr && curr->next)
        {
            if (curr->is_free && curr->next->is_free)
            {
                // absorb next block into curr
                curr->size += sizeof(Header) + curr->next->size;
                curr->next = curr->next->next;
                // don't advance — check again in case next is also free
            }
            else
            {
                curr = curr->next;
            }
        }
    }
};