// Linear / Arena Allocator
// Idea: Just move a pointer forward. Never free individual objects — free everything at once

#include <iostream>
#include <cstdint>
void *operator new(size_t size)
{
    std::cout << " assigning memory " << size << std::endl;
    return malloc(size);
}

void operator delete(void *p)
{
    free(p);
}
namespace my
{

    class ArenaAllocator
    {

    private:
        void *m_start;
        void *m_current;
        size_t m_size;

        void *rightAligned(void *ptr, size_t align)
        {
            auto addr = reinterpret_cast<uintptr_t>(ptr);
            auto aligned = (addr + align - 1) & ~(align - 1);
            return reinterpret_cast<void *>(aligned);
        }

    public:
        ArenaAllocator(size_t size) : m_size(size)
        {
            m_start = ::operator new(m_size);
            m_current = m_start;
        }
        ~ArenaAllocator()
        {
            ::operator delete(m_start);
        }

        void *allocate(size_t size, size_t aligned = alignof(std::max_align_t))
        {
            auto alignedAddr = rightAligned(m_current, aligned);
            if (reinterpret_cast<uintptr_t>(alignedAddr) - reinterpret_cast<uintptr_t>(m_start) + size > m_size)
            {
                throw std::bad_alloc();
            }

            m_current = reinterpret_cast<void *>(reinterpret_cast<uintptr_t>(alignedAddr) + size);
            std::cout << "remaining space is " << m_size - reinterpret_cast<uintptr_t>(m_current) + reinterpret_cast<uintptr_t>(m_start) << std::endl;
            return alignedAddr;
        }
    };
}

int main()
{
    my::ArenaAllocator a(50);
    void *p = a.allocate(20, 1);
    p = a.allocate(15, 1);
    p = a.allocate(10, 1);
    p = a.allocate(40, 1);
}