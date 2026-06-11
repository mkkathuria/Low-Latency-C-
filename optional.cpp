template <typename T>
class Optional
{
private:
    alignas(T) unsigned char storage[sizeof(T)]; // raw buffer, properly aligned
    bool has_value_ = false;

public:
    // --- Constructors ---

    Optional() : has_value_(false) {}

    Optional(const T &val) : has_value_(true)
    {
        new (storage) T(val); // placement new — construct in-place
    }

    Optional(T &&val) : has_value_(true)
    {
        new (storage) T(std::move(val));
    }

    // --- Copy ---

    Optional(const Optional &other) : has_value_(other.has_value_)
    {
        if (has_value_)
            new (storage) T(*other); // copy construct into our buffer
    }

    Optional &operator=(const Optional &other)
    {
        if (this == &other)
            return *this;

        if (has_value_ && other.has_value_)
        {
            **this = *other; // both have value — just assign
        }
        else if (other.has_value_)
        {
            new (storage) T(*other); // we were empty — construct
            has_value_ = true;
        }
        else
        {
            reset(); // other is empty — destroy ours
        }
        return *this;
    }

    // --- Move ---

    Optional(Optional &&other) : has_value_(other.has_value_)
    {
        if (has_value_)
        {
            new (storage) T(std::move(*other));
            other.reset();
        }
    }

    Optional &operator=(Optional &&other)
    {
        if (this == &other)
            return *this;

        if (has_value_ && other.has_value_)
        {
            **this = std::move(*other);
        }
        else if (other.has_value_)
        {
            new (storage) T(std::move(*other));
            has_value_ = true;
        }
        else
        {
            reset();
        }
        other.reset();
        return *this;
    }

    // --- Destructor ---

    ~Optional()
    {
        reset();
    }

    // --- Observers ---

    bool has_value() const { return has_value_; }
    explicit operator bool() const { return has_value_; }

    T &value()
    {
        if (!has_value_)
            throw std::bad_optional_access{};
        return *reinterpret_cast<T *>(storage);
    }

    const T &value() const
    {
        if (!has_value_)
            throw std::bad_optional_access{};
        return *reinterpret_cast<const T *>(storage);
    }

    T &operator*() { return *reinterpret_cast<T *>(storage); }
    const T &operator*() const { return *reinterpret_cast<const T *>(storage); }

    T *operator->() { return reinterpret_cast<T *>(storage); }
    const T *operator->() const { return reinterpret_cast<const T *>(storage); }

    T value_or(T &&default_val) const
    {
        return has_value_ ? **this : static_cast<T>(std::forward<T>(default_val));
    }

    // --- Modifiers ---

    void reset()
    {
        if (has_value_)
        {
            reinterpret_cast<T *>(storage)->~T(); // explicit destructor call
            has_value_ = false;
        }
    }

    template <typename... Args>
    void emplace(Args &&...args)
    {
        reset();
        new (storage) T(std::forward<Args>(args)...);
        has_value_ = true;
    }
};