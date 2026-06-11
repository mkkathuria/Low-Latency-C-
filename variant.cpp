#include <iostream>
#include <stdexcept>
#include <type_traits>

// ─────────────────────────────────────────
// Helper 1: find max size/align at compile time
// ─────────────────────────────────────────
template <typename... Types>
struct MaxSize
{
    static constexpr size_t value = std::max({sizeof(Types)...});
};

template <typename... Types>
struct MaxAlign
{
    static constexpr size_t value = std::max({alignof(Types)...});
};

// ─────────────────────────────────────────
// Helper 2: get index of type T in type list
// ─────────────────────────────────────────
template <typename T, typename... Types>
constexpr int type_index()
{
    int i = 0;
    for (bool match : {std::is_same_v<T, Types>...})
    {
        if (match)
            return i;
        i++;
    }
    return -1; // not found
}

// ─────────────────────────────────────────
// Variant
// ─────────────────────────────────────────
template <typename... Types>
class Variant
{

    alignas(MaxAlign<Types...>::value) unsigned char storage[MaxSize<Types...>::value];

    int active = -1; // -1 means empty, otherwise index of active type

public:
    // ── construct from a value ──
    template <typename T>
    Variant(T &&val)
    {
        constexpr int idx = type_index<std::decay_t<T>, Types...>();
        static_assert(idx != -1, "Type not in Variant");

        new (storage) std::decay_t<T>(std::forward<T>(val));
        active = idx;
    }

    // ── destructor ──
    ~Variant()
    {
        reset();
    }

    // ── assign a new value ──
    template <typename T>
    Variant &operator=(T &&val)
    {
        constexpr int idx = type_index<std::decay_t<T>, Types...>();
        static_assert(idx != -1, "Type not in Variant");

        reset();
        new (storage) std::decay_t<T>(std::forward<T>(val));
        active = idx;
        return *this;
    }

    // ── get value (throws if wrong type) ──
    template <typename T>
    T &get()
    {
        constexpr int idx = type_index<T, Types...>();
        if (active != idx)
            throw std::bad_variant_access{};
        return *reinterpret_cast<T *>(storage);
    }

    // ── check active type ──
    template <typename T>
    bool holds() const
    {
        return active == type_index<T, Types...>();
    }

    // ── index of active type ──
    int index() const { return active; }

    // ── visit ──
    template <typename Visitor>
    void visit(Visitor &&vis)
    {
        int i = 0;
        // fold expression: try each type, call visitor if it matches
        ((i++ == active
              ? (vis(*reinterpret_cast<Types *>(storage)), true)
              : false) ||
         ...);
    }

private:
    // ── destroy active object ──
    void reset()
    {
        if (active == -1)
            return;
        int i = 0;
        // fold expression: find active type, call its destructor
        ((i++ == active
              ? (reinterpret_cast<Types *>(storage)->~Types(), true)
              : false) ||
         ...);
        active = -1;
    }
};