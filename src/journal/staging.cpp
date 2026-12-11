#include "staging.hpp"

namespace ej {
Staging::Staging(const Path& requested) {
    const auto absolute = long_path(requested);
    require(absolute.has_filename() && absolute.filename() != L"." && absolute.filename() != L".." &&
            !staged_directory_name(absolute), "Choose a new journal directory name.");
    target_ = resolved_directory(absolute.parent_path()) / absolute.filename();
    require_vacant_target();
    temp_ = temporary_name(target_.parent_path(), L".journal-stage-");
    if (!CreateDirectoryW(temp_.c_str(), nullptr)) throw FileError("Cannot create staging directory.", GetLastError());
}
Staging::~Staging() {
    if (!published_) {
        try {
            DeleteFileW((temp_ / L"keys.dat").c_str());
            DeleteFileW((temp_ / L"journal.dat").c_str());
            RemoveDirectoryW(temp_.c_str());
        } catch (...) {}
    }
}
void Staging::require_vacant_target() const {
    const DWORD attributes = GetFileAttributesW(target_.c_str());
    require(attributes == INVALID_FILE_ATTRIBUTES && missing(GetLastError()), "Choose a new journal directory name.");
}
void Staging::publish() {
    if (!MoveFileExW(temp_.c_str(), target_.c_str(), MOVEFILE_WRITE_THROUGH))
        throw FileError("Cannot publish new directory. Destination must be a new name.", GetLastError());
    published_ = true;
}
} // namespace ej
