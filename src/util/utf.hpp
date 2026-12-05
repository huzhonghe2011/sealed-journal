#pragma once
#include "secure_buffer.hpp"
#include <windows.h>
namespace ej {
Secret from_wide(std::wstring_view text);
Secret to_wide(View utf8); // NUL-terminated UTF-16 allocation
void validate_text(View utf8);
inline const wchar_t* wide_data(const Secret& text) { return reinterpret_cast<const wchar_t*>(text.data()); }
} // namespace ej
