#pragma once
#include "locations.hpp"

namespace ej {
struct RecycleTarget {
    Location location;
    Cursor prefix;
    DWORD volume, high, low;
    bool operator==(const RecycleTarget&) const = default;
};
std::wstring confirmation_code();
bool code_matches(std::wstring_view expected, std::wstring_view entered) noexcept;
RecycleTarget recycle_target(const Location&, const Report&);
bool still_selected(const RecycleTarget&);
bool recycle_confirmed(HRESULT result, bool returned_item, bool vacant) noexcept;
bool recycle_journal(const Path& root, const RecycleTarget&);
} // namespace ej
