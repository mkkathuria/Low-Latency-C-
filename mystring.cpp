#include <iostream>
#include <cstring>    // strlen, memcpy, memcmp
#include <stdexcept>  // std::out_of_range
#include <algorithm>  // std::swap

// ---------------------------------------------------------------------------
// MyString — a simplified std::string implementation
//
// Memory layout:
//   data_  → heap-allocated char array of size (len_ + 1)
//   len_   → number of characters (NOT including '\0')
//   cap_   → total allocated bytes (always >= len_ + 1)
//
// Invariant: data_[len_] == '\0' always.
//   We maintain this so c_str() is free — no extra copy needed.
//
// Growth strategy: when we need more space, allocate 2x current capacity.
//   This makes repeated push_back() amortised O(1) — same as std::vector.
//   Without this, every push_back would realloc: O(N²) total for N appends.
// ---------------------------------------------------------------------------

class MyString {

    char*  data_;   // heap buffer, always null-terminated
    size_t len_;    // logical length (characters, no null)
    size_t cap_;    // allocated bytes (including space for null terminator)

    // -----------------------------------------------------------------------
    // Internal: allocate a fresh buffer of exactly `cap` bytes.
    // Called by constructors and grow().
    // We centralise allocation here so every code path goes through one place.
    // -----------------------------------------------------------------------
    void allocate(size_t cap) {
        data_ = new char[cap];
        cap_  = cap;
    }

    // -----------------------------------------------------------------------
    // Internal: grow the buffer to at least `min_cap` bytes.
    // Uses 2x growth to keep amortised push_back O(1).
    // -----------------------------------------------------------------------
    void grow(size_t min_cap) {
        size_t new_cap = cap_ * 2;
        if (new_cap < min_cap) new_cap = min_cap;

        char* new_data = new char[new_cap];

        // Copy existing content including the null terminator.
        memcpy(new_data, data_, len_ + 1);

        delete[] data_;   // free old buffer
        data_ = new_data;
        cap_  = new_cap;
    }

public:

    // =======================================================================
    // CONSTRUCTORS
    // =======================================================================

    // Default constructor — empty string.
    // We still allocate 1 byte for the null terminator so data_ is never null.
    // This avoids null checks everywhere else.
    MyString() : len_(0), cap_(1) {
        allocate(1);
        data_[0] = '\0';
    }

    // Construct from a C-string literal.
    // e.g. MyString s("hello");
    MyString(const char* str) {
        if (!str) str = "";             // treat nullptr as empty string
        len_ = strlen(str);
        allocate(len_ + 1);             // +1 for '\0'
        memcpy(data_, str, len_ + 1);   // copy content + null terminator
    }

    // Construct N copies of a character.
    // e.g. MyString s(5, 'x') → "xxxxx"
    MyString(size_t n, char c) : len_(n) {
        allocate(n + 1);
        memset(data_, c, n);   // fill n bytes with c
        data_[n] = '\0';
    }

    // =======================================================================
    // BIG THREE (pre-C++11 rule) / BIG FIVE (C++11 rule)
    //
    // Because we manage a raw heap pointer, the compiler-generated copy
    // constructor and copy assignment would do a SHALLOW copy — both objects
    // pointing at the same buffer. When either destructs, the other has a
    // dangling pointer. We must provide our own deep-copy versions.
    // =======================================================================

    // Copy constructor — deep copy.
    // Called when: MyString b = a;  or  MyString b(a);
    MyString(const MyString& other) : len_(other.len_) {
        allocate(other.cap_);
        memcpy(data_, other.data_, len_ + 1);
        // Note: we copy cap_ from other so the new string has the same
        // capacity, avoiding an immediate realloc if the user appends soon.
    }

    // Move constructor — steal the buffer, leave other in a valid empty state.
    // Called when: MyString b = std::move(a);
    // No allocation needed — we just take other's pointer.
    MyString(MyString&& other) noexcept
        : data_(other.data_), len_(other.len_), cap_(other.cap_)
    {
        // Leave other in a valid state so its destructor doesn't double-free.
        other.data_ = nullptr;
        other.len_  = 0;
        other.cap_  = 0;
    }

    // Copy assignment — copy-and-swap idiom.
    // We take `other` by VALUE (triggers copy constructor), then swap.
    // This gives us strong exception safety for free:
    //   if the copy throws, `this` is unchanged.
    MyString& operator=(MyString other) noexcept {
        swap(other);   // swap our guts with the copy
        return *this;  // other (old our guts) destructs here — old memory freed
    }
    // Note: this single operator= handles both copy-assign and move-assign.
    // When called with an rvalue, `other` is move-constructed (no allocation).

    // Destructor — must free the heap buffer.
    // Without this, every MyString goes out of scope and leaks memory.
    ~MyString() {
        delete[] data_;   // delete[] matches new char[]
    }

    // swap — exchange internals with another MyString.
    // Used by copy-and-swap above, and useful on its own.
    void swap(MyString& other) noexcept {
        std::swap(data_, other.data_);
        std::swap(len_,  other.len_);
        std::swap(cap_,  other.cap_);
    }

    // =======================================================================
    // ACCESSORS
    // =======================================================================

    size_t size()   const { return len_; }
    size_t length() const { return len_; }
    size_t capacity() const { return cap_; }
    bool   empty()  const { return len_ == 0; }

    // c_str(): return a null-terminated C string.
    // O(1) because we maintain '\0' at data_[len_] at all times.
    const char* c_str() const { return data_; }

    // operator[]: unchecked access (like std::string, no bounds check).
    char& operator[](size_t i)       { return data_[i]; }
    char  operator[](size_t i) const { return data_[i]; }

    // at(): bounds-checked access — throws on out-of-range.
    char& at(size_t i) {
        if (i >= len_) throw std::out_of_range("MyString::at");
        return data_[i];
    }

    char front() const { return data_[0]; }
    char back()  const { return data_[len_ - 1]; }

    // =======================================================================
    // MODIFIERS
    // =======================================================================

    // push_back: append one character.
    // Amortised O(1) because of 2x growth strategy.
    void push_back(char c) {
        if (len_ + 1 >= cap_)    // +1 for the new char, need space for '\0' too
            grow(len_ + 2);

        data_[len_++] = c;
        data_[len_]   = '\0';    // maintain invariant
    }

    void pop_back() {
        if (len_ == 0) return;
        data_[--len_] = '\0';    // shrink logical length, re-null-terminate
    }

    // append a C-string
    MyString& append(const char* str) {
        size_t slen    = strlen(str);
        size_t new_len = len_ + slen;

        if (new_len + 1 > cap_)
            grow(new_len + 1);

        memcpy(data_ + len_, str, slen + 1);  // copy str including its '\0'
        len_ = new_len;
        return *this;
    }

    // append another MyString
    MyString& append(const MyString& other) {
        return append(other.data_);
    }

    void clear() {
        len_     = 0;
        data_[0] = '\0';
        // We keep the allocated buffer — no reason to free it.
        // std::string does the same: clear() doesn't release memory.
    }

    // reserve: ensure capacity for at least `new_cap` bytes.
    // Useful to avoid repeated reallocs when you know the final size upfront.
    void reserve(size_t new_cap) {
        if (new_cap > cap_)
            grow(new_cap);
    }

    // =======================================================================
    // OPERATORS
    // =======================================================================

    // operator+= : append in-place
    MyString& operator+=(const MyString& other) { return append(other); }
    MyString& operator+=(const char* str)        { return append(str);   }
    MyString& operator+=(char c)                 { push_back(c); return *this; }

    // operator+ : concatenate, returns new string
    // We implement it in terms of += so there's only one code path.
    friend MyString operator+(MyString lhs, const MyString& rhs) {
        lhs += rhs;
        return lhs;   // move-constructed on return (NRVO or move)
    }

    // Comparison operators — lexicographic, using memcmp.
    // memcmp is faster than a manual loop — the compiler/libc uses SIMD.
    bool operator==(const MyString& o) const {
        return len_ == o.len_ && memcmp(data_, o.data_, len_) == 0;
    }
    bool operator!=(const MyString& o) const { return !(*this == o); }
    bool operator< (const MyString& o) const {
        int r = memcmp(data_, o.data_, std::min(len_, o.len_));
        return r < 0 || (r == 0 && len_ < o.len_);
    }
    bool operator> (const MyString& o) const { return o < *this; }
    bool operator<=(const MyString& o) const { return !(o < *this); }
    bool operator>=(const MyString& o) const { return !(*this < o); }

    // operator<< : print to ostream
    friend std::ostream& operator<<(std::ostream& os, const MyString& s) {
        os.write(s.data_, s.len_);   // write exactly len_ bytes — no strlen needed
        return os;
    }

    // =======================================================================
    // SEARCH / SUBSTRING
    // =======================================================================

    // find: return index of first occurrence of `c`, or npos if not found.
    static constexpr size_t npos = static_cast<size_t>(-1);  // same as std::string::npos

    size_t find(char c, size_t from = 0) const {
        for (size_t i = from; i < len_; i++)
            if (data_[i] == c) return i;
        return npos;
    }

    size_t find(const char* needle, size_t from = 0) const {
        size_t nlen = strlen(needle);
        if (nlen == 0)    return from;
        if (nlen > len_)  return npos;

        // Naive O(N*M) search — good enough for an interview.
        // Real std::string uses two-way or BMH algorithm.
        for (size_t i = from; i <= len_ - nlen; i++) {
            if (memcmp(data_ + i, needle, nlen) == 0)
                return i;
        }
        return npos;
    }

    // substr: return a new MyString from position `pos` of length `count`.
    MyString substr(size_t pos, size_t count = npos) const {
        if (pos > len_) throw std::out_of_range("MyString::substr");

        // Clamp count to what's actually available.
        if (count == npos || pos + count > len_)
            count = len_ - pos;

        MyString result;
        result.reserve(count + 1);
        memcpy(result.data_, data_ + pos, count);
        result.data_[count] = '\0';
        result.len_         = count;
        return result;
    }

    // =======================================================================
    // ITERATORS  (minimal: just enough for range-for)
    // =======================================================================

    char* begin() { return data_; }
    char* end()   { return data_ + len_; }

    const char* begin() const { return data_; }
    const char* end()   const { return data_ + len_; }
};


// ===========================================================================
// TESTS
// ===========================================================================

int main() {
    // ---- Construction ----
    MyString s1("hello");
    MyString s2(3, 'x');        // "xxx"
    MyString s3;                // ""

    std::cout << s1 << "\n";   // hello
    std::cout << s2 << "\n";   // xxx
    std::cout << "empty: " << s3.empty() << "\n";  // 1

    // ---- Copy and move ----
    MyString s4 = s1;                   // copy constructor
    MyString s5 = std::move(s2);        // move constructor: s2 is now empty
    std::cout << s4 << "\n";           // hello
    std::cout << s5 << "\n";           // xxx

    // ---- Append / operator+ ----
    MyString s6 = s1 + MyString(" world");
    std::cout << s6 << "\n";           // hello world

    s6 += "!";
    std::cout << s6 << "\n";           // hello world!

    // ---- push_back loop ----
    MyString s7;
    for (char c : {'a','b','c','d','e'})
        s7.push_back(c);
    std::cout << s7 << "\n";           // abcde

    // ---- at() bounds check ----
    try {
        s7.at(100);
    } catch (const std::out_of_range& e) {
        std::cout << "caught: " << e.what() << "\n";
    }

    // ---- find / substr ----
    MyString s8("hello world");
    size_t pos = s8.find('o');
    std::cout << "find 'o': " << pos << "\n";      // 4

    MyString sub = s8.substr(6, 5);
    std::cout << "substr: " << sub << "\n";        // world

    // ---- comparison ----
    MyString a("apple"), b("banana");
    std::cout << (a < b) << "\n";    // 1  (apple < banana lexicographically)
    std::cout << (a == a) << "\n";   // 1

    // ---- range-for ----
    for (char c : s1)
        std::cout << c << " ";
    std::cout << "\n";               // h e l l o

    // ---- copy assignment (copy-and-swap) ----
    MyString s9("original");
    s9 = s1;
    std::cout << s9 << "\n";        // hello

    return 0;
}
