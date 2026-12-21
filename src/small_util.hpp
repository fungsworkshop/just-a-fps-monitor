#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <new>
#include <string_view>
#include <utility>

namespace jfps {

/// Fixed-capacity null-terminated UTF-8 string with zero heap allocations.
template <size_t N>
struct SmallStr {
    static_assert(N >= 2, "SmallStr capacity must be at least 2");
    char   buf[N]{};
    size_t len = 0;

    SmallStr() = default;

    SmallStr(const char* s) { assign(s); }
    SmallStr(std::string_view sv) { assign(sv); }

    void clear() {
        buf[0] = '\0';
        len    = 0;
    }

    bool empty() const { return len == 0; }
    size_t size() const { return len; }
    const char* c_str() const { return buf; }
    char* data() { return buf; }
    std::string_view view() const { return std::string_view(buf, len); }
    operator std::string_view() const { return view(); }

    void assign(const char* s) {
        if (!s) {
            clear();
            return;
        }
        assign(s, std::strlen(s));
    }

    void assign(const char* s, size_t n) {
        if (!s || n == 0) {
            clear();
            return;
        }
        if (n >= N) n = N - 1;
        std::memcpy(buf, s, n);
        buf[n] = '\0';
        len    = n;
    }

    void assign(std::string_view sv) {
        assign(sv.data(), sv.size());
    }

    void append(const char* s) {
        if (!s) return;
        append(s, std::strlen(s));
    }

    void append(const char* s, size_t n) {
        if (!s || n == 0 || len + 1 >= N) return;
        size_t avail = (N - 1) - len;
        if (n > avail) n = avail;
        std::memcpy(buf + len, s, n);
        len += n;
        buf[len] = '\0';
    }

    void pop_back() {
        if (len > 0) {
            buf[--len] = '\0';
        }
    }

    char back() const { return len > 0 ? buf[len - 1] : '\0'; }

    bool operator==(const SmallStr& o) const {
        return len == o.len && (len == 0 || std::memcmp(buf, o.buf, len) == 0);
    }
    bool operator==(const char* s) const {
        return s && std::strcmp(buf, s) == 0;
    }
    bool operator==(std::string_view sv) const {
        return len == sv.size() && (len == 0 || std::memcmp(buf, sv.data(), len) == 0);
    }
};

/// Fixed-capacity null-terminated UTF-16 string with zero heap allocations.
template <size_t N>
struct SmallWStr {
    static_assert(N >= 2, "SmallWStr capacity must be at least 2");
    wchar_t buf[N]{};
    size_t  len = 0;

    SmallWStr() = default;

    SmallWStr(const wchar_t* s) { assign(s); }
    SmallWStr(std::wstring_view sv) { assign(sv); }

    void clear() {
        buf[0] = L'\0';
        len    = 0;
    }

    bool empty() const { return len == 0; }
    size_t size() const { return len; }
    const wchar_t* c_str() const { return buf; }
    wchar_t* data() { return buf; }
    std::wstring_view view() const { return std::wstring_view(buf, len); }
    operator std::wstring_view() const { return view(); }

    void assign(const wchar_t* s) {
        if (!s) {
            clear();
            return;
        }
        assign(s, std::wcslen(s));
    }

    void assign(const wchar_t* s, size_t n) {
        if (!s || n == 0) {
            clear();
            return;
        }
        if (n >= N) n = N - 1;
        std::memcpy(buf, s, n * sizeof(wchar_t));
        buf[n] = L'\0';
        len    = n;
    }

    void assign(std::wstring_view sv) {
        assign(sv.data(), sv.size());
    }

    void append(const wchar_t* s) {
        if (!s) return;
        append(s, std::wcslen(s));
    }

    void append(const wchar_t* s, size_t n) {
        if (!s || n == 0 || len + 1 >= N) return;
        size_t avail = (N - 1) - len;
        if (n > avail) n = avail;
        std::memcpy(buf + len, s, n * sizeof(wchar_t));
        len += n;
        buf[len] = L'\0';
    }

    bool operator==(const SmallWStr& o) const {
        return len == o.len && (len == 0 || std::memcmp(buf, o.buf, len * sizeof(wchar_t)) == 0);
    }
    bool operator!=(const SmallWStr& o) const { return !(*this == o); }
    bool operator==(const wchar_t* s) const {
        return s && std::wcscmp(buf, s) == 0;
    }
    bool operator!=(const wchar_t* s) const { return !(*this == s); }
};

/// Minimal malloc/realloc/free RAII buffer for POD types (zero libstdc++ dependency).
template <typename T>
class HeapBuf {
public:
    HeapBuf() = default;
    ~HeapBuf() { reset(); }

    HeapBuf(const HeapBuf&) = delete;
    HeapBuf& operator=(const HeapBuf&) = delete;

    HeapBuf(HeapBuf&& o) noexcept : ptr_(o.ptr_), size_(o.size_) {
        o.ptr_  = nullptr;
        o.size_ = 0;
    }
    HeapBuf& operator=(HeapBuf&& o) noexcept {
        if (this != &o) {
            reset();
            ptr_    = o.ptr_;
            size_   = o.size_;
            o.ptr_  = nullptr;
            o.size_ = 0;
        }
        return *this;
    }

    bool resize(size_t n) {
        if (n == 0) {
            reset();
            return true;
        }
        if (n == size_ && ptr_) return true;
        void* next = std::realloc(ptr_, n * sizeof(T));
        if (!next) return false;
        ptr_  = static_cast<T*>(next);
        size_ = n;
        return true;
    }

    void reset() {
        if (ptr_) {
            std::free(ptr_);
            ptr_ = nullptr;
        }
        size_ = 0;
    }

    T* data() { return ptr_; }
    const T* data() const { return ptr_; }
    size_t size() const { return size_; }
    bool empty() const { return size_ == 0; }
    T& operator[](size_t i) { return ptr_[i]; }
    const T& operator[](size_t i) const { return ptr_[i]; }

private:
    T*     ptr_  = nullptr;
    size_t size_ = 0;
};

/// Minimal malloc + placement-new RAII owner (replaces std::unique_ptr without libstdc++ operator new/delete).
template <typename T>
class HeapBox {
public:
    HeapBox() = default;
    HeapBox(std::nullptr_t) noexcept {}
    ~HeapBox() { reset(); }

    HeapBox(const HeapBox&) = delete;
    HeapBox& operator=(const HeapBox&) = delete;

    HeapBox(HeapBox&& o) noexcept : ptr_(o.ptr_) { o.ptr_ = nullptr; }
    HeapBox& operator=(HeapBox&& o) noexcept {
        if (this != &o) {
            reset();
            ptr_   = o.ptr_;
            o.ptr_ = nullptr;
        }
        return *this;
    }
    HeapBox& operator=(std::nullptr_t) noexcept {
        reset();
        return *this;
    }

    template <typename... Args>
    static HeapBox<T> make(Args&&... args) {
        void* mem = std::malloc(sizeof(T));
        if (!mem) return {};
        HeapBox<T> box;
        box.ptr_ = ::new (mem) T(std::forward<Args>(args)...);
        return box;
    }

    void reset() {
        if (ptr_) {
            ptr_->~T();
            std::free(ptr_);
            ptr_ = nullptr;
        }
    }

    T* get() const { return ptr_; }
    T* operator->() const { return ptr_; }
    T& operator*() const { return *ptr_; }
    explicit operator bool() const { return ptr_ != nullptr; }

private:
    T* ptr_ = nullptr;
};

} // namespace jfps
