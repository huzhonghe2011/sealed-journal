#pragma once
#include "../util/file.hpp"
#include <optional>

namespace ej {
struct Cursor {
    uint64_t offset = 52, count = 0;
    Hash head{};
    bool operator==(const Cursor&) const = default;
};
enum class History { unchecked, no_baseline, matched, extended, rollback, replaced, fork, identity, unavailable };
inline bool trusted_for_write(History state) {
    return state == History::no_baseline || state == History::matched || state == History::extended;
}

class Checkpoints {
    File lock_;
    Path cursor_file_, path_file_;
    PublicKey key_;
    Hash path_id_;
public:
    Checkpoints(const Path& root, const Path& archive_directory, const PublicKey&);
    std::optional<Cursor> known() const;
    void store(const Cursor&, bool update_cursor, bool replace_identity = false) const;
};
History compare_history(const Cursor& current, const Cursor& known, bool found_known_boundary);
struct IdentityChanged : Error { IdentityChanged() : Error("Archive identity changed at this location.") {} };
} // namespace ej
