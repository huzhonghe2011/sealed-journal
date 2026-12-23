#pragma once
#include "block.hpp"
#include "checkpoint.hpp"
#include "v2.hpp"
#include "../crypto/key_store.hpp"

namespace ej {
static_assert(Cursor{}.offset == header_size);
enum class Integrity { valid, header, malformed, truncated, link, hash, unsupported, signature, incomplete };
struct Report {
    Cursor prefix{};
    Integrity status = Integrity::valid;
    uint64_t error_offset = 0;
    History history = History::unchecked;
    bool paired = false; // A public scan can succeed even if keys.dat does not match.
    PublicKey public_key{};
    Hash binding{};
    Protocol protocol = Protocol::v1;
    bool authenticated_sealing() const { return prefix.writer != PublicKey{}; }
    uint64_t entries() const { return protocol == Protocol::v1 ? prefix.count : prefix.entries; }
};
struct Backup {
    Path path;
    Report source;
};
enum class ReadOnly { copy, probe };
struct WritingAuthentication : Authentication {};
struct HistoryBlocked : Error {
    History status;
    explicit HistoryBlocked(History state) : Error("Local history prevents appending."), status(state) {}
};
class Archive;
class Migration;
class Journal {
    friend class Archive;
    friend class Migration;
    Path directory_;
    Path checkpoints_;
    // Denies other writers and replacements while in use, including in read-only mode.
    bool writable_ = true;
    File file_;
    bool uncertain_ = false;
    File open_data();
    PublicKey identity();
    KeyFile matching_keys();
    KeyFile matching_keys(File&);
    v2::Header v2_header();
    Bytes paired_v2_keys(File&, const v2::Header&);
    Bytes next_record(const Cursor&, uint64_t end, Protocol = Protocol::v1);
    Secret writer_seed(const v2::Header&, const Report&, View password);
    Report append_v2(View text, Stamp, View title, View password, Report* checked);
    Report commit_v2(const v2::Header&, const Checkpoints&, Report, View record, bool policy);
    Journal(const Path&, const Path& checkpoint_directory, bool staging);
    Report scan(const std::optional<Cursor>& known, bool& found);
    Report evaluate(const Hash&, const Checkpoints*, bool update);
    History update_history(const Checkpoints&, const Report&) noexcept;
public:
    explicit Journal(const Path&);
    Journal(const Path&, ReadOnly);
    Journal(const Path&, const Path& checkpoint_directory);
    Journal(const Journal&) = delete;
    Journal& operator=(const Journal&) = delete;
    Journal(Journal&&) = delete; // Archive borrows this instance.
    static void create(const Path& new_directory, View password, View write_password = {});
    static void create(const Path& new_directory, View password, View write_password, const Path& checkpoint_dir);
    static void create_v1(const Path& new_directory, View password);
    static Path checkpoint_directory();
    Protocol protocol();
    Cursor begin();
    void change_password(View old_password, View new_password);
    Report change_policy(v2::PolicyAction, View reading_password, View old_write_password = {},
                         View new_write_password = {});
    const Path& directory() const { return directory_; }
    bool writable() const { return writable_; }
    bool uncertain() const { return uncertain_; }
    Report verify();
    Report inspect(bool update = false);
    Report recover();
    bool resume_policy();
    Report append(View text, Stamp, Report* checked = nullptr);
    Report seal_entry(View text, Stamp, View title, View write_password, Report* checked = nullptr);
    Archive unlock(View password, Report* result = nullptr, bool update = true);
    Report reset_history(const Report& confirmed);
    Backup backup(const Path& new_directory);
};
class Archive {
    friend class Journal;
    Journal& journal_;
    PublicKey pub_;
    std::optional<v2::Header> v2_;
    Secret private_;
    uint64_t end_;
    bool memory_locked_;
    Archive(Journal&, PublicKey, Secret, uint64_t end, std::optional<v2::Header> = {});
public:
    Archive(Archive&&) = default;
    std::optional<Entry> read(Cursor&);
    void change_password(View old_password, View new_password);
    uint64_t end() const { return end_; }
    bool memory_locked() const { return memory_locked_; }
};
} // namespace ej
