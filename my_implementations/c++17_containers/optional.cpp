#include <iostream>
#include <vector>
// 1. make char raw memory, as we don't want T to default construtible, aligned this memory to T type
// 2. make private function which gives you the T* ptr from raw memory
// 3. don't do copy and swap as we are making a char stack memory, while swaping them we are not contructing the objects in other memory just doing copying of raw bits
namespace my
{
    template <typename T>
    class Optional
    {
    private:
        bool has_value;
        alignas(T) unsigned char buff[sizeof(T)];

        T *ptr()
        {
            return reinterpret_cast<T *>(buff);
        }
        const T *ptr() const
        {
            return reinterpret_cast<const T *>(buff);
        }
        void reset()
        {
            if (has_value)
            {
                ptr()->~T();
                has_value = false;
            }
        }

    public:
        Optional() : has_value{false} {}

        Optional(const T &val) : has_value{true}
        {
            std::cout << "copy" << std::endl;
            new (buff) T{val};
        }

        Optional(T &&val) : has_value{true}
        {
            std::cout << "move" << std::endl;
            new (buff) T{std::move(val)};
        }

        Optional(const Optional &other) : has_value{other.has_value}
        {
            if (has_value)
            {
                new (buff) T{*other.ptr()};
            }
        }

        Optional(Optional &&other) : has_value{other.has_value}
        {
            if (has_value)
            {
                new (buff) T{std::move(*other.ptr())};
                other.reset();
            }
        }

        Optional &operator=(const Optional &other)
        {
            if (this == &other)
                return *this;
            reset();
            has_value = other.has_value;
            if (has_value)
            {
                new (buff) T{*other.ptr()};
            }
            return *this;
        }

        Optional &operator=(Optional &&other)
        {
            if (this == &other)
                return *this;
            reset();
            has_value = other.has_value;
            if (has_value)
            {
                new (buff) T{std::move(*other.ptr())};
            }
            other.reset();
            return *this;
        }
        ~Optional()
        {
            reset();
        }

        T &operator*()
        {
            return *ptr();
        }
        const T &operator*() const
        {
            return *ptr();
        }

        T *operator->()
        {
            return ptr();
        }
        const T *operator->() const
        {
            return ptr();
        }
    };

}

int main()
{
    my::Optional<std::vector<int>> op(std::vector<int>{1, 2, 3});
    std::cout << (*op)[0] << std::endl;
}