#include <iostream>
#include <atomic>

// 1. make a controlblock with shared_count, and weak_count
// 2. when shared_count reaches 0 delete the object, and when both reaches 0 delete the control block
// 3. ownership is defined by shared_ptr, weak_ptr are only for observation
// 4. make weak_ptr class to friend of shared_ptr
// 5. weak_ptr are initialized from shared_ptr, they can't initialized from raw pointers

namespace my
{
    struct ControlBlock
    {
        std::atomic<int> shared_count;
        std::atomic<int> weak_count;

        ControlBlock() : shared_count{1}, weak_count{0}
        {
        }
    };

    template <typename T>
    class WeakPtr;

    template <typename T>
    class SharedPtr
    {
    private:
        T *m_ptr;
        ControlBlock *m_cb;

        void release()
        {
            if (!m_cb)
                return;

            --m_cb->shared_count;
            if (m_cb->shared_count == 0)
            {
                delete m_ptr;

                if (m_cb->weak_count == 0)
                {
                    delete m_cb;
                }
            }
        }

    public:
        SharedPtr() : m_ptr{nullptr}, m_cb{nullptr} {}

        explicit SharedPtr(T *ptr) : m_ptr{ptr}, m_cb{new ControlBlock()} {}

        SharedPtr(const SharedPtr &other) : m_ptr{other.m_ptr}, m_cb{other.m_cb}
        {
            if (m_cb)
                ++m_cb->shared_count;
        }

        SharedPtr(SharedPtr &&other) noexcept : m_ptr{other.m_ptr}, m_cb{other.m_cb}
        {
            other.m_ptr = nullptr;
            other.m_cb = nullptr;
        }

        void swap(SharedPtr &other)
        {
            std::swap(other.m_cb, m_cb);
            std::swap(other.m_ptr, m_ptr);
        }

        SharedPtr &operator=(SharedPtr other)
        {
            swap(other);
            return *this;
        }

        ~SharedPtr()
        {
            release();
        }

        T &operator*() { return *m_ptr; }
        const T &operator*() const { return *m_ptr; }
        T *operator->() { return m_ptr; }
        const T *operator->() const { return m_ptr; }

        friend class WeakPtr<T>;
    };

    template <typename T>
    class WeakPtr
    {
    private:
        T *m_ptr;
        ControlBlock *m_cb;
        void release()
        {
            if (!m_cb)
                return;

            --m_cb->weak_count;
            if (m_cb->shared_count == 0 && m_cb->shared_count == 0)
            {
                delete m_cb;
            }
        }

    public:
        WeakPtr() : m_ptr{nullptr}, m_cb{nullptr}
        {
        }

        explicit WeakPtr(const SharedPtr<T> &other) : m_cb{other.m_cb}, m_ptr{other.m_ptr}
        {
            if (m_cb)
                ++m_cb->weak_count;
        }

        WeakPtr(const WeakPtr &other) : m_ptr{other.m_ptr}, m_cb{other.m_cb}
        {
            if (m_cb)
                ++m_cb->weak_count;
        };

        WeakPtr(WeakPtr &&other) : m_ptr{other.m_ptr}, m_cb{other.m_cb}
        {
            other.m_cb = nullptr;
            other.m_ptr = nullptr;
        }
        void swap(WeakPtr other)
        {
            std::swap(m_ptr, other.m_ptr);
            std::swap(m_cb, other.m_cb);
        }
        WeakPtr &operator=(WeakPtr other)
        {
            swap(other);
            return *this;
        }

        ~WeakPtr()
        {
            release();
        }

        T &operator*() { return *m_ptr; }
        const T &operator*() const { return *m_ptr; }
        T *operator->() { return m_ptr; }
        const T *operator->() const { return m_ptr; }

        // try to get a SharedPtr — returns empty if object already destroyed
        SharedPtr<T> lock() const noexcept
        {
            if (!m_cb || m_cb->shared_count == 0)
                return SharedPtr<T>(); // object already destroyed

            SharedPtr<T> sp;
            sp.m_ptr = m_ptr;
            sp.m_cb = m_cb;
            ++m_cb->shared_count;
            return sp;
        }
    };

    template <typename T, typename... Types>
    SharedPtr<T> make_shared(Types... args)
    {
        return SharedPtr<T>(new T(std::forward<Types>(args)...));
    }
}