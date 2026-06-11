#include <iostream>

namespace my
{

    template <typename T>
    class UniquePtr
    {

    private:
        T *m_ptr;

    public:
        UniquePtr() : m_ptr(nullptr) {}
        ~UniquePtr()
        {
            delete m_ptr;
        }
        explicit UniquePtr(T *ptr) : m_ptr(ptr) {}
        UniquePtr(const UniquePtr &) = delete;
        UniquePtr &operator=(const UniquePtr &) = delete;

        UniquePtr(UniquePtr &&other) noexcept : m_ptr(other.m_ptr)
        {
            other.m_ptr = nullptr;
        }

        UniquePtr &operator=(UniquePtr &&other) noexcept
        {
            if (this != &other)
            {
                delete m_ptr;

                m_ptr = other.m_ptr;
                other.m_ptr = nullptr;
            }
            return *this;
        }

        const T &operator*() const { return *m_ptr; }
        T &operator*() { return *m_ptr; }
        const T *operator->() const { return m_ptr; }
        T *operator->() { return m_ptr; }

        const T *get() const { return m_ptr; }
        T *get() { return m_ptr; }
        explicit operator bool() const { return m_ptr != nullptr; }
    };

    template <typename T, typename... Args>
    UniquePtr<T> make_unique(Args &&...args)
    {
        return UniquePtr<T>(new T(std::forward<Args>(args)...));
    }
}