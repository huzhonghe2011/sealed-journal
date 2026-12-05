#pragma once
#include "block.hpp"
#include "checkpoint.hpp"
#include "../crypto/key_store.hpp"

namespace ej {
static_assert(Cursor{}.offset == header_size);
enum class Integrity { valid, header, malformed, truncated, link, hash, unsupported };
struct Report {
    Cursor prefix{};
    Integrity status = Integrity::valid;
    uint64_t error_offset = 0;
    History history = History::unchecked;
    PublicKey public_key{};
};
struct HistoryBlocked : Error {
    History status;
    explicit HistoryBlocked(History state) : Error("Local history prevents appending."), status(state) {}
};
class Archive;
class Journal {
    friend class Archive;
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
    Bytes next_record(const Cursor&, uint64_t end);
    Report scan(const std::optional<Cursor>& known, bool& found);
    Report evaluate(const PublicKey&, const Checkpoints*, bool update);
    History update_history(const Checkpoints&, const Report&) noexcept;
public:
    explicit Journal(const Path&);
    Journal(const Path&, const Path& checkpoint_directory);
    Journal(const Journal&) = delete;
    Journal& operator=(const Journal&) = delete;
    Journal(Journal&&) = delete; // Archive borrows this instance.
    static void create(const Path& new_directory, View password);
    const Path& directory() const { return directory_; }
    bool writable() const { return writable_; }
    bool uncertain() const { return uncertain_; }
    Report verify();
    Report inspect(bool update = false);
    Report recover();
    Report append(View text, Stamp, Report* checked = nullptr);
    Archive unlock(View password, Report* result = nullptr);
    Report reset_history(const Report& confirmed);
    void backup(const Path& new_directory);
};
class Archive {
    friend class Journal;
    Journal& journal_;
    PublicKey pub_;
    Secret private_;
    uint64_t end_;
    bool memory_locked_;
    Archive(Journal&, PublicKey, Secret, uint64_t end);
public:
    Archive(Archive&&) = default;
    std::optional<Entry> read(Cursor&);
    void change_password(View old_password, View new_password);
    uint64_t end() const { return end_; }
    bool memory_locked() const { return memory_locked_; }
};
} // namespace ej
