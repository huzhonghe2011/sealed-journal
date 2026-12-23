#pragma once
#include "dialogs.hpp"
#include "../journal/recycle.hpp"

namespace ej::gui {
std::optional<Location> choose_forget(HWND, const Path& root, std::span<const Location> pending);
bool confirm_recycle(HWND, const Location&);
bool path_confirm(HWND, const Path&, const wchar_t*, Text);
void check_backup(HWND, const Backup&, unsigned idle_minutes);
void cancel_copy(HWND) noexcept;
bool matches_backup(const Backup&, const Path&, const Report&);
} // namespace ej::gui
