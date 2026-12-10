#pragma once
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <stdexcept>
#include <string_view>
#include <vector>

namespace ej {
using Byte = unsigned char;
using Bytes = std::vector<Byte>;
using View = std::span<const Byte>;
using Out = std::span<Byte>;
template<size_t N> using Fixed = std::array<Byte, N>;
using Hash = Fixed<32>;
using PublicKey = Fixed<32>;
using Nonce = Fixed<24>;

struct Error : std::runtime_error { using runtime_error::runtime_error; };
struct FormatError : Error { using Error::Error; };
struct Unsupported : FormatError { using FormatError::FormatError; };
struct Truncated : FormatError { using FormatError::FormatError; };
struct Authentication : Error { Authentication() : Error("Authentication failed.") {} };
inline void require(bool value, const char* message) {
    if (!value) throw FormatError(message);
}
inline View ascii(std::string_view s) {
    return {reinterpret_cast<const Byte*>(s.data()), s.size()};
}
inline bool equal(View a, View b) {
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin());
}
inline constexpr uint32_t max_text = 1024 * 1024, max_title = 1024;
} // namespace ej
