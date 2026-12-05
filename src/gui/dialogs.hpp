#pragma once
#include "strings.hpp"
#include "open_flow.hpp"
#include "../util/secure_buffer.hpp"
#include <optional>
#include <shellapi.h>

namespace ej::gui {
struct Passwords { Secret current, replacement; };
enum class Picker { open, create, backup };
std::optional<Passwords> ask_passwords(HWND owner, int resource);
void cancel_passwords(HWND owner) noexcept;
std::optional<Path> choose_journal(HWND owner, Picker);
Secret read_control(HWND control, size_t limit);
void erase_control(HWND control) noexcept;
void notice(HWND owner, const wchar_t* message) noexcept;
void show_error(HWND owner, const char* message) noexcept;
bool confirm(HWND owner, const wchar_t* message, Text accept);
DraftChoice ask_draft(HWND owner, bool has_original);
Path drop_directory(HDROP);
} // namespace ej::gui
