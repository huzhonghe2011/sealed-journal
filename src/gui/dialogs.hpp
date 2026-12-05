#pragma once
#include "../util/file.hpp"
#include "../util/secure_buffer.hpp"
#include <optional>
namespace ej::gui {
struct Passwords { Secret current, replacement; };
std::optional<Passwords> ask_passwords(HWND, int resource);
std::optional<Path> choose_journal(HWND, bool create);
Secret read_control(HWND, size_t limit);
void erase_control(HWND) noexcept;
void show_error(HWND, const char* ascii_message);
} // namespace ej::gui
