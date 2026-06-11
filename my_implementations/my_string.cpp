#include <iostream>
#include <cstring>
#include <stdexcept>
#include <utility>

// 1. same as vector, but uses memcpy instead of applying a for loop.
// 2. using memory from new, not creating raw unitiliazed memory from operator new

namespace my
{
    class String
    {
    private:
        char *data_;
        size_t size_;
        size_t capacity_;

        void reallocate(size_t new_cap)
        {
            char *new_data = new char[new_cap + 1];

            if (data_)
            {
                memcpy(new_data, data_, size_ + 1); // copy existing data + '\0'
                delete[] data_;
            }
            else
            {
                new_data[0] = '\0'; // fresh allocation, just null terminate
            }

            data_ = new_data;
            capacity_ = new_cap;
        }

    public:
        // ─── Constructors ─────────────────────────────────────────────────────
        String()
            : data_(nullptr), size_(0), capacity_(0)
        {
            reallocate(0); // handles null + sets '\0'
        }

        String(const char *str)
            : data_(nullptr), size_(0), capacity_(0)
        {
            size_ = strlen(str);
            reserve(size_);
            memcpy(data_, str, size_ + 1);
        }

        String(const String &other)
            : data_(nullptr), size_(other.size_), capacity_(0)
        {
            reserve(other.size_);
            memcpy(data_, other.data_, size_ + 1);
        }

        String(String &&other) noexcept
            : data_(other.data_), size_(other.size_), capacity_(other.capacity_)
        {
            other.data_ = nullptr;
            other.size_ = 0;
            other.capacity_ = 0;
        }

        String &operator=(String other) noexcept
        {
            swap(other);
            return *this;
        }

        ~String()
        {
            delete[] data_;
        }

        void reserve(size_t new_cap)
        {
            if (new_cap > capacity_)
                reallocate(new_cap);
        }

        // ─── Element Access ───────────────────────────────────────────────────
        char &operator[](size_t i) { return data_[i]; }
        const char &operator[](size_t i) const { return data_[i]; }

        // ─── Modifiers ────────────────────────────────────────────────────────
        void push_back(char c)
        {
            if (size_ == capacity_)
                reallocate(capacity_ == 0 ? 1 : capacity_ * 2);
            data_[size_++] = c;
            data_[size_] = '\0';
        }

        void pop_back()
        {
            if (size_ == 0)
                return;
            data_[--size_] = '\0';
        }

        void clear()
        {
            size_ = 0;
            data_[0] = '\0';
        }

        void swap(String &other) noexcept
        {
            std::swap(data_, other.data_);
            std::swap(size_, other.size_);
            std::swap(capacity_, other.capacity_);
        }
    };
}