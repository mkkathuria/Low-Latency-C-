#include <iostream>
#include <utility>

// 1. make a reallocate function that will allocate a raw memory and using operator new will construct objects on it
// 2. call destructor of objects manually as we are not creating memory using new
// 3. make a reserve function whose initution is to I am about to use x amount of capacity, do pre processing for me

namespace my
{
    template <typename T>
    class MyVector
    {
        // 1. m_data, m_size, m_capacity
        // 2. reallocate
        // 3. reserve

    private:
        T *m_data;
        size_t m_size;
        size_t m_capacity;

        void reallocate(size_t new_capacity)
        {
            T *new_data = static_cast<T *>(::operator new(new_capacity * sizeof(T)));

            for (size_t i = 0; i < m_size; i++)
            {
                new (new_data + i) T(std::move(m_data[i]));
                m_data[i].~T();
            }

            ::operator delete(m_data);
            m_data = new_data;
            m_capacity = new_capacity;
        }

    public:
        MyVector() : m_data(nullptr), m_size(0), m_capacity(0) {}
        MyVector(size_t n, const T &val) : m_data(nullptr), m_size(0), m_capacity(0)
        {
            reserve(n);
            for (size_t i = 0; i < n; i++)
            {
                push_back(val);
            }
        }
        ~MyVector()
        {
            clear();
            ::operator delete(m_data);
        }
        // copy constructors
        MyVector(const MyVector &other) : m_data(nullptr), m_size(0), m_capacity(0)
        {
            reserve(other.m_size);
            for (size_t i = 0; i < other.m_size; i++)
            {
                new (m_data + i) T(other.m_data[i]);
            }
            m_size = other.m_size;
        }

        // move constructor
        MyVector(MyVector &&other) noexcept : m_data(other.m_data), m_capacity(other.m_capacity), m_size(other.m_size)
        {
            other.m_capacity = 0;
            other.m_size = 0;
            other.m_data = nullptr;
        }
        void swap(MyVector &other) noexcept
        {
            std::swap(m_data, other.m_data);
            std::swap(m_capacity, other.m_capacity);
            std::swap(m_data, other.m_data);
        }
        // copy assignment and move assignment
        MyVector &operator=(MyVector &other) noexcept
        {
            swap(other);
            return *this;
        }

        T &operator[](size_t idx)
        {
            return m_data[idx];
        }
        const T &operator[](size_t idx) const
        {
            return m_data[idx];
        }

        void push_back(const T &val)
        {
            if (m_size == m_capacity)
            {
                reserve(m_capacity == 0 ? 1 : 2 * m_capacity);
            }
            new (m_data + m_size) T(val);
            m_size++;
        }

        void push_back(T &&val)
        {
            if (m_size == m_capacity)
            {
                reserve(m_capacity == 0 ? 1 : 2 * m_capacity);
            }
            new (m_data + m_size) T(std::move(val));
            m_size++;
        }

        template <typename... Args>
        T &emplace_back(Args &&...args)
        {
            if (m_size == m_capacity)
                reallocate(m_capacity == 0 ? 1 : m_capacity * 2);
            new (m_data + m_size) T(std::forward<Args>(args)...);
            return m_data[m_size++];
        }

        void clear()
        {
            for (size_t i = 0; i < m_size; ++i)
                m_data[i].~T();
            m_size = 0;
        }

        void reserve(size_t new_capacity)
        {
            if (new_capacity > m_capacity)
            {
                reallocate(new_capacity);
            }
        }
    };
}

int main()
{
    auto c = char{};
    std::cout << c << std::endl;
    my::MyVector<int>(5, 1);
}