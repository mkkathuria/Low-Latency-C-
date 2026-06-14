#include <iostream>

namespace my
{
    // enable if
    template <bool condition, typename T = void>
    struct enable_if
    {
    };

    template <typename T>
    struct enable_if<true, T>
    {
        using type = T;
    };

    // is_pointer
    template <typename T>
    struct is_pointer
    {
        static constexpr bool value = false;
    };

    template <typename T>
    struct is_pointer<T *>
    {
        static constexpr bool value = true;
    };

    template <typename T>
    struct is_pointer<T *const>
    {
        static constexpr bool value = true;
    };

    template <typename T>
    struct is_pointer<T *volatile>
    {
        static constexpr bool value = true;
    };

    template <typename T>
    struct is_pointer<T *const volatile>
    {
        static constexpr bool value = true;
    };

    // declval
    template <typename T>
    typename std::add_rvalue_reference<T>::type declval() noexcept;
    // anything we write inside decltype will not be evaluated but meanwhile it should not be ill formed
    // ex 1. decltype(T().member_fun()) => if T is not default constructible it is ill formed
    // 2. why we are returing a r value reference in declval, why can't just return T? => compiler checks whether T has copy cons and move cons
    // as it is returned by value, if not expression is ill formed
    // 3. why not return l value reference? check online

    //     Trait                    SFINAE expression
    // ─────────────────────────────────────────────────────────────
    // is_default_constructible  decltype(U{})
    // is_copy_constructible     decltype(U(declval<const U&>()))
    // is_move_constructible     decltype(U(declval<U&&>()))
    // is_copy_assignable        decltype(declval<U&>() = declval<const U&>())
    // is_move_assignable        decltype(declval<U&>() = declval<U&&>())
    // is_destructible           decltype(declval<U&>().~U())
    // has_operator_plus         decltype(declval<U>() + declval<U>())
    // has_member_foo            decltype(declval<U>().foo())
    // is_class                  int U::*
    // is_base_of                Base* accepts Derived*

    template <typename Base, typename Derived>
    class is_base_of
    {
    private:
        static std::true_type test(const Base *);

        static std::false_type test(...);

    public:
        static constexpr bool value = decltype(test(declval<const Derived *>()))::value;
    };

    template <typename T>
    class is_something
    {
    private:
        // overload 1 — expression that is ONLY valid when property exists
        template <typename U>
        static std::true_type test(/* expression using U */);

        // overload 2 — always valid fallback
        template <typename U>
        static std::false_type test(...);

    public:
        static constexpr bool value =
            decltype(test<T>(std::declval<T>()))::value;
    };

    template <typename T>
    class is_class
    {
    private:
        template <typename U>
        static std::true_type test(int U::*);

        template <typename U>
        static std::false_type test(...);

    public:
        static constexpr bool value = decltype(test<T>(nullptr))::value;
    };

    template <typename T>
    class is_default_constructible
    {
    private:
        template <typename U>
        static std::true_type test(decltype(U{}) *);

        template <typename U>
        static std::false_type test(...);

    public:
        static constexpr bool value = decltype(test<T>(nullptr))::value;
    };

    template <typename T>
    class is_copy_constructible
    {
    private:
        template <typename U>
        static std::true_type test(decltype(U{declval<const U &>()}) *);

        template <typename U>
        static std::false_type test(...);

    public:
        static constexpr bool value = decltype(test<T>(nullptr))::value;
    };

    template <typename T>
    class is_move_constructible
    {
    private:
        template <typename U>
        static std::true_type test(decltype(U{declval<U &&>()}) *);

        template <typename U>
        static std::false_type test(...);

    public:
        static constexpr bool value = decltype(test<T>(nullptr))::value;
    };

    template <typename T>
    class is_copy_assignable
    {
    private:
        template <typename U>
        static std::true_type test(decltype(declval<U &>() = declval<const U &>()) *);

        template <typename U>
        static std::false_type test(...);

    public:
        static constexpr bool value = decltype(test<T>(nullptr))::value;
    };

    template <typename T>
    class is_move_assignable
    {
    private:
        template <typename U>
        static std::true_type test(decltype(declval<U &>() = declval<U &&>()) *);

        template <typename U>
        static std::false_type test(...);

    public:
        static constexpr bool value = decltype(test<T>(nullptr))::value;
    };

}

template <typename... Args>
void func(Args... args)
{
    std::cout << std::endl;
    std::cout << sizeof...(Args) << std::endl;
    std::cout << sizeof...(args) << std::endl;
}

class A
{
};
class B : public A
{
};
int main()
{
    // static_assert(my::is_pointer<int *>::value == true);
    // static_assert(my::is_pointer<int>::value == false);
    // static_assert(my::is_pointer<int *const>::value == true);
    // static_assert(my::is_pointer<int *volatile>::value == true);
    // int x;

    // func(1, 2, 5.6);
    std::cout << std::is_base_of_v<A, const B> << std::endl;

    std::cout << my::is_default_constructible<A>::value << std::endl;
}