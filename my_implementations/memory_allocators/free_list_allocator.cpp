#include <iostream>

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
    class FreeListAllocator
    {
    private:
        struct FreeNode
        {
            size_t size;
            bool is_free;
            FreeNode *next;
        };
        unsigned char *m_buff;
        FreeNode *m_node_start;
        size_t m_size;

        size_t alignup(size_t size)
        {
            size_t alignment = alignof(std::max_align_t);
            return (size + alignment - 1) & ~(alignment - 1);
        }

        FreeNode *find_free_block(size_t size)
        {
            if (!m_node_start)
                return nullptr;
            FreeNode *curr = m_node_start;
            while (curr)
            {
                if (curr->is_free && curr->size >= size)
                    return curr;
                curr = curr->next;
            }
            return nullptr;
        }

        void split(FreeNode *block, size_t size)
        {
            if (sizeof(FreeNode) + size + 16 > block->size)
            {
                return;
            }
            FreeNode *next_block = reinterpret_cast<FreeNode *>(reinterpret_cast<char *>(block + 1) + size);
            next_block->size = block->size - sizeof(FreeNode) - size;
            next_block->next = block->next;
            next_block->is_free = true;

            block->next = next_block;
            block->size = size;
        }
        void colasece()
        {
            FreeNode *curr = m_node_start;
            while (curr && curr->next)
            {
                if (curr->is_free && curr->next->is_free)
                {
                    curr->size += sizeof(FreeNode) + curr->next->size;
                    curr->next = curr->next->next;
                }
                else
                {
                    curr = curr->next;
                }
            }
        }

    public:
        FreeListAllocator(size_t size) : m_size(size)
        {
            m_buff = static_cast<unsigned char *>(::operator new(m_size));
            m_node_start = reinterpret_cast<FreeNode *>(m_buff);
            m_node_start->size = m_size - sizeof(FreeNode);
            m_node_start->is_free = true;
            m_node_start->next = nullptr;
        }
        ~FreeListAllocator()
        {
            ::operator delete(m_buff);
        }

        void *allocate(size_t size)
        {
            size = alignup(size);
            FreeNode *free_block = find_free_block(size);
            if (!free_block)
                throw std::bad_alloc();

            split(free_block, size);
            free_block->is_free = false;
            return free_block + 1;
        }
        void deallocate(void *ptr)
        {
            if (!ptr)
                return;
            FreeNode *block = reinterpret_cast<FreeNode *>(ptr) - 1;
            block->is_free = true;
            colasece();
        }
    };
}

int main()
{
    my::FreeListAllocator f(100);
    void *p;
    while (1)
    {
        std::cout << 1 << std::endl;
        p = f.allocate(10);
    }
}