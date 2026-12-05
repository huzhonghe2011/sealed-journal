#pragma once
#include "../util/types.hpp"
#include <bit>
#include <limits>

namespace ej {
class Reader {
    View remaining_;
public:
    explicit Reader(View v) : remaining_(v) {}
    View take(size_t n) {
        if (n > remaining_.size()) throw Truncated("Unexpected end of data.");
        View piece = remaining_.first(n);
        remaining_ = remaining_.subspan(n);
        return piece;
    }
    template<size_t N> Fixed<N> fixed() {
        Fixed<N> dst{};
        auto src = take(N);
        std::copy(src.begin(), src.end(), dst.begin());
        return dst;
    }
    uint32_t u32() {
        auto bytes = take(4);
        uint32_t x = 0;
        for (unsigned i = 0; i < 4; ++i) x |= uint32_t(bytes[i]) << (8 * i);
        return x;
    }
    uint64_t u64() {
        auto lo = u32();
        return lo | (uint64_t(u32()) << 32);
    }
    int32_t i32() { return std::bit_cast<int32_t>(u32()); }
    void literal(std::string_view s) { require(equal(take(s.size()), ascii(s)), "Invalid magic."); }
    void end() const { require(remaining_.empty(), "Unexpected trailing bytes."); }
};
class Writer {
    Out remaining_;
public:
    explicit Writer(Out dst) : remaining_(dst) {}
    void put(View bytes) {
        require(bytes.size() <= remaining_.size(), "Serialization overflow.");
        std::copy(bytes.begin(), bytes.end(), remaining_.begin());
        remaining_ = remaining_.subspan(bytes.size());
    }
    void literal(std::string_view s) { put(ascii(s)); }
    void u32(uint32_t x) {
        Fixed<4> bytes{};
        for (unsigned i = 0; i < 4; ++i) bytes[i] = static_cast<Byte>(x >> (8 * i));
        put(bytes);
    }
    void u64(uint64_t x) { u32(static_cast<uint32_t>(x)); u32(static_cast<uint32_t>(x >> 32)); }
    void i32(int32_t x) { u32(std::bit_cast<uint32_t>(x)); }
    void end() const { require(remaining_.empty(), "Incomplete serialization."); }
};
inline uint64_t checked_add(uint64_t a, uint64_t b) {
    if (b > std::numeric_limits<uint64_t>::max() - a) throw FormatError("Offset overflow.");
    return a + b;
}
} // namespace ej
