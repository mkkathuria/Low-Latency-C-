#pragma once

// implementing a unique pointer
template <typename T>
class UniquePtr
{
private:
    T *m_ptr;

public:
    UniquePtr(T *ptr) : m_ptr(ptr) {}
    ~UniquePtr()
    {
        delete m_ptr;
    }
    // deleting copy constructor and copy assignment operator, so that only one object has ownership
    UniquePtr(const UniquePtr &) = delete;
    UniquePtr &operator=(const UniquePtr &) = delete;

    // move constructor and move assignment operator
    UniquePtr(UniquePtr &&other)
    {
        m_ptr = other.m_ptr;
        other.m_ptr = nullptr;
    }

    UniquePtr &operator=(UniquePtr &&other)
    {
        if (&other != this)
        {
            delete m_ptr;
            m_ptr = other.m_ptr;
            other.m_ptr = nullptr;
        }
        return (*this);
    }

    T &operator*()
    {
        return *m_ptr;
    }

        const T &operator*() const
    {
        return *m_ptr;
    }

    T *operator->()
    {
        return m_ptr;
    }

    const T *operator->() const
    {
        return m_ptr;
    }

    // Release ownership — caller takes responsibility
    T *release()
    {
        T *temp = m_ptr;
        m_ptr = nullptr;
        return temp;
    }

    // Replace managed pointer
    void reset(T *p = nullptr)
    {
        delete m_ptr;
        m_ptr = p;
    }
};

template <typename T>
class SharedPtr
{
    T *ptr;
    int *refCount; // shared across all copies — must be heap allocated

public:
    // Constructor
    explicit SharedPtr(T *p = nullptr)
        : ptr(p), refCount(p ? new int(1) : nullptr)
    {
    }

    // Destructor — decrement count, free if last owner
    ~SharedPtr()
    {
        release();
    }

    // Copy constructor — share ownership
    SharedPtr(const SharedPtr &other)
        : ptr(other.ptr), refCount(other.refCount)
    {
        if (refCount)
            ++(*refCount); // one more owner
    }

    // Copy assignment
    SharedPtr &operator=(const SharedPtr &other)
    {
        if (this != &other)
        {
            release(); // give up current ownership
            ptr = other.ptr;
            refCount = other.refCount;
            if (refCount)
                ++(*refCount); // one more owner
        }
        return *this;
    }

    // Move constructor — transfer, don't increment count
    SharedPtr(SharedPtr &&other) noexcept
        : ptr(other.ptr), refCount(other.refCount)
    {
        other.ptr = nullptr;
        other.refCount = nullptr;
    }

    // Move assignment
    SharedPtr &operator=(SharedPtr &&other) noexcept
    {
        if (this != &other)
        {
            release();
            ptr = other.ptr;
            refCount = other.refCount;
            other.ptr = nullptr;
            other.refCount = nullptr;
        }
        return *this;
    }

    // Operators
    T &operator*() const { return *ptr; }
    T *operator->() const { return ptr; }
    T *get() const { return ptr; }

    int use_count() const { return refCount ? *refCount : 0; }

    explicit operator bool() const { return ptr != nullptr; }

private:
    void release()
    {
        if (refCount)
        {
            --(*refCount);
            if (*refCount == 0)
            {
                delete ptr;
                delete refCount;
            }
            ptr = nullptr;
            refCount = nullptr;
        }
    }
};