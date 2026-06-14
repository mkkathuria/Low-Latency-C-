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

// Fixed sized chunks
// no additional memory to manage free list
namespace my
{
    class PoolAllocator
    {
    private:
        struct FreeNode
        {
            FreeNode *next;
        };
        unsigned char m_buff[4096];
        FreeNode *m_head;
        size_t m_chunk_size;

    public:
        PoolAllocator(size_t chunkSize) : m_chunk_size{std::max(chunkSize, sizeof(FreeNode))}
        {
            m_head = reinterpret_cast<FreeNode *>(m_buff);
            FreeNode *prevNode = m_head;
            for (size_t i = m_chunk_size; i + m_chunk_size < 4096; i += m_chunk_size)
            {
                prevNode->next = reinterpret_cast<FreeNode *>(&m_buff[i]);
                prevNode = prevNode->next;
            }
            prevNode->next = nullptr;
        }

        void *allocate()
        {
            if (!m_head)
                throw std::bad_alloc();
            void *ptr = reinterpret_cast<void *>(m_head);
            m_head = m_head->next;
            return ptr;
        }
        void deallocate(void *ptr)
        {
            FreeNode *f = reinterpret_cast<FreeNode *>(ptr);
            f->next = m_head;
            m_head = f;
            return;
        }
    };
} // namespace my

int main()
{
    my::PoolAllocator pool(15);
    void *p = pool.allocate();
    int i = 1;
    while (1)
    {

        p = pool.allocate();
        i++;
        std::cout << i << std::endl;
    }
}
