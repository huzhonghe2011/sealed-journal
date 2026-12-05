#include "utf.hpp"
#include <climits>
namespace ej {
Secret from_wide(std::wstring_view text) {
    if (text.empty()) return {};
    require(text.size() <= INT_MAX, "Text is too long.");
    auto n = static_cast<int>(text.size());
    int count = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(), n, nullptr, 0, nullptr, nullptr);
    require(count > 0, "Invalid UTF-16.");
    Secret result(static_cast<size_t>(count));
    if (WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(), n,
            reinterpret_cast<char*>(result.data()), count, nullptr, nullptr) != count)
        throw Error("Text conversion failed.");
    return result;
}
void validate_text(View s) {
    require(!s.empty() && s.size() <= max_text, "Entry must contain 1 through 1048576 UTF-8 bytes.");
    require(std::find(s.begin(), s.end(), 0) == s.end(), "Entry contains a NUL byte.");
    require(MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, reinterpret_cast<const char*>(s.data()),
            static_cast<int>(s.size()), nullptr, 0) > 0, "Invalid UTF-8.");
}
Secret to_wide(View s) {
    validate_text(s);
    auto chars = reinterpret_cast<const char*>(s.data());
    int count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, chars, static_cast<int>(s.size()), nullptr, 0);
    // sodium_malloc need not align odd-sized allocations. This size is a multiple of wchar_t.
    Secret result((static_cast<size_t>(count) + 1) * sizeof(wchar_t));
    auto ptr = reinterpret_cast<wchar_t*>(result.data());
    if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, chars, static_cast<int>(s.size()), ptr, count) != count)
        throw Error("Text conversion failed.");
    ptr[count] = 0;
    return result;
}
} // namespace ej
