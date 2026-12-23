#include "journal.hpp"
#include "commit.hpp"
#include "staging.hpp"
#include <memory>

namespace ej {
namespace {
std::unique_ptr<Checkpoints> open_history(const Path& root, const Path& dir, const PublicKey& pub, Protocol version = Protocol::v1) {
    if (root.empty()) return {};
    try { return std::make_unique<Checkpoints>(root, dir, pub, static_cast<uint32_t>(version)); }
    catch (...) { return {}; }
}
Protocol file_protocol(File& file, FileKind kind) {
    Fixed<8> first{};
    file.seek(0);
    file.read(first);
    file.seek(0);
    return detect_protocol(first, kind);
}
void require_valid(const Report& report) {
    if (report.status == Integrity::unsupported) throw Unsupported("Unsupported journal version or algorithm.");
    if (report.status == Integrity::signature) throw v2::SignatureError("Invalid record signature.");
    if (report.status == Integrity::incomplete) throw FormatError("This journal is incomplete.");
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

Path Journal::checkpoint_directory() {
    auto local = local_data_directory();
    return local.empty() ? Path{} : local / L"checkpoints";
}
Journal::Journal(const Path& dir) : Journal(dir, checkpoint_directory()) {}
Journal::Journal(const Path& dir, const Path& checkpoint_dir)
    : Journal(dir, checkpoint_dir, false) {}
Journal::Journal(const Path& dir, const Path& checkpoint_dir, bool staging)
    : directory_(resolved_directory(dir)), checkpoints_(checkpoint_dir), file_([&] {
        require(staging || (!staged_directory_name(dir) && !staged_directory_name(directory_)),
                "This journal is an unfinished staging directory.");
        return open_data();
    }()) {}
Journal::Journal(const Path& dir, ReadOnly mode)
    : directory_(resolved_directory(dir)), writable_(false), file_([&] {
        require(!staged_directory_name(dir) && !staged_directory_name(directory_),
                "This journal is an unfinished staging directory.");
        require_files(directory_);
        // A probe may coexist with the application's open writer. A backup check
        // excludes writers for its entire lifetime. Neither has a history root.
        return File(directory_ / L"journal.dat", GENERIC_READ,
                    mode == ReadOnly::probe ? FILE_SHARE_READ | FILE_SHARE_WRITE : FILE_SHARE_READ,
                    OPEN_EXISTING);
    }()) {}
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

void Journal::create_v1(const Path& requested, View password) {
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
void Journal::create(const Path& requested, View password, View write_password) {
    static_assert(latest_protocol == Protocol::v2);
    create(requested, password, write_password, checkpoint_directory());
}
void Journal::create(const Path& requested, View password, View write_password, const Path& checkpoint_dir) {
    v2::distinct_passwords(password, write_password);
    Staging stage(requested);
    auto fresh = v2::generate();
    const auto& h = fresh.header;
    auto first = v2::genesis(h, fresh.owner.signing_seed(), write_password);
    auto state = v2::parse(h, v2::begin(), first).next;
    write_new_file(stage.temp() / L"keys.dat", v2::encode_keys(h, fresh.owner, password));
    fresh.owner.secrets.clear();
    {
        File file(stage.temp() / L"journal.dat", GENERIC_WRITE, 0, CREATE_NEW);
        file.write(v2::encode_header(h, FileKind::data));
        file.write(first);
        file.flush();
    }
    {
        Journal check(stage.temp(), {}, true);
        auto report = check.inspect();
        require_valid(report);
        require(report.prefix == state, "Journal integrity verification failed.");
        check.unlock(password);
        if (!write_password.empty()) check.writer_seed(h, report, write_password);
    }
    Checkpoints::publish_new(checkpoint_dir, stage, v2::identity(h), state);
}
Protocol Journal::protocol() { return file_protocol(file_, FileKind::data); }
Cursor Journal::begin() { return protocol() == Protocol::v1 ? Cursor{} : v2::begin(); }
v2::Header Journal::v2_header() {
    Fixed<v2::header_size> bytes{};
    file_.seek(0);
    file_.read(bytes);
    return v2::decode_header(bytes, FileKind::data);
}
Bytes Journal::paired_v2_keys(File& file, const v2::Header& header) {
    require(file_protocol(file, FileKind::keys) == Protocol::v2, "Journal and keys do not match.");
    auto keys = read_bounded(file, v2::key_file_size);
    v2::match_keys(keys, header);
    return keys;
}
PublicKey Journal::identity() {
    file_.seek(0);
    Fixed<header_size> header{};
    file_.read(header);
    return parse_header(header);
}
KeyFile Journal::matching_keys(File& file) {
    require(file_protocol(file, FileKind::keys) == Protocol::v1, "Journal and keys do not match.");
    auto k = decode_keys(read_bounded(file, key_file_size));
    require(equal(identity(), k.pub), "Journal and keys do not match.");
    return k;
}
KeyFile Journal::matching_keys() {
    File keys(directory_ / L"keys.dat", GENERIC_READ, FILE_SHARE_READ, OPEN_EXISTING);
    return matching_keys(keys);
}
Bytes Journal::next_record(const Cursor& at, uint64_t end, Protocol protocol) {
    require(at.offset <= end, "Cursor outside journal.");
    if (end - at.offset < 12) throw Truncated("Truncated record header.");
    file_.seek(at.offset);
    Fixed<12> first{};
    file_.read(first);
    auto length = protocol == Protocol::v1 ? record_size(first) : v2::record_size(first);
    if (length > end - at.offset) throw Truncated("Truncated final record.");
    Bytes record(length);
    std::copy(first.begin(), first.end(), record.begin());
    file_.read(Out(record).subspan(first.size()));
    return record;
}
Report Journal::scan(const std::optional<Cursor>& known, bool& found) {
    Report report;
    std::optional<v2::Header> header;
    try {
        report.protocol = protocol();
        if (report.protocol == Protocol::v1) {
            report.public_key = identity();
            report.binding = report.public_key;
        } else {
            header = v2_header();
            report.public_key = header->reader;
            report.binding = v2::identity(*header);
            report.prefix = v2::begin();
        }
    }
    catch (const Truncated&) { report.prefix.offset = 0; report.status = Integrity::truncated; return report; }
    catch (const Unsupported&) { report.prefix.offset = 0; report.status = Integrity::unsupported; return report; }
    catch (const FormatError&) {
        report.prefix.offset = 0;
        report.status = file_.size() < header_size ? Integrity::truncated : Integrity::header;
        return report;
    }
    if (known && *known == report.prefix) found = true;
    const auto end = file_.size();
    while (report.prefix.offset < end) {
        auto& at = report.prefix;
        try {
            auto record = next_record(at, end, report.protocol);
            if (header) at = v2::parse(*header, at, record).next;
            else {
                auto block = parse_block(record, at.head);
                at.offset = checked_add(at.offset, record.size()); at.head = block.hash; ++at.count;
            }
            if (known && at == *known) found = true;
        }
        catch (const Truncated&) { report.status = Integrity::truncated; break; }
        catch (const LinkError&) { report.status = Integrity::link; break; }
        catch (const v2::SignatureError&) { report.status = Integrity::signature; break; }
        catch (const HashError&) { report.status = Integrity::hash; break; }
        catch (const Unsupported&) { report.status = Integrity::unsupported; break; }
        catch (const FormatError&) { report.status = Integrity::malformed; break; }
    }
    if (header && report.status == Integrity::valid && (!report.prefix.count || report.prefix.imports_remaining))
        report.status = Integrity::incomplete;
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
    if (report.status == Integrity::valid) require(report.binding == pub, "Journal and keys do not match.");
    report.paired = true;
    report.history = report.status == Integrity::valid ?
        (known ? compare_history(report.prefix, *known, found) : status) : History::unchecked;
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
        report.history = History::unchecked;
        if (report.protocol == Protocol::v2 && report.status == Integrity::valid) {
            try { inspect(false); }
            catch (const Unsupported&) { report.status = Integrity::unsupported; }
            catch (const Error&) { report.status = Integrity::header; }
        }
        return report;
    }
}
Report Journal::inspect(bool update) {
    if (protocol() == Protocol::v2) {
        const auto header = v2_header();
        File keys(directory_ / L"keys.dat", GENERIC_READ, FILE_SHARE_READ, OPEN_EXISTING);
        paired_v2_keys(keys, header);
        const auto id = v2::identity(header);
        auto store = open_history(checkpoints_, directory_, id, Protocol::v2);
        return evaluate(id, store.get(), update);
    }
    const auto keys = matching_keys();
    auto store = open_history(checkpoints_, directory_, keys.pub);
    return evaluate(keys.pub, store.get(), update);
}
Report Journal::recover() {
    // Keep the exclusive file handle throughout. A re-scan and successful flush re-arm the writer.
    resume_policy();
    auto report = inspect();
    require_valid(report);
    if (writable_) file_.flush();
    uncertain_ = false;
    return report;
}
Report Journal::append(View text, Stamp stamp, Report* checked) {
    return seal_entry(text, stamp, {}, {}, checked);
}
Report Journal::seal_entry(View text, Stamp stamp, View title, View write_password, Report* checked) {
    WipeOnExit wipe(stamp);
    if (protocol() == Protocol::v2) return append_v2(text, stamp, title, write_password, checked);
    require(title.empty() && write_password.empty(), "This operation requires a v2 journal.");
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
    durable_append(file_, report.prefix.offset, record, uncertain_);
    report.prefix = committed;
    // Following the commit, every checkpoint failure is advisory. Never throw back to the editor.
    try {
        store->store(committed, true);
        report.history = History::matched;
    } catch (...) { report.history = History::unavailable; }
    return report;
}
Secret Journal::writer_seed(const v2::Header& header, const Report& report, View password) {
    const auto record = next_record(Cursor{report.prefix.policy_offset}, report.prefix.offset, Protocol::v2);
    try { return v2::unlock_writer(header, report.prefix, record, password); }
    catch (const Authentication&) { throw WritingAuthentication(); }
}
Report Journal::commit_v2(const v2::Header& header, const Checkpoints& store, Report report, View record,
                          bool policy) {
    const auto next = v2::parse(header, report.prefix, record).next;
    if (update_history(store, report) == History::unavailable) throw HistoryBlocked(History::unavailable);
    const auto pending = directory_ / L"policy.pending";
    // Persist the complete signed frame before pinning its expected boundary.
    if (policy) {
        write_atomic(pending, record);
        store.store(next, true);
    }
    durable_append(file_, report.prefix.offset, record, uncertain_, policy);
    report.prefix = next;
    report.history = History::matched;
    if (policy) DeleteFileW(pending.c_str());
    else {
        try { store.store(next, true); }
        catch (...) { report.history = History::unavailable; }
    }
    return report;
}
bool Journal::resume_policy() {
    if (!writable_ || protocol() != Protocol::v2) return false;
    const auto header = v2_header();
    const auto pending = directory_ / L"policy.pending";
    File keys(directory_ / L"keys.dat", GENERIC_READ, FILE_SHARE_READ, OPEN_EXISTING);
    paired_v2_keys(keys, header);
    auto store = open_history(checkpoints_, directory_, v2::identity(header), Protocol::v2);
    if (!store) return false;
    std::optional<Cursor> known;
    try { known = store->known(); }
    catch (const Error&) { return false; }
    if (!known) return false;
    // Fast path for the overwhelmingly common case and for a stale completed candidate.
    const auto end = file_.size();
    if (end >= known->offset) return false;

    Bytes candidate;
    try {
        File saved(pending, GENERIC_READ, FILE_SHARE_READ, OPEN_EXISTING);
        candidate = read_bounded(saved, v2::policy_record_size);
    } catch (const FileError& error) {
        if (missing(error.code)) return false;
        throw;
    }
    if (candidate.size() != v2::policy_record_size) return false;
    bool found = false;
    const auto report = scan(known, found);
    if (found || (report.status != Integrity::valid && report.status != Integrity::truncated) ||
        report.prefix.count + 1 != known->count || report.prefix.offset > end) return false;
    try {
        const auto frame = v2::parse(header, report.prefix, candidate);
        if (frame.kind != v2::Kind::policy || frame.next != *known) return false;
    } catch (const FormatError&) { return false; }

    const auto partial_size = static_cast<size_t>(end - report.prefix.offset);
    if (partial_size >= candidate.size()) return false;
    Bytes partial(partial_size);
    file_.seek(report.prefix.offset);
    file_.read(partial);
    if (!equal(partial, View(candidate).first(partial_size))) return false;
    try {
        file_.write(View(candidate).subspan(partial_size));
        file_.flush();
    } catch (...) {
        uncertain_ = true;
        throw Error("Policy commit uncertain. Preserve the files and restore only a trusted complete archive.");
    }
    uncertain_ = false;
    DeleteFileW(pending.c_str());
    return true;
}
Report Journal::append_v2(View text, Stamp stamp, View title, View password, Report* checked) {
    WipeOnExit wipe(stamp);
    if (uncertain_) throw Error("Previous write outcome uncertain. Reopen and inspect the archive before retrying.");
    if (!writable_) throw Error("This archive is open read-only.");
    const auto header = v2_header();
    File keys(directory_ / L"keys.dat", GENERIC_READ, FILE_SHARE_READ, OPEN_EXISTING);
    paired_v2_keys(keys, header);
    auto store = open_history(checkpoints_, directory_, v2::identity(header), Protocol::v2);
    auto report = evaluate(v2::identity(header), store.get(), false);
    if (checked) *checked = report;
    require_valid(report);
    if (!trusted_for_write(report.history)) throw HistoryBlocked(report.history);
    Secret seed;
    if (report.authenticated_sealing()) seed = writer_seed(header, report, password);
    auto record = v2::make_entry(header, report.prefix, stamp, text, title, seed.view());
    seed.clear();
    return commit_v2(header, *store, report, record, false);
}
Report Journal::change_policy(v2::PolicyAction action, View reading, View old_write, View new_write) {
    require(protocol() == Protocol::v2, "This operation requires a v2 journal.");
    if (!writable_) throw Error("This archive is open read-only.");
    if (uncertain_) throw Error("Previous write outcome uncertain. Reopen and inspect the archive before retrying.");
    const auto header = v2_header();
    File keys(directory_ / L"keys.dat", GENERIC_READ, FILE_SHARE_READ, OPEN_EXISTING);
    auto pair = paired_v2_keys(keys, header);
    auto store = open_history(checkpoints_, directory_, v2::identity(header), Protocol::v2);
    auto report = evaluate(v2::identity(header), store.get(), false);
    require_valid(report);
    if (!trusted_for_write(report.history)) throw HistoryBlocked(report.history);
    require(report.authenticated_sealing() == (action != v2::PolicyAction::enable) &&
            new_write.empty() == (action == v2::PolicyAction::disable), "Invalid security policy.");
    auto owner = v2::unlock(pair, header, reading);
    if (action == v2::PolicyAction::change) writer_seed(header, report, old_write);
    v2::distinct_passwords(reading, new_write);
    auto record = v2::change_policy(header, report.prefix, owner.signing_seed(), new_write);
    owner.secrets.clear();
    return commit_v2(header, *store, report, record, true);
}
void Journal::change_password(View old_password, View new_password) {
    if (!writable_) throw Error("This archive is open read-only.");
    if (uncertain_) throw Error("Previous write outcome uncertain. Reopen and inspect the archive before retrying.");
    const auto path = directory_ / L"keys.dat";
    if (protocol() == Protocol::v1) {
        const auto keys = matching_keys();
        auto store = open_history(checkpoints_, directory_, keys.pub);
        const auto report = evaluate(keys.pub, store.get(), false);
        require_valid(report);
        if (!trusted_for_write(report.history)) throw HistoryBlocked(report.history);
        change_keys(path, keys.pub, old_password, new_password);
        return;
    }

    const auto header = v2_header();
    auto store = open_history(checkpoints_, directory_, v2::identity(header), Protocol::v2);
    const auto report = evaluate(v2::identity(header), store.get(), false);
    require_valid(report);
    if (!trusted_for_write(report.history)) throw HistoryBlocked(report.history);
    const auto temp = temporary_name(directory_, L"keys.pending-");
    bool created = false;
    try {
        File keys(path, GENERIC_READ, FILE_SHARE_READ, OPEN_EXISTING);
        auto owner = v2::unlock(paired_v2_keys(keys, header), header, old_password);
        if (report.authenticated_sealing()) {
            bool same = false;
            try { writer_seed(header, report, new_password); same = true; }
            catch (const WritingAuthentication&) {}
            require(!same, "Reading and writing passwords must differ.");
        }
        const auto replacement = v2::encode_keys(header, owner, new_password);
        {
            File pending(temp, GENERIC_WRITE, 0, CREATE_NEW);
            created = true;
            pending.write(replacement);
            pending.flush();
        }
        const auto actual = read_fixed_file(temp, v2::key_file_size);
        auto verified = v2::unlock(actual, header, new_password);
        require(equal(replacement, actual) &&
                sodium_memcmp(verified.secrets.data(), owner.secrets.data(), owner.secrets.size()) == 0,
                "Journal and keys do not match.");
        if (update_history(*store, report) == History::unavailable) throw HistoryBlocked(History::unavailable);
    } catch (...) {
        if (created) DeleteFileW(temp.c_str());
        throw;
    }
    if (!ReplaceFileW(path.c_str(), temp.c_str(), nullptr, 0, nullptr, nullptr))
        throw Error("Key replacement failed. Preserve keys.dat and keys.pending-* for recovery.");
}
Archive Journal::unlock(View password, Report* result, bool update) {
    if (protocol() == Protocol::v2) {
        const auto header = v2_header();
        File key_file(directory_ / L"keys.dat", GENERIC_READ, FILE_SHARE_READ, OPEN_EXISTING);
        auto keys = paired_v2_keys(key_file, header);
        const auto id = v2::identity(header);
        auto store = open_history(checkpoints_, directory_, id, Protocol::v2);
        auto report = evaluate(id, store.get(), false);
        if (result) *result = report;
        require_valid(report);
        auto owner = v2::unlock(keys, header, password);
        Secret reader(32);
        std::copy(owner.reader().begin(), owner.reader().end(), reader.data());
        owner.secrets.clear();
        if (update && store && !uncertain_ && trusted_for_write(report.history))
            report.history = update_history(*store, report);
        if (result) *result = report;
        return Archive(*this, header.reader, std::move(reader), report.prefix.offset, header);
    }
    const auto keys = matching_keys();
    auto store = open_history(checkpoints_, directory_, keys.pub);
    const auto report = evaluate(keys.pub, store.get(), update);
    if (result) *result = report;
    require_valid(report);
    return Archive(*this, keys.pub, unlock_private(keys, password), report.prefix.offset);
}
Report Journal::reset_history(const Report& confirmed) {
    require(protocol() == Protocol::v1, "A v2 trust baseline cannot be reset in the application.");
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
Backup Journal::backup(const Path& requested) {
    if (uncertain_) throw Error("Previous write outcome uncertain. Reopen and inspect the archive before retrying.");
    const auto target = long_path(requested);
    require(!staged_directory_name(target), "Backup folder names cannot begin with .journal-stage-.");
    File source_keys(directory_ / L"keys.dat", GENERIC_READ, FILE_SHARE_READ, OPEN_EXISTING);
    const bool modern = protocol() == Protocol::v2;
    if (modern) paired_v2_keys(source_keys, v2_header());
    else matching_keys(source_keys);
    bool found = false;
    auto report = scan(std::nullopt, found);
    require_valid(report);
    report.paired = true;
    if (modern) {
        auto store = open_history(checkpoints_, directory_, report.binding, Protocol::v2);
        report = evaluate(report.binding, store.get(), false);
        require_valid(report);
        if (!trusted_for_write(report.history)) throw HistoryBlocked(report.history);
    }
    if (writable_) file_.flush();
    const auto dest = new_directory(resolved_directory(target.parent_path()) / target.filename());
    Backup result{dest, report};
    auto temp = temporary_name(dest.parent_path(), L".journal-backup-");
    if (!CreateDirectoryW(temp.c_str(), nullptr)) throw Error("Cannot create staging directory.");
    try {
        source_keys.seek(0);
        write_new_file(temp / L"keys.dat", read_bounded(source_keys, modern ? v2::key_file_size : key_file_size));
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
    return result;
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
Archive::Archive(Journal& j, PublicKey pub, Secret key, uint64_t end, std::optional<v2::Header> header)
    : journal_(j), pub_(pub), v2_(header), private_(std::move(key)), end_(end), memory_locked_(private_.lock_memory()) {
    if (sodium_mprotect_noaccess(private_.data()) != 0) throw Error("Cannot protect the reading session key.");
}
std::optional<Entry> Archive::read(Cursor& cursor) {
    if (v2_) {
        while (cursor.offset < end_) {
            auto record = journal_.next_record(cursor, end_, Protocol::v2);
            const auto frame = v2::parse(*v2_, cursor, record);
            if (frame.kind == v2::Kind::policy || frame.kind == v2::Kind::genesis) {
                cursor = frame.next;
                continue;
            }
            try {
                auto entry = [&] {
                    PrivateRead access(private_);
                    return v2::open_entry(*v2_, private_.view(), frame);
                }();
                if (!private_.size()) throw Error("Cannot protect the reading session key.");
                cursor = frame.next;
                return entry;
            } catch (const Authentication&) {
                throw EntryAuthentication("Journal integrity verification failed. Entry authentication failed.");
            }
        }
        require(cursor.offset == end_, "Cursor outside journal.");
        return std::nullopt;
    }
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
    journal_.change_password(old_password, new_password);
    private_.clear();
}
} // namespace ej
