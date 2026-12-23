#include "locations.hpp"

namespace ej {
bool same_archive(const Location& location, const Report& report) noexcept {
    return report.paired && report.status == Integrity::valid &&
           location.protocol == report.protocol && location.binding == report.binding;
}

bool vacant_location(const Path& path) noexcept {
    try {
        if (GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES || !missing(GetLastError())) return false;
        // ERROR_PATH_NOT_FOUND also occurs on disconnected drives. Require
        // positive evidence of a reachable ancestor (including a UNC share).
        const auto& name = path.native();
        if (!name.starts_with(L"\\\\?\\")) return false;
        size_t root = 7; // Keep the trailing slash in \\?\C:\ when opening a drive root.
        if (name.starts_with(L"\\\\?\\UNC\\")) {
            const auto server = name.find(L'\\', 8);
            if (server == name.npos) return false;
            root = name.find(L'\\', server + 1);
            if (root == name.npos) return false;
        } else if (name.size() < root || name[5] != L':' || name[6] != L'\\') return false;
        for (auto cut = name.rfind(L'\\'); cut != name.npos;) {
            try {
                File parent(name.substr(0, std::max(cut, root)), FILE_LIST_DIRECTORY,
                            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                            OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS);
                return GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES && missing(GetLastError());
            } catch (const FileError& error) {
                if (!missing(error.code) || cut <= root) return false;
            }
            cut = name.rfind(L'\\', cut - 1);
        }
    } catch (...) {}
    return false;
}
Presence probe_location(const Location& item) noexcept {
    try {
        const auto attributes = GetFileAttributesW(item.path.c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES)
            return vacant_location(item.path) ? Presence::missing : Presence::unavailable;
        if (!(attributes & FILE_ATTRIBUTE_DIRECTORY)) return Presence::missing;
        if (attributes & FILE_ATTRIBUTE_OFFLINE) return Presence::unavailable;
        unsigned absent = 0;
        for (auto leaf : {L"keys.dat", L"journal.dat"}) {
            const auto flags = GetFileAttributesW((item.path / leaf).c_str());
            if (flags == INVALID_FILE_ATTRIBUTES) {
                if (GetLastError() != ERROR_FILE_NOT_FOUND) return Presence::unavailable;
                ++absent;
            } else if (flags & FILE_ATTRIBUTE_OFFLINE) return Presence::unavailable;
        }
        if (absent == 2) return Presence::missing;
        if (absent) return Presence::incomplete;
        Journal check(item.path, ReadOnly::probe);
        const auto report = check.inspect(false);
        if (report.status != Integrity::valid) return Presence::incomplete;
        return same_archive(item, report) ? Presence::here : Presence::other;
    } catch (const FormatError&) { return Presence::incomplete; }
      catch (...) { return Presence::unavailable; }
}
} // namespace ej
