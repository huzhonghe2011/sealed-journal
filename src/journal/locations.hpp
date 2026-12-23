#pragma once
#include "journal.hpp"

namespace ej {
struct Location {
    Path path;
    Protocol protocol;
    Hash binding;
    Fixed<16> generation;
    bool operator==(const Location&) const = default;
};
struct LocationList {
    std::vector<Location> items;
    std::vector<Location> retry;
    size_t unreadable = 0;
};
enum class Presence { here, missing, unavailable, incomplete, other };
enum class Cleanup { forgotten, recycled };

Location remember_location(const Path& root, const Path& resolved, const Report&);
LocationList list_locations(const Path& root);
std::optional<Location> saved_location(const Path& root, const Path& resolved);
// No archive mutations. Recycled items additionally require a positively vacant path.
void forget_location(const Path& root, const Location&, Cleanup);
bool mark_cleanup_pending(const Path& root, const Location&) noexcept;
Presence probe_location(const Location&) noexcept;
bool vacant_location(const Path&) noexcept;
bool same_archive(const Location&, const Report&) noexcept;
} // namespace ej
