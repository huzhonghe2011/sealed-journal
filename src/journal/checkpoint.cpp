#include "checkpoint.hpp"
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
std::optional<Bytes> read_protected(const Path& path) {
    Bytes encoded;
    try {
        File file(path, GENERIC_READ, FILE_SHARE_READ, OPEN_EXISTING);
        encoded = read_bounded(file, 16 * 1024);
    } catch (const FileError& e) {
        if (e.code == ERROR_FILE_NOT_FOUND) return std::nullopt;
        throw;
    }
    DATA_BLOB input{static_cast<DWORD>(encoded.size()), encoded.data()};
    ProtectedBlob decrypted;
    if (!CryptUnprotectData(&input, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN,
                            &decrypted.value)) throw Error("Cannot decrypt local history.");
    require(decrypted.value.cbData <= 152, "Invalid local history.");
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
