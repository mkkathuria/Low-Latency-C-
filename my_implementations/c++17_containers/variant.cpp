#include <iostream>

//1. destory, copy_from, move_from, use if constexpr sizeof...(Args) in  all these, can also use template partial specilization to do this
//2. index_of at compile time by making arr as constexpr
//3. use decay_t while constructing T 
namespace my
{

    template <size_t... Args>
    constexpr size_t max_ct()
    {

        size_t arr[] = {Args...};
        size_t ma = arr[0];
        for (auto x : arr)
        {
            if (x > ma)
                ma = x;
        }
        return ma;
    };

    template <typename T, typename... Args>
    constexpr int index_of()
    {
        int i = 0;
        constexpr bool arr[] = {std::is_same_v<T, Args>...};
        for (auto x : arr)
        {
            if (x)
            {

                return i;
            }
            i++;
        }
        return -1;
    }

    template <typename... Args>
    class Variant
    {
    private:
        alignas(max_ct<alignof(Args)...>()) unsigned char buff[max_ct<sizeof(Args)...>()];
        size_t active;

        template <size_t I, typename T, typename... Rest>
        void destroy()
        {
            if (active == I)
            {
                reinterpret_cast<T *>(buff)->~T();
                return;
            }

            if constexpr (sizeof...(Rest) > 0)
            {
                destroy<I + 1, Rest...>();
            }
        }

        template <size_t I, typename T, typename... Rest>
        void copy_from(const Variant &other)
        {
            if (active == I)
            {
                new (buff) T(*reinterpret_cast<T *>(other.buff));
                return;
            }
            if constexpr (sizeof...(Rest) > 0)
            {
                copy_from<I + 1, Rest...>(other);
            }
        }

        template <size_t I, typename T, typename... Rest>
        void move_from(Variant &&other)
        {
            if (active == I)
            {
                new (buff) T(std::move(*reinterpret_cast<T *>(other.buff)));
                return;
            }
            if constexpr (sizeof...(Rest) > 0)
            {
                move_from<I + 1, Rest...>(std::move(other));
            }
        }

    public:
        Variant() : active{-1} {}

        template <typename U>
        Variant(U &&value)
        {
            constexpr int idx = index_of<std::decay_t<U>, Args...>();
            static_assert(idx != -1, "Type not in Variant");

            new (buff) std::decay_t<U>(std::forward<U>(value));
            active = idx;
        }

        ~Variant()
        {
            destroy<0, Args...>();
            active = -1;
        }

        Variant(const Variant &other) : active{other.active}
        {
            if (active != -1)
                copy_from<0, Args...>(other);
        }

        Variant(Variant &&other) : active{other.active}
        {
            if (active != -1)
            {
                move_from<0, Args...>(std::move(other));
                other.active = -1;
            }
        }
        Variant &operator=(const Variant &other)
        {
            if (this == &other)
                return *this;
            destroy<0, Args...>();
            active = other.active;
            if (active != -1)
            {
                copy_from<0, Args...>(other);
            }
            return *this;
        }

        Variant &operator=(Variant &&other)
        {
            if (this == &other)
                return *this;
            destroy<0, Args...>();
            active = other.active;
            if (active != -1)
            {
                move_from<0, Args...>(std::move(other));
                other.active = -1;
            }
            return *this;
        }
        template <typename U>
        Variant &operator=(U &&val)
        {
            destroy<0, Args...>();
            constexpr int idx = index_of<U, Args...>();
            static_assert(idx != -1);
            new (buff) std::decay_t<U>(std::forward<U>(val));
            active = idx;
            return *this;
        }
    };

}

int main()
{
    my::Variant<int, long long, double, std::string> v(1);
}