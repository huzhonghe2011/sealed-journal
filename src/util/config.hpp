#pragma once
#include "file.hpp"
#include <optional>

namespace ej {
enum class Language { english, chinese };

struct Preferences {
    Language language = Language::english;
    bool lock_session = true, lock_suspend = true;
    unsigned idle_minutes = 0;
    bool remember_placement = true;
    std::optional<RECT> placement;
    bool maximized = false;
    int reading_split = 360; // Thousandths of the available reading width.
};
Language system_language() noexcept;
class Config {
    Path portable_, fallback_;
    bool use_fallback_ = false;
public:
    Config();
    Config(Path portable, Path fallback);
    Preferences load(Language default_language);
    bool save(const Preferences&) noexcept;
};
} // namespace ej
