#include "test.hpp"
#include "../src/journal/migration.hpp"
#include "../src/journal/staging.hpp"
#include "../src/util/utf.hpp"
#include "../src/gui/strings.hpp"
#include <dpapi.h>

namespace ej::test {
namespace {
const auto reading = ascii("synthetic reading password");
const auto next_reading = ascii("replacement reading password");
const auto writing = ascii("synthetic writing password");
const auto next_writing = ascii("replacement writing password");
const auto body = ascii("encrypted synthetic text");
Path v2_checkpoint(const Path& db) {
    for (const auto& entry : std::filesystem::directory_iterator(db))
        if (entry.path().extension() == L".v2-checkpoint") return entry.path();
    throw Error("Missing v2 checkpoint.");
}
void policy_and_history(const Path& root) {
    const auto dir = root / L"policy and history", db = root / L"policy store";
    const auto data = dir / L"journal.dat", keys = dir / L"keys.dat";
    Journal::create(dir, reading, {}, db);
    auto title = from_wide(L"旅行 \U0001f4d6");
    Bytes old_data, durable;
    {
        Journal j(dir, db);
        check(j.protocol() == Protocol::v2 && j.inspect().history == History::matched &&
              !j.inspect().authenticated_sealing(), "Invalid default mode or initial anchor.");
        rejects<FileError>([&] { Journal duplicate(dir, db); }, "Concurrent v2 writer opened.");
        j.seal_entry(body, sample_time, title.view(), {});
        old_data = snapshot(data);
        rejects<Authentication>([&] { j.change_policy(v2::PolicyAction::enable, writing, {}, writing); },
                                "Writer credential authorized enabling protection.");
        const auto protected_report = j.change_policy(v2::PolicyAction::enable, reading, {}, writing);
        check(protected_report.authenticated_sealing(), "Protection was not enabled.");
        const auto protected_data = snapshot(data);
        rejects<WritingAuthentication>([&] { j.append(body, sample_time); }, "Protected append accepted no password.");
        rejects<WritingAuthentication>([&] { j.seal_entry(body, sample_time, {}, reading); }, "Writer accepted reading password.");
        check(snapshot(data) == protected_data, "Rejected write modified the archive.");
        j.seal_entry(body, sample_time, {}, writing);
        rejects<Authentication>([&] { j.unlock(writing); }, "Writer credential unlocked history.");
        rejects<WritingAuthentication>([&] { j.change_policy(v2::PolicyAction::change, reading, reading, next_writing); },
                                       "Rotation failed to check the old writing password.");
        const auto changed = j.change_policy(v2::PolicyAction::change, reading, writing, next_writing);
        check(changed.prefix.writer != protected_report.prefix.writer, "Password change did not rotate the writer.");
        rejects<WritingAuthentication>([&] { j.seal_entry(body, sample_time, {}, writing); }, "Retired writer still accepted.");
        j.seal_entry(body, sample_time, {}, next_writing);
        rejects<Authentication>([&] { j.change_policy(v2::PolicyAction::disable, next_writing); },
                                "Writer credential disabled protection.");
        j.change_policy(v2::PolicyAction::disable, reading);
        j.append(body, sample_time);
        j.change_policy(v2::PolicyAction::enable, reading, {}, writing);
        j.change_policy(v2::PolicyAction::reset, reading, {}, next_writing);
        j.seal_entry(body, sample_time, {}, next_writing);
        durable = snapshot(data);
        const auto old_keys = snapshot(keys);
        {
            File deny_replace(keys, GENERIC_READ, FILE_SHARE_READ, OPEN_EXISTING);
            rejects<Error>([&] { j.change_password(reading, next_reading); }, "Read wrapping accepted a blocked replacement.");
        }
        check(snapshot(keys) == old_keys && snapshot(data) == durable, "Failed read password change modified archive.");
        j.change_password(reading, next_reading);
        check(snapshot(data) == durable && snapshot(keys) != old_keys, "Read password change modified the log.");
        rejects<Authentication>([&] { j.unlock(reading); }, "Current file accepted retired reading password.");
        auto arc = j.unlock(next_reading);
        auto at = j.begin();
        for (auto mode : {EntryOrigin::open, EntryOrigin::signed_entry, EntryOrigin::signed_entry,
                          EntryOrigin::open, EntryOrigin::signed_entry}) {
            auto entry = arc.read(at);
            check(entry && entry->origin == mode && equal(entry->text(), body), "Wrong historical mode or entry data.");
        }
        check(!arc.read(at), "A control frame appeared as an entry.");
        const auto cp = v2_checkpoint(db);
        {
            File block_checkpoint(cp, GENERIC_READ, FILE_SHARE_READ, OPEN_EXISTING);
            auto committed = j.seal_entry(body, sample_time, {}, next_writing);
            check(committed.history == History::unavailable && committed.entries() == 6 && !j.uncertain(),
                  "Checkpoint failure hid a completed append.");
        }
        check(j.inspect().history == History::extended, "Recoverable append did not extend the checkpoint.");
        j.inspect(true);
        durable = snapshot(data);
        {
            File block_checkpoint(cp, GENERIC_READ, FILE_SHARE_READ, OPEN_EXISTING);
            rejects<Error>([&] { j.change_policy(v2::PolicyAction::disable, next_reading); },
                           "Policy change bypassed checkpoint failure.");
            check(snapshot(data) == durable && j.inspect().authenticated_sealing(), "Failed policy operation changed the log.");
        }
    }
    overwrite_fixture(data, old_data);
    {
        Journal j(dir, db);
        check(j.inspect().history == History::rollback, "An old open-mode prefix bypassed known policy.");
        rejects<HistoryBlocked>([&] { j.append(body, sample_time); }, "Rollback permitted an open append.");
        rejects<FormatError>([&] { j.reset_history(j.inspect()); }, "Known policy could be reset locally.");
    }
    overwrite_fixture(data, durable);
    auto unknown = durable; unknown[4] = 3;
    overwrite_fixture(data, unknown);
    {
        Journal j(dir, db);
        rejects<Unsupported>([&] { j.inspect(); }, "Unknown v2 version was parsed.");
    }
    overwrite_fixture(data, durable);
    const auto foreign = root / L"foreign v2";
    Journal::create(foreign, reading, writing, root / L"foreign history");
    const auto good_keys = snapshot(keys);
    overwrite_fixture(keys, snapshot(foreign / L"keys.dat"));
    {
        Journal j(dir, db);
        rejects<FormatError>([&] { j.inspect(); }, "Foreign key file was accepted.");
    }
    overwrite_fixture(keys, good_keys);
    const auto legacy = root / L"foreign v1";
    Journal::create_v1(legacy, reading);
    overwrite_fixture(data, snapshot(legacy / L"journal.dat"));
    overwrite_fixture(keys, snapshot(legacy / L"keys.dat"));
    {
        Journal j(dir, db);
        check(j.inspect().history == History::identity, "Known v2 path did not detect replacement by v1.");
        rejects<IdentityChanged>([&] { j.reset_history(j.inspect()); }, "v1 reset bypassed the v2 path binding.");
    }
}
void policy_recovery(const Path& root) {
    const auto dir = root / L"policy recovery", db = root / L"policy recovery history";
    Journal::create(dir, reading, {}, db);
    const auto path = dir / L"journal.dat", pending = dir / L"policy.pending";
    auto intact = snapshot(path);
    const auto h = v2::decode_header(View(intact).first(v2::header_size), FileKind::data);
    auto owner = v2::unlock(snapshot(dir / L"keys.dat"), h, reading);
    Cursor before;
    {
        Journal j(dir, db);
        before = j.inspect().prefix;
    }
    const auto candidate = v2::change_policy(h, before, owner.signing_seed(), writing);
    write_new_file(pending, candidate);
    {
        Journal j(dir, db);
        check(!j.resume_policy() && !j.inspect().authenticated_sealing(), "An unanchored candidate was applied.");
    }
    {
        Checkpoints store(db, resolved_directory(dir), v2::identity(h), 2);
        store.store(v2::parse(h, before, candidate).next, true);
    }
    intact.insert(intact.end(), candidate.begin(), candidate.begin() + 103);
    overwrite_fixture(path, intact);
    {
        Journal j(dir, db);
        check(j.inspect().status == Integrity::truncated && j.resume_policy(), "Anchored interrupted policy did not resume.");
        check(j.inspect().authenticated_sealing() && j.inspect().history == History::matched && !j.resume_policy(),
              "Resumed policy failed exact history verification or was replayed.");
    }
}
void publication_failure(const Path& root) {
    const auto target = root / L"retry creation", db = root / L"creation retry history";
    {
        Staging stage(target);
        const auto fresh = v2::generate();
        const auto initial = v2::genesis(fresh.header, fresh.owner.signing_seed(), {});
        const auto cursor = v2::parse(fresh.header, v2::begin(), initial).next;
        const auto id = v2::identity(fresh.header);
        write_new_file(stage.temp() / L"keys.dat", v2::encode_keys(fresh.header, fresh.owner, reading));
        auto data = v2::encode_header(fresh.header, FileKind::data);
        data.insert(data.end(), initial.begin(), initial.end());
        write_new_file(stage.temp() / L"journal.dat", data);
        // The same commit step as Journal::create, with a handle that denies the rename.
        File pin(stage.temp(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                 OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS);
        rejects<FileError>([&] { Checkpoints::publish_new(db, stage, id, cursor); },
                           "Publishing succeeded while the staging directory was pinned.");
        check(!std::filesystem::exists(target), "A failed rename published a target.");
        for (const auto& file : std::filesystem::directory_iterator(db))
            check(file.path().extension() != L".identity", "A failed rename left an identity binding.");
    }
    Journal::create(target, reading, {}, db);
    Journal journal(target, db);
    check(journal.inspect().history == History::matched, "Same-name journal creation retry was not anchored.");
}
Path install_pending_identity(const Path& target, const Path& db, const PublicKey& key) {
    // Model a process stopped after persisting its reservation, using a real DPAPI blob.
    const auto directory = resolved_directory(target);
    const auto& native = directory.native();
    const auto path_id = digest({reinterpret_cast<const Byte*>(native.data()), native.size() * sizeof(wchar_t)});
    char hex[65]{};
    sodium_bin2hex(hex, sizeof hex, path_id.data(), path_id.size());
    const auto file = db / (std::wstring(hex, hex + 64) + L".identity");
    Bytes bytes(72);
    Writer record(bytes);
    record.literal("EJPN"); record.u32(2); record.put(path_id); record.put(key); record.end();
    DATA_BLOB input{static_cast<DWORD>(bytes.size()), bytes.data()}, protected_record{};
    check(CryptProtectData(&input, L"Test reservation", nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN,
                           &protected_record) != FALSE, "Cannot protect test reservation.");
    Bytes encoded(protected_record.pbData, protected_record.pbData + protected_record.cbData);
    LocalFree(protected_record.pbData);
    write_atomic(file, encoded);
    return file;
}
void publication_recovery(const Path& root) {
    const auto db = root / L"publication history";
    const auto target = root / L"interrupted target", parked = root / L"parked target";
    const auto foreign = root / L"foreign target";
    Journal::create(target, reading, {}, db);
    Journal::create(foreign, reading, {}, root / L"other history");
    const auto original = Journal(target, db).inspect();
    const auto binding = install_pending_identity(target, db, original.binding);
    auto reservation = snapshot(binding);
    const auto original_keys = snapshot(target / L"keys.dat"), original_data = snapshot(target / L"journal.dat");

    std::filesystem::rename(target, parked);
    std::filesystem::rename(foreign, target);
    {
        Journal other(target, db);
        check(other.verify().history == History::identity, "An interrupted publication accepted another archive.");
        rejects<HistoryBlocked>([&] { other.append(body, sample_time); }, "Another archive bypassed the reservation.");
    }
    check(snapshot(binding) == reservation, "An identity mismatch changed the reservation.");
    std::filesystem::rename(target, foreign);
    std::filesystem::rename(parked, target);
    check(Journal(target, db).verify().history == History::matched && snapshot(binding) != reservation,
          "Reopening the published archive did not finalize the reservation.");

    std::filesystem::rename(target, parked);
    const auto committed = snapshot(binding);
    rejects<IdentityChanged>([&] { Journal::create(target, reading, {}, db); },
                             "A vacant but trusted target was rebound.");
    check(snapshot(binding) == committed && !std::filesystem::exists(target), "A trusted binding was modified.");
    std::filesystem::rename(parked, target);
    check(snapshot(target / L"keys.dat") == original_keys && snapshot(target / L"journal.dat") == original_data,
          "Publication recovery modified the archive.");

    const auto retry = root / L"unpublished reservation";
    Journal::create(retry, reading, {}, db);
    const auto retry_id = Journal(retry, db).inspect().binding;
    const auto retry_binding = install_pending_identity(retry, db, retry_id);
    reservation = snapshot(retry_binding);
    std::filesystem::rename(retry, parked);
    {
        File pin(retry_binding, GENERIC_READ, FILE_SHARE_READ, OPEN_EXISTING);
        rejects<FileError>([&] { Journal::create(retry, reading, {}, db); },
                           "Journal was published when DPAPI path reservation could not be written.");
        check(!std::filesystem::exists(retry) && snapshot(retry_binding) == reservation,
              "A failed reservation write changed the binding or published the archive.");
    }
    Journal::create(retry, next_reading, {}, db);
    Journal journal(retry, db);
    check(journal.inspect().history == History::matched && journal.inspect().binding != retry_id,
          "A vacant target with an interrupted reservation could not be safely reused.");
}
void backup_names(const Path& root) {
    const auto target = root / L"backup source", db = root / L"backup history";
    Journal::create(target, reading, {}, db);
    Journal journal(target, db);
    journal.append(body, sample_time);
    const auto prefix = journal.inspect().prefix;
    for (const auto* name : {L".journal-stage-backup", L".JoUrNaL-StAgE-Mixed"}) {
        const auto dest = root / name;
        std::string message;
        try { journal.backup(dest); }
        catch (const FormatError& error) { message = error.what(); }
        check(message == "Backup folder names cannot begin with .journal-stage-." && !std::filesystem::exists(dest),
              "Reserved backup name was accepted or gave the wrong error.");
        gui::set_language(Language::english);
        check(gui::error_text(message) == L"Backup folder names cannot begin with .journal-stage-.",
              "Incorrect English backup error.");
        gui::set_language(Language::chinese);
        check(gui::error_text(message) == L"备份文件夹名称不能以 .journal-stage- 开头。",
              "Incorrect Chinese backup error.");
        gui::set_language(Language::english);
    }
    const auto dest = root / L"ordinary backup";
    journal.backup(dest);
    Journal restored(dest, root / L"new Windows profile history");
    auto archive = restored.unlock(reading);
    auto at = restored.begin();
    const auto entry = archive.read(at);
    check(entry && equal(entry->text(), body) && at == prefix && !archive.read(at) &&
          restored.inspect().history == History::matched, "Ordinary encrypted backup did not restore.");
}
void process_interruption(const Path& root) {
    const auto target = root / L"process interruption";
    check(CreateDirectoryW(target.c_str(), nullptr) != FALSE, "Cannot create process interruption fixture.");
    const auto source = target / L"source", db = target / L"history";
    Journal::create_v1(source, reading);
    {
        Journal j(source, db);
        j.append(body, sample_time);
        j.append(body, sample_time);
    }
    const auto before = snapshot(source / L"journal.dat"), keys = snapshot(source / L"keys.dat");
    std::wstring executable(32768, L'\0');
    const auto length = GetModuleFileNameW(nullptr, executable.data(), static_cast<DWORD>(executable.size()));
    check(length && length < executable.size(), "Cannot find test executable.");
    executable.resize(length);
    std::wstring args = L"\"" + executable + L"\" interrupt-migration \"" + target.wstring() + L"\"";
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION info{};
    check(CreateProcessW(executable.c_str(), args.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &startup, &info) != FALSE,
          "Cannot start migration interruption fixture.");
    CloseHandle(info.hThread);
    const auto wait = WaitForSingleObject(info.hProcess, 60000);
    DWORD exit_code{};
    const bool exited = GetExitCodeProcess(info.hProcess, &exit_code) != FALSE;
    if (wait == WAIT_TIMEOUT) TerminateProcess(info.hProcess, 1);
    CloseHandle(info.hProcess);
    check(wait == WAIT_OBJECT_0 && exited && exit_code == 73, "Migration child did not terminate mid-copy.");
    check(!std::filesystem::exists(target / L"new archive") && snapshot(source / L"journal.dat") == before &&
          snapshot(source / L"keys.dat") == keys, "Interrupted migration modified source or published target.");
    bool found_staging = false;
    for (const auto& item : std::filesystem::directory_iterator(target)) {
        if (!staged_directory_name(item.path())) continue;
        found_staging = true;
        rejects<FormatError>([&] { Journal j(item.path(), db); }, "Aborted process left an admissible staging archive.");
    }
    check(found_staging, "Interrupted migration did not reach staging.");
}
void migrations(const Path& root) {
    const auto path = root / L"legacy migration", db = root / L"migration history";
    Journal::create_v1(path, reading);
    Journal source(path, db);
    check(source.protocol() == Protocol::v1 && Migration::targets(Protocol::v1) == std::vector{Protocol::v2} &&
          Migration::targets(Protocol::v2).empty(), "Migration registry returned the wrong routes.");
    const auto empty = root / L"empty migrated";
    Migration::run(source, Protocol::v2, empty, reading, next_reading);
    {
        Journal j(empty, db);
        check(j.inspect().entries() == 0 && j.inspect().history == History::matched, "Empty migration anchor failed.");
        rejects<Unsupported>([&] { Migration::run(j, Protocol::v1, root / L"downgrade", next_reading, reading); },
                             "Downgrade accepted.");
    }
    const auto target = root / L"migrated";
    rejects<Unsupported>([&] { Migration::run(source, Protocol::v1, target, reading, next_reading); },
                         "Same-version migration accepted.");
    rejects<Authentication>([&] { Migration::run(source, Protocol::v2, target, writing, next_reading); },
                            "Migration accepted a wrong reading password.");
    rejects<FormatError>([&] { Migration::run(source, Protocol::v2, path / L"nested", reading, next_reading); },
                         "Migration created an archive inside the source.");
    rejects<FormatError>([&] { Migration::run(source, Protocol::v2, empty, reading, next_reading); },
                         "Migration overwrote an existing destination.");
    const auto denied_parent = root / L"not a directory";
    write_new_file(denied_parent, {});
    rejects<Error>([&] { Migration::run(source, Protocol::v2, denied_parent / L"new archive", reading, next_reading); },
                   "Migration accepted an unwritable destination parent.");
    const auto damaged = root / L"damaged migration source";
    source.backup(damaged);
    auto damaged_bytes = snapshot(damaged / L"journal.dat");
    damaged_bytes.push_back(0);
    overwrite_fixture(damaged / L"journal.dat", damaged_bytes);
    {
        Journal broken(damaged, db);
        rejects<FormatError>([&] { Migration::run(broken, Protocol::v2, target, reading, next_reading); },
                             "Migration accepted a damaged source.");
    }
    const auto large = Bytes(max_text, 'p');
    for (unsigned i = 0; i < 10; ++i) source.append(i == 0 ? body : View(large), sample_time);
    const auto before = source.inspect();
    const auto original_keys = snapshot(path / L"keys.dat");
    rejects<MigrationCancelled>([&] {
        Migration::run(source, Protocol::v2, target, reading, next_reading, writing,
                       [](auto phase, auto count, auto) { return phase != MigrationPhase::copying || !count; });
    }, "Cancelled migration was published.");
    check(!std::filesystem::exists(target), "Cancelled migration left a published destination.");
    bool disk_failure = false;
    rejects<Error>([&] {
        Migration::run(source, Protocol::v2, target, reading, next_reading, {}, [&](auto phase, auto count, auto) {
            if (phase == MigrationPhase::copying && count == 1) {
                disk_failure = true;
                throw FileError("Simulated destination write failure.", ERROR_DISK_FULL);
            }
            return true;
        });
    }, "Migration suppressed an injected disk-full error.");
    check(disk_failure && !std::filesystem::exists(target), "Disk failure published a destination.");
    const auto original_digest = [&] {
        File file(path / L"journal.dat", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, OPEN_EXISTING);
        return digest(read_bounded(file, 12u << 20));
    };
    const auto source_hash = original_digest();
    std::optional<File> blocked_stage;
    rejects<FileError>([&] {
        Migration::run(source, Protocol::v2, target, reading, next_reading, writing, [&](auto phase, auto, auto) {
            if (phase == MigrationPhase::publishing) {
                for (const auto& item : std::filesystem::directory_iterator(root)) {
                    if (staged_directory_name(item.path())) {
                        blocked_stage.emplace(item.path(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                              OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS);
                        break;
                    }
                }
                check(blocked_stage.has_value(), "Cannot pin migration staging directory.");
            }
            return true;
        });
    }, "Migration published despite a denied rename.");
    blocked_stage.reset();
    check(!std::filesystem::exists(target), "Failed migration published a directory.");
    bool contested = false;
    rejects<FormatError>([&] {
        Migration::run(source, Protocol::v2, target, reading, next_reading, writing, [&](auto phase, auto, auto) {
            if (phase == MigrationPhase::publishing) {
                contested = CreateDirectoryW(target.c_str(), nullptr) != FALSE;
                if (contested) write_new_file(target / L"competitor.txt", body);
            }
            return true;
        });
    }, "Migration accepted a competing destination.");
    check(contested && equal(snapshot(target / L"competitor.txt"), body), "Migration touched the competing directory.");
    check(original_digest() == source_hash && snapshot(path / L"keys.dat") == original_keys,
          "Failed publication modified the migration source.");
    check(DeleteFileW((target / L"competitor.txt").c_str()) && RemoveDirectoryW(target.c_str()),
          "Cannot remove the competing directory fixture.");
    Migration::run(source, Protocol::v2, target, reading, next_reading, writing);
    check(source.inspect().prefix == before.prefix && snapshot(path / L"keys.dat") == original_keys,
          "Migration modified the source.");
    Journal j(target, db);
    check(j.inspect().history == History::matched && j.inspect().entries() == 10 &&
          j.inspect().authenticated_sealing() && j.inspect().binding != before.binding, "Migration anchor or mode failed.");
    auto arc = j.unlock(next_reading);
    auto at = j.begin();
    for (unsigned i = 0; i < 10; ++i) {
        auto e = arc.read(at);
        check(e && e->title().empty() && e->origin == EntryOrigin::migrated &&
              equal(e->text(), i == 0 ? body : View(large)) && e->stamp().utc == sample_time.utc &&
              e->stamp().offset_minutes == sample_time.offset_minutes, "Migrated user data mismatch.");
    }
    check(!arc.read(at), "Extra entries in migrated journal.");
    Staging staged(root / L"never published");
    write_new_file(staged.temp() / L"journal.dat", ascii("stub"));
    write_new_file(staged.temp() / L"keys.dat", ascii("stub"));
    rejects<FormatError>([&] { Journal unfinished(staged.temp(), db); }, "An unpublished staging directory opened.");
}
}
void v2_tests(const Path& root) {
    policy_and_history(root);
    std::cout << "[pass] v2 credentials, historical signatures, rollbacks and password changes\n";
    policy_recovery(root);
    std::cout << "[pass] v2 anchored policy crash recovery\n";
    publication_failure(root);
    publication_recovery(root);
    std::cout << "[pass] failed publication retry, interrupted reservation and committed path identity\n";
    backup_names(root);
    std::cout << "[pass] reserved backup names, bilingual errors and encrypted restore\n";
    migrations(root);
    process_interruption(root);
    std::cout << "[pass] v1-to-v2 streaming migration, cancellation and local checkpoint\n";
}
void interrupt_migration(const Path& target) {
    Journal source(target / L"source", target / L"history");
    Migration::run(source, Protocol::v2, target / L"new archive", reading, next_reading, {},
                   [](auto phase, auto count, auto) {
                       if (phase == MigrationPhase::copying && count == 1)
                           TerminateProcess(GetCurrentProcess(), 73);
                       return true;
                   });
    throw Error("Failed to terminate migration process.");
}
void produce_interop_v2(const Path& dir) {
    const auto db = dir.parent_path() / L"test-history";
    Journal::create(dir, reading, writing, db);
    auto title = from_wide(L"架构互读 \U0001F4D6");
    Journal(dir, db).seal_entry(body, sample_time, title.view(), writing);
}
void consume_interop_v2(const Path& dir) {
    Journal j(dir, dir.parent_path() / L"test-history");
    auto title = from_wide(L"架构互读 \U0001F4D6");
    auto arc = j.unlock(reading);
    auto at = j.begin();
    auto entry = arc.read(at);
    check(entry && entry->origin == EntryOrigin::signed_entry && equal(entry->title(), title.view()) &&
          equal(entry->text(), body) && entry->stamp().utc == sample_time.utc &&
          entry->stamp().offset_minutes == sample_time.offset_minutes && !arc.read(at), "V2 cross-target read failed.");
}
} // namespace ej::test
