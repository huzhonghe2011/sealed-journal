#include "checkpoint.hpp"
#include "locations.hpp"
#include <cstring>
#include "staging.hpp"
#include "v2.hpp"
#include <dpapi.h>

namespace ej {
namespace {
struct ProtectedBlob {
    DATA_BLOB value{};
    ~ProtectedBlob() {
        if (value.pbData) {
            sodium_memzero(value.pbData, value.cbData);
            LocalFree(value.pbData);
        }
    }
    View view() const { return {value.pbData, value.cbData}; }
};
std::wstring hex(const Hash& hash) {
    char encoded[65]{};
    sodium_bin2hex(encoded, sizeof encoded, hash.data(), hash.size());
    return {encoded, encoded + 64};
}
File lock_store(const Path& root) {
    if (root.empty()) throw Error("Local history is unavailable.");
    std::filesystem::create_directories(root);
    // Exclusive for the full check/write/update transaction, including other copies of the archive.
    return File(root / L"history.lock", GENERIC_READ | GENERIC_WRITE, 0, OPEN_ALWAYS);
}
std::optional<Bytes> read_protected(const Path& path, size_t limit = 152) {
    Bytes encoded;
    try {
        File file(path, GENERIC_READ, FILE_SHARE_READ, OPEN_EXISTING);
        encoded = read_bounded(file, limit + 16 * 1024);
    } catch (const FileError& e) {
        if (e.code == ERROR_FILE_NOT_FOUND) return std::nullopt;
        throw;
    }
    DATA_BLOB input{static_cast<DWORD>(encoded.size()), encoded.data()};
    ProtectedBlob decrypted;
    if (!CryptUnprotectData(&input, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN,
                            &decrypted.value)) throw Error("Cannot decrypt local history.");
    require(decrypted.value.cbData <= limit, "Invalid local history.");
    return Bytes(decrypted.view().begin(), decrypted.view().end());
}
void protect(const Path& path, Bytes bytes) {
    DATA_BLOB input{static_cast<DWORD>(bytes.size()), bytes.data()};
    ProtectedBlob encrypted;
    if (!CryptProtectData(&input, L"Sealed Journal", nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN,
                          &encrypted.value)) throw Error("Cannot protect local history.");
    write_atomic(path, encrypted.view());
}
struct BoundIdentity { uint32_t version; PublicKey key; bool pending; };
std::optional<BoundIdentity> path_identity(const Path& file, const Hash& id) {
    auto bytes = read_protected(file);
    if (!bytes) return std::nullopt;
    Reader r(*bytes);
    const auto magic = r.take(4);
    const bool pending = equal(magic, ascii("EJPN"));
    const auto version = r.u32();
    require(((version == 1 || version == 2) && equal(magic, ascii("EJLP"))) || (version == 2 && pending),
            "Invalid local path identity.");
    require(equal(r.take(32), id), "Invalid local path identity.");
    const auto key = r.fixed<32>();
    r.end();
    return BoundIdentity{version, key, pending};
}
}
Checkpoints::Checkpoints(const Path& root, const Path& archive_directory, const PublicKey& key, uint32_t version)
    : lock_(lock_store(root)), key_(key), version_(version) {
    const auto& name = archive_directory.native();
    path_id_ = digest({reinterpret_cast<const Byte*>(name.data()), name.size() * sizeof(wchar_t)});
    cursor_file_ = root / (hex(digest(key)) + (version == 1 ? L".checkpoint" : L".v2-checkpoint"));
    path_file_ = root / (hex(path_id_) + L".identity");
}
std::optional<Cursor> Checkpoints::known() const {
    const auto stored_key = path_identity(path_file_, path_id_);
    if (stored_key && (stored_key->version != version_ || stored_key->key != key_)) throw IdentityChanged();
    auto bytes = read_protected(cursor_file_);
    if (!bytes) {
        if (stored_key) throw Error("Known local checkpoint is missing.");
        return std::nullopt;
    }
    Reader r(*bytes);
    r.literal("EJCP");
    require(r.u32() == version_ && equal(r.take(32), key_), "Invalid local checkpoint identity.");
    Cursor cursor{r.u64(), r.u64(), r.fixed<32>()};
    if (version_ == 2) {
        cursor.entries = r.u64(); cursor.epoch = r.u64();
        cursor.policy_offset = r.u64(); cursor.imports_remaining = r.u64();
        cursor.writer = r.fixed<32>();
    }
    r.end();
    if (version_ == 2) {
        require(cursor.offset >= v2::header_size && cursor.offset <= INT64_MAX && cursor.count > 0 &&
                cursor.count <= (cursor.offset - v2::header_size) / v2::policy_record_size && cursor.entries < cursor.count &&
                cursor.epoch < cursor.count && cursor.policy_offset >= v2::header_size &&
                cursor.policy_offset < cursor.offset && cursor.imports_remaining == 0,
                "Invalid local checkpoint boundary.");
        return cursor;
    }
    require(cursor.offset >= header_size && cursor.offset <= INT64_MAX &&
            cursor.count <= (cursor.offset - header_size) / min_record &&
            (cursor.count || cursor == Cursor{}), "Invalid local checkpoint boundary.");
    return cursor;
}
void Checkpoints::write_cursor(const Cursor& cursor) const {
    Bytes bytes(version_ == 1 ? 88 : 152);
    Writer w(bytes);
    w.literal("EJCP"); w.u32(version_); w.put(key_);
    w.u64(cursor.offset); w.u64(cursor.count); w.put(cursor.head);
    if (version_ == 2) {
        w.u64(cursor.entries); w.u64(cursor.epoch); w.u64(cursor.policy_offset); w.u64(cursor.imports_remaining); w.put(cursor.writer);
    }
    w.end();
    protect(cursor_file_, std::move(bytes));
}
void Checkpoints::bind_path(bool pending) const {
    Bytes bytes(72);
    Writer w(bytes);
    w.literal(pending ? "EJPN" : "EJLP"); w.u32(version_); w.put(path_id_); w.put(key_); w.end();
    protect(path_file_, std::move(bytes));
}
void Checkpoints::store(const Cursor& cursor, bool update_cursor, bool replace_identity) const {
    const auto binding = path_identity(path_file_, path_id_);
    if (binding && (binding->key != key_ || binding->version != version_) &&
        (!replace_identity || binding->version == 2 || version_ == 2)) throw IdentityChanged();
    // Reopening a verified archive can finish publication. Commit its binding
    // before allowing the caller to advance the cursor or write to the archive.
    if (binding && binding->pending) bind_path(false);
    if (update_cursor) write_cursor(cursor);
    if (replace_identity || !binding) bind_path(false);
}
void Checkpoints::publish_new(const Path& root, Staging& stage, const PublicKey& key, const Cursor& cursor) {
    const Checkpoints checkpoint(root, stage.target(), key, 2);
    const auto binding = path_identity(checkpoint.path_file_, checkpoint.path_id_);
    if (binding && !binding->pending) throw IdentityChanged();
    stage.require_vacant_target();
    require(!read_protected(checkpoint.cursor_file_), "New journal identity already has a local checkpoint.");
    checkpoint.write_cursor(cursor);
    // Block other identities while publishing. Only a vacant destination permits
    // a new attempt to supersede a reservation left by an unfinished publication.
    checkpoint.bind_path(true);
    try {
        stage.publish();
    } catch (...) {
        // The store lock is still held, and this attempt owns the provisional binding.
        DeleteFileW(checkpoint.path_file_.c_str());
        throw;
    }
    try {
        checkpoint.bind_path(false);
    } catch (...) {
        throw Error("The journal directory was created, but local history could not be finalized. Reopen it to retry.");
    }
}
History compare_history(const Cursor& current, const Cursor& known, bool found_known_boundary) {
    if (current.count < known.count) return History::rollback;
    if (current.count == known.count) return current == known ? History::matched : History::replaced;
    return found_known_boundary ? History::extended : History::fork;
}
} // namespace ej

namespace ej {
namespace {
Hash location_id(const Path& resolved) {
    const auto& name = resolved.native();
    return digest({reinterpret_cast<const Byte*>(name.data()), name.size() * sizeof(wchar_t)});
}
Path location_file(const Path& root, const Path& path) {
    return root / (hex(location_id(path)) + L".location");
}
// Keep legacy EJLP / EJPN and both cursor formats unchanged. One independently
// replaceable DPAPI blob per path lets a damaged item fail in isolation.
void write_location(const Path& file, const Location& item, bool pending) {
    const auto& name = item.path.native();
    Bytes bytes(68 + name.size() * sizeof(wchar_t));
    Writer w(bytes);
    w.literal("EJLC"); w.u32(1); w.u32(static_cast<uint32_t>(item.protocol));
    w.put(item.binding); w.put(item.generation); w.u32(pending ? 1 : 0); w.u32(static_cast<uint32_t>(name.size()));
    w.put({reinterpret_cast<const Byte*>(name.data()), name.size() * sizeof(wchar_t)});
    w.end();
    protect(file, std::move(bytes));
}
std::optional<Location> decode_location(const Path& file, bool* retry = nullptr) {
    auto bytes = read_protected(file, 80 * 1024);
    if (!bytes) return {};
    Reader r(*bytes);
    r.literal("EJLC");
    require(r.u32() == 1, "Invalid local history.");
    const auto protocol = r.u32();
    require(protocol == 1 || protocol == 2, "Invalid local history.");
    auto binding = r.fixed<32>();
    auto generation = r.fixed<16>();
    const auto pending = r.u32();
    require(pending <= 1, "Invalid local history.");
    if (retry) *retry = pending != 0;
    const auto length = r.u32();
    require(length && length <= 32767, "Invalid local history.");
    auto raw = r.take(length * sizeof(wchar_t));
    r.end();
    std::wstring name(length, L'\0');
    std::memcpy(name.data(), raw.data(), raw.size());
    require(name.starts_with(L"\\\\?\\") && name.find(L'\0') == name.npos &&
            location_file(file.parent_path(), name) == file, "Invalid local history.");
    return Location{Path(name), static_cast<Protocol>(protocol), binding, generation};
}
void check_binding(const std::optional<BoundIdentity>& saved, const Location& item) {
    if (saved && (saved->pending || saved->key != item.binding ||
                  saved->version != static_cast<uint32_t>(item.protocol))) throw IdentityChanged();
}
void remove_local_file(const Path& path) {
    if (!DeleteFileW(path.c_str()) && GetLastError() != ERROR_FILE_NOT_FOUND)
        throw Error("Local history is unavailable.");
}
}
Location remember_location(const Path& root, const Path& resolved, const Report& report) {
    require(report.status == Integrity::valid && report.paired &&
            resolved.native().starts_with(L"\\\\?\\") && resolved.native().size() <= 32767,
            "Invalid local history.");
    const auto lock = lock_store(root);
    const auto id = location_id(resolved);
    Location item{resolved, report.protocol, report.binding, random_array<16>()};
    const auto bound = path_identity(root / (hex(id) + L".identity"), id);
    check_binding(bound, item);
    const auto file = location_file(root, resolved);
    // Read-only first use may have no durable cursor or path binding.
    if (!bound) {
        if (auto previous = decode_location(file); previous && !same_archive(*previous, report))
            throw IdentityChanged();
    }
    write_location(file, item, false);
    return item;
}
LocationList list_locations(const Path& root) {
    LocationList result;
    if (root.empty()) throw Error("Local history is unavailable.");
    std::error_code ec;
    auto files = std::filesystem::directory_iterator(root, ec);
    if (ec == std::errc::no_such_file_or_directory) return result;
    if (ec) throw Error("Local history is unavailable.");
    for (const auto& file : files) {
        if (file.path().extension() != L".location") continue;
        try {
            bool pending = false;
            if (auto item = decode_location(file.path(), &pending)) {
                if (pending) result.retry.push_back(*item);
                result.items.push_back(std::move(*item));
            }
        } catch (const Error&) { ++result.unreadable; }
    }
    std::sort(result.items.begin(), result.items.end(), [](const auto& a, const auto& b) { return a.path < b.path; });
    return result;
}
std::optional<Location> saved_location(const Path& root, const Path& resolved) {
    const auto lock = lock_store(root);
    auto item = decode_location(location_file(root, resolved));
    if (item) {
        const auto id = location_id(resolved);
        check_binding(path_identity(root / (hex(id) + L".identity"), id), *item);
    }
    return item;
}
bool mark_cleanup_pending(const Path& root, const Location& expected) noexcept {
    try {
        const auto lock = lock_store(root);
        const auto file = location_file(root, expected.path);
        if (decode_location(file) != expected || !vacant_location(expected.path)) return false;
        const auto id = location_id(expected.path);
        check_binding(path_identity(root / (hex(id) + L".identity"), id), expected);
        write_location(file, expected, true);
        return true;
    } catch (...) { return false; }
}
void forget_location(const Path& root, const Location& expected, Cleanup why) {
    const auto lock = lock_store(root);
    const auto file = location_file(root, expected.path);
    const auto current = decode_location(file);
    if (!current) return; // Never follow a stale request into a new, binding-only publication.
    if (*current != expected) throw IdentityChanged();
    const auto id = location_id(expected.path);
    const auto path = root / (hex(id) + L".identity");
    const auto binding = path_identity(path, id);
    check_binding(binding, expected);
    if (why == Cleanup::recycled && !vacant_location(expected.path)) throw IdentityChanged();
    // Keep the retry token until the binding is gone. No cursor filename is
    // derived here. Another successful open creates a fresh generation.
    if (binding) remove_local_file(path);
    remove_local_file(file);
}
} // namespace ej
