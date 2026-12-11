#pragma once
#include "../util/file.hpp"

namespace ej {
inline bool staged_directory_name(const Path& path) {
    auto name = path.filename().wstring();
    // Windows file names are normally case-insensitive.
    return name.size() >= 15 &&
           CompareStringOrdinal(name.data(), 15, L".journal-stage-", 15, TRUE) == CSTR_EQUAL;
}
class Staging {
    Path target_, temp_;
    bool published_ = false;
public:
    explicit Staging(const Path& target);
    ~Staging();
    Staging(const Staging&) = delete;
    Staging& operator=(const Staging&) = delete;
    const Path& target() const { return target_; }
    const Path& temp() const { return temp_; }
    void require_vacant_target() const;
    void publish();
};
} // namespace ej
