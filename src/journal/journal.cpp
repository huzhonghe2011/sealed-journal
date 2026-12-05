#include "journal.hpp"
namespace ej {
Journal::Journal(const Path& dir)
    : directory_(std::filesystem::absolute(dir)), file_(directory_ / L"journal.dat",
      GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ, OPEN_EXISTING) {}

void Journal::create(const Path& requested, View password) {
    const auto dest = std::filesystem::absolute(requested);
    require(dest.has_filename() && !std::filesystem::exists(dest), "Choose a new journal directory name.");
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
        // Same parent and no REPLACE_EXISTING: never merge or overwrite an archive.
        if (!MoveFileExW(temp.c_str(), dest.c_str(), MOVEFILE_WRITE_THROUGH))
            throw Error("Cannot publish new directory. Destination must be a new name.");
    } catch (...) {
        DeleteFileW((temp / L"keys.dat").c_str());
        DeleteFileW((temp / L"journal.dat").c_str());
        RemoveDirectoryW(temp.c_str());
        throw;
    }
}
PublicKey Journal::identity() {
    file_.seek(0);
    Fixed<header_size> header{};
    file_.read(header);
    return parse_header(header);
}
KeyFile Journal::matching_keys() {
    auto k = load_keys(directory_ / L"keys.dat");
    require(equal(identity(), k.pub), "Journal and keys do not match.");
    return k;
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
Report Journal::verify() {
    Report report;
    try { identity(); }
    catch (const Truncated&) { report.prefix.offset = 0; report.status = Integrity::truncated; return report; }
    catch (const FormatError&) { report.prefix.offset = 0; report.status = Integrity::header; return report; }
    const auto end = file_.size();
    while (report.prefix.offset < end) {
        auto& at = report.prefix;
        try {
            auto record = next_record(at, end);
            auto block = parse_block(record, at.head);
            at.offset = checked_add(at.offset, record.size()); at.head = block.hash; ++at.count;
        }
        catch (const Truncated&) { report.status = Integrity::truncated; break; }
        catch (const LinkError&) { report.status = Integrity::link; break; }
        catch (const HashError&) { report.status = Integrity::hash; break; }
        catch (const FormatError&) { report.status = Integrity::malformed; break; }
    }
    if (report.status != Integrity::valid) report.error_offset = report.prefix.offset;
    return report;
}
void Journal::append(View text, Stamp stamp) {
    if (uncertain_) throw Error("Previous write outcome uncertain. Reopen and inspect the archive before retrying.");
    auto keys = matching_keys();
    auto report = verify();
    require(report.status == Integrity::valid, "Journal integrity verification failed.");
    auto record = make_block(keys.pub, report.prefix.head, stamp, text);
    file_.seek(report.prefix.offset);
    try {
        file_.write(record);
        file_.flush();
    } catch (...) {
        uncertain_ = true;
        throw Error("Commit uncertain. Keep the draft, reopen and inspect the last entry before retrying.");
    }
}
Archive Journal::unlock(View password) {
    auto k = matching_keys();
    auto key = unlock_private(k, password);
    auto report = verify();
    require(report.status == Integrity::valid, "Journal integrity verification failed.");
    return Archive(*this, k.pub, std::move(key), report.prefix.offset);
}
std::optional<Entry> Archive::read(Cursor& cursor) {
    if (cursor.offset == end_) return std::nullopt;
    auto record = journal_.next_record(cursor, end_);
    auto block = parse_block(record, cursor.head);
    try {
        auto entry = open_entry(pub_, private_.view(), block);
        cursor = {checked_add(cursor.offset, record.size()), cursor.count + 1, block.hash};
        return entry;
    } catch (const Authentication&) {
        throw FormatError("Journal integrity verification failed. Entry authentication failed.");
    }
}
void Archive::change_password(View old_password, View new_password) {
    change_keys(journal_.directory_ / L"keys.dat", pub_, old_password, new_password);
}
} // namespace ej
