#include "config.hpp"
#include <charconv>
#include <string>

namespace ej {
namespace {
Path executable_directory() {
    std::wstring name(32768, L'\0');
    const DWORD n = GetModuleFileNameW(nullptr, name.data(), static_cast<DWORD>(name.size()));
    if (!n || n >= name.size()) return {};
    name.resize(n);
    return long_path(Path(name)).parent_path();
}
std::string_view trim(std::string_view text) {
    const auto start = text.find_first_not_of(" \t\r");
    if (start == text.npos) return {};
    return text.substr(start, text.find_last_not_of(" \t\r") - start + 1);
}
std::optional<LONG> integer(std::string_view value) {
    LONG n{};
    const auto [pos, error] = std::from_chars(value.data(), value.data() + value.size(), n);
    if (error != std::errc{} || pos != value.data() + value.size()) return {};
    return n;
}
void boolean(bool& dest, std::string_view value) {
    if (value == "0" || value == "1") dest = value == "1";
}
Preferences parse(std::string_view input, Language language) {
    Preferences config;
    config.language = language;
    if (input.starts_with("\xef\xbb\xbf")) input.remove_prefix(3);
    if (input.find('\0') != input.npos) return config;
    std::string_view section;
    std::optional<LONG> x, y, width, height;
    while (!input.empty()) {
        const auto end = input.find('\n');
        const auto line = trim(input.substr(0, end));
        input.remove_prefix(end == input.npos ? input.size() : end + 1);
        if (line.empty() || line.starts_with(';') || line.starts_with('#')) continue;
        if (line.starts_with('[')) {
            section = line.ends_with(']') ? line : std::string_view{};
            continue;
        }
        const auto equal = line.find('=');
        if (equal == line.npos) continue;
        const auto key = trim(line.substr(0, equal)), value = trim(line.substr(equal + 1));
        if (section == "[General]" && key == "Language") {
            if (value == "en-US") config.language = Language::english;
            if (value == "zh-CN") config.language = Language::chinese;
        } else if (section == "[Security]") {
            if (key == "LockOnSessionLock") boolean(config.lock_session, value);
            else if (key == "LockOnSuspend") boolean(config.lock_suspend, value);
            else if (key == "AutoLockMinutes") {
                const auto n = integer(value);
                if (n && (*n == 0 || *n == 1 || *n == 5 || *n == 10 || *n == 30))
                    config.idle_minutes = static_cast<unsigned>(*n);
            }
        } else if (section == "[Window]") {
            if (key == "RememberPlacement") boolean(config.remember_placement, value);
            else if (key == "Maximized") boolean(config.maximized, value);
            else if (key == "X") x = integer(value);
            else if (key == "Y") y = integer(value);
            else if (key == "Width") width = integer(value);
            else if (key == "Height") height = integer(value);
            else if (key == "ReadingSplit") {
                if (const auto split = integer(value); split && *split >= 200 && *split <= 750)
                    config.reading_split = *split;
            }
        }
    }
    if (config.remember_placement && x && y && width && height &&
        *x >= -100000 && *x <= 100000 && *y >= -100000 && *y <= 100000 &&
        *width >= 240 && *width <= 32768 && *height >= 180 && *height <= 32768)
        config.placement = RECT{*x, *y, *x + *width, *y + *height};
    return config;
}
std::optional<Preferences> read_config(const Path& path, Language language) {
    if (path.empty()) return {};
    try {
        File file(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, OPEN_EXISTING);
        auto bytes = read_bounded(file, 16 * 1024);
        if (bytes.empty()) return parse({}, language);
        return parse({reinterpret_cast<const char*>(bytes.data()), bytes.size()}, language);
    } catch (...) { return {}; }
}
}

Language system_language() noexcept {
    wchar_t locale[LOCALE_NAME_MAX_LENGTH]{};
    if (LCIDToLocaleName(MAKELCID(GetUserDefaultUILanguage(), SORT_DEFAULT), locale, LOCALE_NAME_MAX_LENGTH, 0) &&
        (std::wstring_view(locale) == L"zh-CN" || std::wstring_view(locale) == L"zh-SG" ||
         std::wstring_view(locale).starts_with(L"zh-Hans")))
        return Language::chinese;
    return Language::english;
}
Config::Config() {
    const auto executable = executable_directory(), local = local_data_directory();
    if (!executable.empty()) portable_ = executable / L"config.ini";
    if (!local.empty()) fallback_ = local / L"config.ini";
}
Config::Config(Path portable, Path fallback)
    : portable_(std::move(portable)), fallback_(std::move(fallback)) {}
Preferences Config::load(Language default_language) {
    // An existing fallback comes from a previous failed portable write.
    if (auto prefs = read_config(fallback_, default_language)) {
        use_fallback_ = true;
        return *prefs;
    }
    return read_config(portable_, default_language).value_or(parse({}, default_language));
}
bool Config::save(const Preferences& config) noexcept {
    try {
        std::string text = "[General]\r\nLanguage=";
        text += config.language == Language::chinese ? "zh-CN" : "en-US";
        text += "\r\n\r\n[Security]\r\nLockOnSessionLock=" + std::to_string(config.lock_session);
        text += "\r\nLockOnSuspend=" + std::to_string(config.lock_suspend);
        text += "\r\nAutoLockMinutes=" + std::to_string(config.idle_minutes);
        text += "\r\n\r\n[Window]\r\nRememberPlacement=" + std::to_string(config.remember_placement);
        if (config.remember_placement && config.placement) {
            auto r = *config.placement;
            text += "\r\nX=" + std::to_string(r.left) + "\r\nY=" + std::to_string(r.top);
            text += "\r\nWidth=" + std::to_string(r.right - r.left);
            text += "\r\nHeight=" + std::to_string(r.bottom - r.top);
            text += "\r\nMaximized=" + std::to_string(config.maximized);
        }
        text += "\r\nReadingSplit=" + std::to_string(config.reading_split) + "\r\n";
        if (!use_fallback_ && !portable_.empty()) {
            try { write_atomic(portable_, ascii(text)); return true; }
            catch (...) {}
        }
        if (fallback_.empty()) return false;
        const auto target = long_path(fallback_);
        std::filesystem::create_directories(target.parent_path());
        write_atomic(target, ascii(text));
        use_fallback_ = true;
        return true;
    } catch (...) { return false; }
}
} // namespace ej
