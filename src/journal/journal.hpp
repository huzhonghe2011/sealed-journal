#pragma once
#include "block.hpp"
#include "../crypto/key_store.hpp"
#include <optional>

namespace ej {
// A checkpoint for a record boundary, also sufficient for a future external witness.
struct Cursor { uint64_t offset = header_size, count = 0; Hash head{}; };
enum class Integrity { valid, header, malformed, truncated, link, hash };
struct Report {
    Cursor prefix{};
    Integrity status = Integrity::valid;
    uint64_t error_offset = 0;
};
class Archive;
class Journal {
    friend class Archive;
    Path directory_;
    File file_; // Lifetime prevents concurrent writers, replaces and deletes of journal.dat.
    bool uncertain_ = false;
    PublicKey identity();
    KeyFile matching_keys();
    Bytes next_record(const Cursor&, uint64_t end);
public:
    explicit Journal(const Path&);
    Journal(const Journal&) = delete;
    Journal& operator=(const Journal&) = delete;
    Journal(Journal&&) = delete; // Archive borrows this instance.
    static void create(const Path& new_directory, View password);
    Report verify();
    void append(View text, Stamp);
    Archive unlock(View password);
};
class Archive {
    friend class Journal;
    Journal& journal_;
    PublicKey pub_;
    Secret private_;
    uint64_t end_;
    Archive(Journal& j, PublicKey pub, Secret key, uint64_t end)
        : journal_(j), pub_(pub), private_(std::move(key)), end_(end) {}
public:
    Archive(Archive&&) = default;
    std::optional<Entry> read(Cursor&);
    void change_password(View old_password, View new_password);
    uint64_t end() const { return end_; }
};
} // namespace ej
