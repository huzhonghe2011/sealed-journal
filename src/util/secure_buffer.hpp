#pragma once
#include "types.hpp"
#include <sodium.h>
#include <new>
#include <utility>

namespace ej {
// Guarded, fixed-size allocation. A move transfers ownership without copying bytes.
class Secret {
    Byte* data_{};
    size_t size_{};
public:
    Secret() = default;
    explicit Secret(size_t n) : size_(n) {
        if (n && !(data_ = static_cast<Byte*>(sodium_malloc(n)))) throw std::bad_alloc{};
    }
    ~Secret() { clear(); }
    Secret(const Secret&) = delete;
    Secret& operator=(const Secret&) = delete;
    Secret(Secret&& other) noexcept { swap(other); }
    Secret& operator=(Secret&& other) noexcept {
        if (this != &other) { clear(); swap(other); }
        return *this;
    }
    void swap(Secret& other) noexcept {
        std::swap(data_, other.data_);
        std::swap(size_, other.size_);
    }
    void clear() noexcept {
        if (data_) sodium_free(data_); // libsodium wipes the allocation before freeing.
        data_ = nullptr;
        size_ = 0;
    }
    // sodium_malloc attempts locking internally but does not report its outcome.
    bool lock_memory() noexcept { return data_ && sodium_mlock(data_, size_) == 0; }
    Byte* data() { return data_; }
    const Byte* data() const { return data_; }
    size_t size() const { return size_; }
    Out out() { return {data_, size_}; }
    View view() const { return {data_, size_}; }
};
// Wipe trivially-copyable stack values even on exception paths.
template<class T> class WipeOnExit {
    T& value_;
public:
    explicit WipeOnExit(T& value) : value_(value) {}
    WipeOnExit(const WipeOnExit&) = delete;
    WipeOnExit& operator=(const WipeOnExit&) = delete;
    ~WipeOnExit() { sodium_memzero(&value_, sizeof value_); }
};
} // namespace ej
