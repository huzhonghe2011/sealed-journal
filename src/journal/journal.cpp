#include "journal.hpp"
#include <memory>

namespace ej {
namespace {
Path default_checkpoints() {
    auto local = local_data_directory();
    return local.empty() ? Path{} : local / L"checkpoints";
}
std::unique_ptr<Checkpoints> open_history(const Path& root, const Path& dir, const PublicKey& pub) {
    try { return std::make_unique<Checkpoints>(root, dir, pub); }
    catch (...) { return {}; }
}
void require_valid(const Report& report) {
    if (report.status == Integrity::unsupported) throw Unsupported("Unsupported journal version or algorithm.");
    require(report.status == Integrity::valid, "Journal integrity verification failed.");
}
void require_files(const Path& directory) {
    for (auto name : {L"keys.dat", L"journal.dat"}) {
        const auto attributes = GetFileAttributesW((directory / name).c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES) {
            const DWORD error = GetLastError();
            if (missing(error)) throw FormatError("This folder must contain keys.dat and journal.dat.");
            throw FileError("Cannot access the selected directory.", error);
        }
        require(!(attributes & FILE_ATTRIBUTE_DIRECTORY), "This folder must contain keys.dat and journal.dat.");
    }
}
Path new_directory(const Path& requested) {
    const auto dest = long_path(requested);
    require(dest.has_filename() && !std::filesystem::exists(dest), "Choose a new journal directory name.");
    return dest;
}
void publish_directory(const Path& temp, const Path& dest) {
    if (!MoveFileExW(temp.c_str(), dest.c_str(), MOVEFILE_WRITE_THROUGH))
        throw Error("Cannot publish new directory. Destination must be a new name.");
}
void remove_staging(const Path& temp) noexcept {
    // Only called for a directory just created by this process.
    try {
        DeleteFileW((temp / L"keys.dat").c_str());
        DeleteFileW((temp / L"journal.dat").c_str());
        RemoveDirectoryW(temp.c_str());
    } catch (...) {}
}
}

Journal::Journal(const Path& dir) : Journal(dir, default_checkpoints()) {}
Journal::Journal(const Path& dir, const Path& checkpoint_dir)
    : directory_(resolved_directory(dir)), checkpoints_(checkpoint_dir), file_(open_data()) {}
File Journal::open_data() {
    require_files(directory_);
    const auto data = directory_ / L"journal.dat";
    try { return File(data, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ, OPEN_EXISTING); }
    catch (const FileError& e) {
        if (e.code != ERROR_ACCESS_DENIED && e.code != ERROR_WRITE_PROTECT) throw;
        writable_ = false;
        return File(data, GENERIC_READ, FILE_SHARE_READ, OPEN_EXISTING);
    }
}

void Journal::create(const Path& requested, View password) {
    const auto dest = new_directory(requested);
    auto keys = generate_keys(password);
    auto temp = temporary_name(dest.parent_path(), L".journal-new-");
    if (!CreateDirectoryW(temp.c_str(), nullptr)) throw Error("Cannot create staging directory.");
    try {
        write_new_file(temp / L"keys.dat", encode_keys(keys));
        auto readback = load_keys(temp / L"keys.dat");
        unlock_private(readback, password);
        write_new_file(temp / L"journal.dat", file_header(keys.pub));
        auto pub = parse_header(read_fixed_file(temp / L"journal.dat", header_size));
        require(equal(pub, readback.pub), "Journal and keys do not match.");
        publish_directory(temp, dest);
    } catch (...) { remove_staging(temp); throw; }
}
PublicKey Journal::identity() {
    file_.seek(0);
    Fixed<header_size> header{};
    file_.read(header);
    return parse_header(header);
}
KeyFile Journal::matching_keys(File& file) {
    auto k = decode_keys(read_bounded(file, key_file_size));
    require(equal(identity(), k.pub), "Journal and keys do not match.");
    return k;
}
KeyFile Journal::matching_keys() {
    File keys(directory_ / L"keys.dat", GENERIC_READ, FILE_SHARE_READ, OPEN_EXISTING);
    return matching_keys(keys);
}
Bytes Journal::next_record(const Cursor& at, uint64_t end) {
    require(at.offset <= end, "Cursor outside journal.");
    if (end - at.offset < 12) throw Truncated("Truncated record header.");
    file_.seek(at.offset);
    Fixed<12> first{};
    file_.read(first);
    auto length = record_size(first);
    if (length > end - at.offset) throw Truncated("Truncated final record.");
    Bytes record(length);
    std::copy(first.begin(), first.end(), record.begin());
    file_.read(Out(record).subspan(first.size()));
    return record;
}
Report Journal::scan(const std::optional<Cursor>& known, bool& found) {
    Report report;
    if (known && *known == Cursor{}) found = true;
    try { report.public_key = identity(); }
    catch (const Truncated&) { report.prefix.offset = 0; report.status = Integrity::truncated; return report; }
    catch (const Unsupported&) { report.prefix.offset = 0; report.status = Integrity::unsupported; return report; }
    catch (const FormatError&) { report.prefix.offset = 0; report.status = Integrity::header; return report; }
    const auto end = file_.size();
    while (report.prefix.offset < end) {
        auto& at = report.prefix;
        try {
            auto record = next_record(at, end);
            auto block = parse_block(record, at.head);
            at.offset = checked_add(at.offset, record.size()); at.head = block.hash; ++at.count;
            if (known && at == *known) found = true;
        }
        catch (const Truncated&) { report.status = Integrity::truncated; break; }
        catch (const LinkError&) { report.status = Integrity::link; break; }
        catch (const HashError&) { report.status = Integrity::hash; break; }
        catch (const Unsupported&) { report.status = Integrity::unsupported; break; }
        catch (const FormatError&) { report.status = Integrity::malformed; break; }
    }
    if (report.status != Integrity::valid) report.error_offset = report.prefix.offset;
    return report;
}
History Journal::update_history(const Checkpoints& store, const Report& report) noexcept {
    try {
        const bool changed = report.history != History::matched;
        if (changed) {
            if (!writable_) return report.history; // Read-only source cannot establish a durable baseline.
            file_.flush();
        }
        store.store(report.prefix, changed);
        return report.history;
    } catch (...) { return History::unavailable; }
}
Report Journal::evaluate(const PublicKey& pub, const Checkpoints* store, bool update) {
    std::optional<Cursor> known;
    History status = store ? History::no_baseline : History::unavailable;
    if (store) {
        try { known = store->known(); }
        catch (const IdentityChanged&) { status = History::identity; }
        catch (...) { status = History::unavailable; }
    }
    bool found = false;
    auto report = scan(known, found);
    if (report.status == Integrity::valid) require(report.public_key == pub, "Journal and keys do not match.");
    report.history = known ? compare_history(report.prefix, *known, found) : status;
    if (store && update && !uncertain_ && report.status == Integrity::valid && trusted_for_write(report.history))
        report.history = update_history(*store, report);
    return report;
}
Report Journal::verify() {
    // Keep public verification available even when the key envelope cannot be parsed.
    try { return inspect(true); }
    catch (const Error&) {
        bool found = false;
        auto report = scan(std::nullopt, found);
        report.history = History::unavailable;
        return report;
    }
}
Report Journal::inspect(bool update) {
    const auto keys = matching_keys();
    auto store = open_history(checkpoints_, directory_, keys.pub);
    return evaluate(keys.pub, store.get(), update);
}
Report Journal::recover() {
    // Keep the exclusive file handle throughout. A re-scan and successful flush re-arm the writer.
    auto report = inspect();
    require_valid(report);
    if (writable_) file_.flush();
    uncertain_ = false;
    return report;
}
Report Journal::append(View text, Stamp stamp, Report* checked) {
    if (uncertain_) throw Error("Previous write outcome uncertain. Reopen and inspect the archive before retrying.");
    if (!writable_) throw Error("This archive is open read-only.");
    File key_file(directory_ / L"keys.dat", GENERIC_READ, FILE_SHARE_READ, OPEN_EXISTING);
    const auto keys = matching_keys(key_file);
    auto store = open_history(checkpoints_, directory_, keys.pub);
    auto report = evaluate(keys.pub, store.get(), false);
    if (checked) *checked = report;
    require_valid(report);
    if (!trusted_for_write(report.history)) throw HistoryBlocked(report.history);
    // Anchor the already durable prefix before a new commit, including on first use.
    if (update_history(*store, report) == History::unavailable) throw HistoryBlocked(History::unavailable);

    auto record = make_block(keys.pub, report.prefix.head, stamp, text);
    Hash head{};
    std::copy_n(record.end() - head.size(), head.size(), head.begin());
    const Cursor committed{checked_add(report.prefix.offset, record.size()), report.prefix.count + 1, head};
    file_.seek(report.prefix.offset);
    try {
        file_.write(record);
        file_.flush();
    } catch (...) {
        uncertain_ = true;
        throw Error("Commit uncertain. Keep the draft, reopen and inspect the last entry before retrying.");
    }
    report.prefix = committed;
    // Following the commit, every checkpoint failure is advisory. Never throw back to the editor.
    try {
        store->store(committed, true);
        report.history = History::matched;
    } catch (...) { report.history = History::unavailable; }
    return report;
}
Archive Journal::unlock(View password, Report* result) {
    const auto keys = matching_keys();
    auto store = open_history(checkpoints_, directory_, keys.pub);
    const auto report = evaluate(keys.pub, store.get(), true);
    if (result) *result = report;
    require_valid(report);
    return Archive(*this, keys.pub, unlock_private(keys, password), report.prefix.offset);
}
Report Journal::reset_history(const Report& confirmed) {
    if (!writable_ || uncertain_) throw Error("Reopen this archive before resetting local history.");
    const auto keys = matching_keys();
    const Checkpoints store(checkpoints_, directory_, keys.pub);
    auto report = evaluate(keys.pub, &store, false);
    require_valid(report);
    require(report.public_key == confirmed.public_key && report.prefix == confirmed.prefix &&
            report.history == confirmed.history, "Archive or local history changed. Review it again.");
    file_.flush();
    store.store(report.prefix, true, true);
    report.history = History::matched;
    return report;
}
void Journal::backup(const Path& requested) {
    if (uncertain_) throw Error("Previous write outcome uncertain. Reopen and inspect the archive before retrying.");
    File source_keys(directory_ / L"keys.dat", GENERIC_READ, FILE_SHARE_READ, OPEN_EXISTING);
    matching_keys(source_keys);
    bool found = false;
    const auto report = scan(std::nullopt, found);
    require_valid(report);
    if (writable_) file_.flush();
    auto dest = new_directory(requested);
    auto temp = temporary_name(dest.parent_path(), L".journal-backup-");
    if (!CreateDirectoryW(temp.c_str(), nullptr)) throw Error("Cannot create staging directory.");
    try {
        source_keys.seek(0);
        write_new_file(temp / L"keys.dat", read_bounded(source_keys, key_file_size));
        {
            File copy(temp / L"journal.dat", GENERIC_WRITE, 0, CREATE_NEW);
            Bytes chunk(64 * 1024);
            file_.seek(0);
            for (auto left = report.prefix.offset; left;) {
                auto data = Out(chunk).first(static_cast<size_t>(std::min<uint64_t>(left, chunk.size())));
                file_.read(data);
                copy.write(data);
                left -= data.size();
            }
            copy.flush();
        }
        publish_directory(temp, dest);
    } catch (...) { remove_staging(temp); throw; }
}

namespace {
class PrivateRead {
    Secret& key_;
public:
    explicit PrivateRead(Secret& key) : key_(key) {
        if (!key_.size() || sodium_mprotect_readonly(key_.data()) != 0) {
            key_.clear();
            throw Error("Cannot protect the reading session key.");
        }
    }
    ~PrivateRead() {
        if (sodium_mprotect_noaccess(key_.data()) != 0) key_.clear();
    }
};
}
Archive::Archive(Journal& j, PublicKey pub, Secret key, uint64_t end)
    : journal_(j), pub_(pub), private_(std::move(key)), end_(end), memory_locked_(private_.lock_memory()) {
    if (sodium_mprotect_noaccess(private_.data()) != 0) throw Error("Cannot protect the reading session key.");
}
std::optional<Entry> Archive::read(Cursor& cursor) {
    if (cursor.offset == end_) return std::nullopt;
    auto record = journal_.next_record(cursor, end_);
    auto block = parse_block(record, cursor.head);
    try {
        auto entry = [&] {
            PrivateRead access(private_);
            return open_entry(pub_, private_.view(), block);
        }();
        if (!private_.size()) throw Error("Cannot protect the reading session key.");
        cursor = {checked_add(cursor.offset, record.size()), cursor.count + 1, block.hash};
        return entry;
    } catch (const Authentication&) {
        throw EntryAuthentication("Journal integrity verification failed. Entry authentication failed.");
    }
}
void Archive::change_password(View old_password, View new_password) {
    if (!journal_.writable()) throw Error("This archive is open read-only.");
    const auto report = journal_.inspect();
    require_valid(report);
    if (journal_.uncertain()) throw Error("Previous write outcome uncertain. Reopen and inspect the archive before retrying.");
    if (!trusted_for_write(report.history)) throw HistoryBlocked(report.history);
    change_keys(journal_.directory_ / L"keys.dat", pub_, old_password, new_password);
    private_.clear();
}
} // namespace ej
