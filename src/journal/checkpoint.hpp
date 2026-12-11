#pragma once
#include "../util/file.hpp"
#include <optional>

namespace ej {
struct Cursor {
    uint64_t offset = 52, count = 0;
    Hash head{};
    uint64_t entries = 0, epoch = 0, policy_offset = 0, imports_remaining = 0;
    PublicKey writer{};
    bool operator==(const Cursor&) const = default;
};
enum class History { unchecked, no_baseline, matched, extended, rollback, replaced, fork, identity, unavailable };
inline bool trusted_for_write(History state) {
    return state == History::no_baseline || state == History::matched || state == History::extended;
}

class Staging;
class Checkpoints {
    File lock_;
    Path cursor_file_, path_file_;
    PublicKey key_;
    Hash path_id_;
    uint32_t version_;
    void write_cursor(const Cursor&) const;
    void bind_path(bool pending = false) const;
public:
    Checkpoints(const Path& root, const Path& archive_directory, const PublicKey&, uint32_t version = 1);
    std::optional<Cursor> known() const;
    void store(const Cursor&, bool update_cursor, bool replace_identity = false) const;
    static void publish_new(const Path& root, Staging& stage, const PublicKey& key, const Cursor& cursor);
};
History compare_history(const Cursor& current, const Cursor& known, bool found_known_boundary);
struct IdentityChanged : Error { IdentityChanged() : Error("Archive identity changed at this location.") {} };
} // namespace ej
