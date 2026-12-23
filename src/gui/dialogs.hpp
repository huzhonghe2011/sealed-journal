#pragma once
#include "strings.hpp"
#include "open_flow.hpp"
#include "../journal/protocol.hpp"
#include "../util/secure_buffer.hpp"
#include <optional>
#include <shellapi.h>

namespace ej::gui {
struct Passwords { Secret current, replacement; };
enum class Picker { open, create, backup, migration_source, migration_target };
enum class PasswordUse { reading, writing, source, destination, backup };
std::optional<Passwords> ask_passwords(HWND owner, int resource, PasswordUse use = PasswordUse::reading);
std::optional<bool> choose_write_protection(HWND owner);
std::optional<bool> choose_migration_source(HWND owner);
std::optional<Protocol> choose_migration_version(HWND, Protocol source, std::span<const Protocol>, bool unanchored);
void cancel_passwords(HWND owner) noexcept;
std::optional<Path> choose_journal(HWND owner, Picker);
Secret read_control(HWND control, size_t limit);
void erase_control(HWND control) noexcept;
void notice(HWND owner, const wchar_t* message) noexcept;
void show_error(HWND owner, const char* message) noexcept;
bool confirm(HWND owner, const wchar_t* message, Text accept);
DraftChoice ask_draft(HWND owner, bool has_original, bool closing = false);
Path drop_directory(HDROP);
} // namespace ej::gui
