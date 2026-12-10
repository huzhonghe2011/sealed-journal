#include "test.hpp"
#include "v1_fixture.hpp"
#include "../src/gui/dialogs.hpp"
#include "../src/util/utf.hpp"
#include <shlobj.h>
#include <cwchar>

namespace ej::test {
namespace {
constexpr auto pw = "security regression fixture";
constexpr auto msg = "a sealed fixture";

Path file_with_extension(const Path& dir, std::wstring_view extension) {
    for (const auto& entry : std::filesystem::directory_iterator(dir))
        if (entry.path().extension().native() == extension) return entry.path();
    throw Error("Missing test checkpoint file.");
}
Bytes decode_hex(std::string_view text) {
    Bytes bytes(text.size() / 2);
    check(sodium_hex2bin(bytes.data(), bytes.size(), text.data(), text.size(), nullptr, nullptr, nullptr) == 0,
          "Invalid v1 fixture encoding.");
    return bytes;
}
void v1_compatibility(const Path& root) {
    const auto dir = root / L"legacy v1 fixture";
    if (!CreateDirectoryW(dir.c_str(), nullptr)) throw Error("Cannot create legacy fixture directory.");
    const auto original = decode_hex(v1_data);
    write_new_file(dir / L"keys.dat", decode_hex(v1_keys));
    write_new_file(dir / L"journal.dat", original);
    Journal journal(dir, root / L"v1 fixture history");
    const auto report = journal.inspect(true);
    check(report.status == Integrity::valid && report.history == History::no_baseline && report.prefix.count == 1,
          "v1 fixture did not open.");
    {
        auto archive = journal.unlock(ascii(v1_password));
        Cursor cursor;
        auto entry = archive.read(cursor);
        check(entry && equal(entry->text(), ascii(v1_text)) && entry->stamp().utc == sample_time.utc &&
              entry->stamp().offset_minutes == sample_time.offset_minutes && !archive.read(cursor),
              "v1 fixture did not decrypt.");
    }
    const auto appended = journal.append(ascii(msg), sample_time);
    const auto current = snapshot(dir / L"journal.dat");
    check(appended.prefix.count == 2 && current.size() > original.size() &&
          equal(View(current).first(original.size()), original), "Appending modified the original v1 bytes.");
}
void history_tests(const Path& root) {
    auto directory = root / L"known history";
    auto db = root / L"isolated history storage";
    auto data = directory / L"journal.dat";
    Journal::create_v1(directory, ascii(pw));
    Bytes one, two;
    {
        Journal j(directory, db);
        check(j.inspect().history == History::no_baseline, "First use was reported as previously verified.");
        check(j.inspect(true).history == History::no_baseline, "First baseline reported as a prior match.");
        check(j.verify().history == History::matched, "Initial baseline was not persisted.");
        Cursor first = j.append(ascii(msg), sample_time).prefix;
        check(first.count == 1 && j.verify().history == History::matched, "Append did not update history.");
        one = snapshot(data);
        auto cp = file_with_extension(db, L".checkpoint");
        {
            File impede_replace(cp, GENERIC_READ, FILE_SHARE_READ, OPEN_EXISTING);
            const auto result = j.append(ascii("committed once"), sample_time);
            check(result.prefix.count == 2 && result.history == History::unavailable && !j.uncertain(),
                  "A committed entry was reported as a failed or uncertain write.");
        }
        two = snapshot(data);
        check(j.inspect().history == History::extended, "Flushed extension did not match its anchored boundary.");
        check(j.verify().history == History::extended && j.verify().history == History::matched &&
              snapshot(data) == two, "Checkpoint recovery replayed or failed to acknowledge a committed entry.");
        {
            File other_instance(db / L"history.lock", GENERIC_READ | GENERIC_WRITE, 0, OPEN_EXISTING);
            check(j.inspect().history == History::unavailable, "Concurrent checkpoint transaction acquired.");
            rejects<HistoryBlocked>([&]{ j.append(ascii(msg), sample_time); }, "Append bypassed checkpoint lock.");
        }
        auto backup = root / L"encrypted backup";
        j.backup(backup);
        check(snapshot(backup / L"journal.dat") == two &&
              snapshot(backup / L"keys.dat") == snapshot(directory / L"keys.dat"), "Inconsistent backup.");
        rejects<FormatError>([&]{ j.backup(backup); }, "Backup overwrote an existing destination.");
        Journal moved(backup, db);
        check(moved.inspect(true).history == History::matched, "Identical history at another path was rejected.");
    }

    // The old snapshot and deletion of a complete tail block produce the same valid prefix.
    overwrite_fixture(data, one);
    {
        Journal j(directory, db);
        auto report = j.inspect(true);
        check(report.status == Integrity::valid && report.history == History::rollback,
              "Publicly valid rollback was accepted as current history.");
        rejects<HistoryBlocked>([&]{ j.append(ascii(msg), sample_time); }, "Rollback allowed append.");
        auto archive = j.unlock(ascii(pw));
        Cursor at;
        check(archive.read(at).has_value() && !archive.read(at), "Rollback could not be inspected read-only.");
    }
    overwrite_fixture(data, two);
    Bytes alternate = two;
    const auto last_record = one.size();
    alternate[last_record + prefix_size] ^= 1;
    auto new_hash = digest(View(alternate).subspan(last_record, alternate.size() - last_record - 32));
    std::copy(new_hash.begin(), new_hash.end(), alternate.end() - 32);
    overwrite_fixture(data, alternate);
    {
        Journal j(directory, db);
        auto report = j.inspect(true);
        check(report.status == Integrity::valid && report.history == History::replaced,
              "Recomputed public chain did not trigger replacement warning.");
        auto archive = j.unlock(ascii(pw));
        Cursor at;
        check(archive.read(at).has_value(), "Unchanged first entry failed.");
        rejects<EntryAuthentication>([&]{ archive.read(at); }, "Unauthenticated suffix accepted.");
    }
    const auto pub = load_keys(directory / L"keys.dat").pub;
    auto third = make_block(pub, new_hash, sample_time, ascii("following a fork"));
    alternate.insert(alternate.end(), third.begin(), third.end());
    overwrite_fixture(data, alternate);
    {
        Journal j(directory, db);
        auto report = j.inspect();
        check(report.history == History::fork, "Larger fork accepted.");
        auto stale = report;
        ++stale.prefix.count;
        rejects<FormatError>([&]{ j.reset_history(stale); }, "Stale reset confirmation accepted.");
        check(j.reset_history(report).history == History::matched &&
              j.verify().history == History::matched, "Explicit re-establishment failed.");
    }
    const auto checkpoint = file_with_extension(db, L".checkpoint");
    overwrite_fixture(checkpoint, ascii("corrupt protected checkpoint"));
    {
        Journal j(directory, db);
        check(j.inspect(true).history == History::unavailable, "DPAPI error treated as a new baseline.");
        rejects<HistoryBlocked>([&]{ j.append(ascii(msg), sample_time); }, "Damaged checkpoint allowed append.");
        check(equal(snapshot(checkpoint), ascii("corrupt protected checkpoint")), "Corrupt checkpoint overwritten.");
    }
    std::filesystem::remove(checkpoint);
    {
        Journal j(directory, db);
        check(j.inspect(true).history == History::unavailable, "Missing known checkpoint treated as first use.");
        j.reset_history(j.inspect());
    }
    const auto foreign = root / L"new identity";
    Journal::create_v1(foreign, ascii("foreign password"));
    overwrite_fixture(directory / L"keys.dat", snapshot(foreign / L"keys.dat"));
    overwrite_fixture(data, snapshot(foreign / L"journal.dat"));
    {
        Journal j(directory, db);
        const auto previous = snapshot(checkpoint);
        auto report = j.inspect(true);
        check(report.history == History::identity, "Replaced public key at a known path was not detected.");
        rejects<HistoryBlocked>([&]{ j.append(ascii(msg), sample_time); }, "Identity change allowed append.");
        check(j.reset_history(report).history == History::matched && snapshot(checkpoint) == previous,
              "Rebinding the path changed the old archive's trusted history.");
    }
}
HDROP fake_drop(std::initializer_list<std::wstring_view> paths) {
    size_t units = 1;
    for (auto path : paths) units += path.size() + 1;
    auto buffer = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, sizeof(DROPFILES) + units * sizeof(wchar_t));
    if (!buffer) throw std::bad_alloc{};
    auto* start = static_cast<DROPFILES*>(GlobalLock(buffer));
    if (!start) { GlobalFree(buffer); throw std::bad_alloc{}; }
    start->pFiles = sizeof(DROPFILES);
    start->fWide = TRUE;
    auto* name = reinterpret_cast<wchar_t*>(start + 1);
    for (auto path : paths) {
        std::copy(path.begin(), path.end(), name);
        name += path.size() + 1;
    }
    GlobalUnlock(buffer);
    return reinterpret_cast<HDROP>(buffer);
}
void targets_and_drafts(const Path& root) {
    using namespace gui;
    auto dir = long_path(root);
    for (int i = 0; i < 5; ++i)
        dir /= L"路径 空格 \U0001F4D6 a deliberately long directory segment for UTF-16";
    std::filesystem::create_directories(dir);
    auto journal = dir / L"日记 \U0001F4D6";
    auto db = root / L"target history";
    Journal::create_v1(journal, ascii(pw));
    struct Drop { HDROP h; ~Drop() { DragFinish(h); } };
    Drop single{fake_drop({journal.native()})};
    Drop multi{fake_drop({journal.native(), dir.native()})};
    check(drop_directory(multi.h).empty(), "Multiple dropped folders accepted.");
    {
        Journal j(drop_directory(single.h), db);
        check(j.inspect().status == Integrity::valid && j.directory().native().size() > 260,
              "Long Unicode dropped directory rejected.");
        rejects<FormatError>([&]{ Journal plain(dir, db); }, "Ordinary folder accepted.");
        rejects<FormatError>([&]{ Journal file(journal / L"keys.dat", db); }, "A file accepted as a folder.");
    }
    auto header = snapshot(journal / L"journal.dat");
    auto bad = header;
    bad[0] ^= 1;
    overwrite_fixture(journal / L"journal.dat", bad);
    rejects<FormatError>([&]{ Journal damaged(journal, db); damaged.inspect(); }, "Bad journal header accepted.");
    bad = header;
    bad[4] = 2;
    overwrite_fixture(journal / L"journal.dat", bad);
    rejects<Unsupported>([&]{ Journal future(journal, db); future.inspect(); }, "Unsupported version was not distinguished.");
    overwrite_fixture(journal / L"journal.dat", header);

    auto other = root / L"other journal";
    Journal::create_v1(other, ascii("different fixture password"));
    auto current = std::make_unique<Journal>(journal, db);
    auto target = std::make_unique<Journal>(other, db);
    auto unlocked = std::optional<Archive>(current->unlock(ascii(pw)));
    target->inspect();
    std::string_view draft = "unsealed draft fixture";
    bool save_blocked = false, bad_target = false;
    auto save = [&] {
        if (save_blocked) throw Error("Simulated save failure.");
        current->append(ascii(draft), sample_time);
        draft = {};
    };
    auto recheck = [&] {
        if (bad_target) throw Error("Simulated target failure.");
        target->inspect(true);
    };
    auto accept = [&] { unlocked.reset(); current = std::move(target); draft = {}; };
    finish_open(DraftChoice::cancel, true, save, recheck, accept);
    finish_open(DraftChoice::save, false, save, recheck, accept);
    check(unlocked && !draft.empty() && current->verify().prefix.count == 0, "Cancel touched archive or draft.");
    save_blocked = true;
    rejects<Error>([&]{ finish_open(DraftChoice::save, true, save, recheck, accept); }, "Save failure hidden.");
    check(unlocked && !draft.empty() && current->verify().prefix.count == 0, "Save failure discarded state.");
    save_blocked = false;
    bad_target = true;
    rejects<Error>([&]{ finish_open(DraftChoice::discard, true, save, recheck, accept); }, "Open failure hidden.");
    check(unlocked && !draft.empty() && current->verify().prefix.count == 0, "Target failure discarded state.");
    rejects<Error>([&]{ finish_open(DraftChoice::save, true, save, recheck, accept); }, "Late target failure hidden.");
    check(unlocked && draft.empty() && current->verify().prefix.count == 1, "Late failure duplicated or lost a commit.");
    bad_target = false;
    finish_open(DraftChoice::discard, true, save, recheck, accept);
    check(!unlocked && current->verify().prefix.count == 0 &&
          current->directory() == resolved_directory(other), "An empty draft prevented a direct switch.");
    rejects<Authentication>([&]{ current->unlock(ascii(pw)); }, "Original password unlocked the target.");
    check(current->unlock(ascii("different fixture password")).end() == header_size, "Target password failed.");
    target = std::make_unique<Journal>(journal, db);
    draft = "second saved draft";
    finish_open(DraftChoice::save, true, save, recheck, accept);
    check(draft.empty() && current->verify().prefix.count == 1, "Save-and-open wrote to the target.");
    target = std::make_unique<Journal>(other, db);
    check(target->verify().prefix.count == 1, "Save-and-open did not seal the original draft.");
    draft = "to be discarded";
    finish_open(DraftChoice::discard, true, save, recheck, accept);
    check(draft.empty() && current->verify().prefix.count == 1, "Discard-and-open appended an entry.");
}
void preferences_and_cleanup(const Path& root) {
    auto portable = root / L"portable.ini", fallback = root / L"appdata" / L"config.ini";
    Config config(portable, fallback);
    auto prefs = config.load(Language::chinese);
    check(prefs.language == Language::chinese && !prefs.idle_minutes && prefs.lock_session && prefs.lock_suspend,
          "Wrong first-run preferences.");
    prefs.language = Language::english;
    prefs.idle_minutes = 5;
    prefs.reading_split = 575;
    prefs.placement = RECT{1, 2, 801, 602};
    check(config.save(prefs), "Portable preference write failed.");
    auto restored = Config(portable, fallback).load(Language::chinese);
    check(restored.language == Language::english && restored.idle_minutes == 5 && restored.reading_split == 575 &&
          restored.placement && restored.placement->right == 801, "Portable preferences not restored.");
    overwrite_fixture(portable, ascii("[General]\nLanguage=bad\n[Security]\nAutoLockMinutes=4\n"
                                     "LockOnSessionLock=bad\nBypassIntegrity=1\n[Window]\nX=-9999999\nReadingSplit=-3\n"));
    restored = Config(portable, fallback).load(Language::chinese);
    check(restored.language == Language::chinese && restored.idle_minutes == 0 &&
          restored.lock_session && !restored.placement && restored.reading_split == 360, "Malformed preferences did not fall back.");
    if (!CreateDirectoryW((root / L"read-only.ini").c_str(), nullptr)) throw Error("Cannot create config fixture.");
    Config blocked(root / L"read-only.ini", fallback);
    prefs.language = Language::chinese;
    check(blocked.save(prefs), "Fallback preference write failed.");
    check(Config(root / L"read-only.ini", fallback).load(Language::english).language == Language::chinese,
          "Fallback preference was not selected on restart.");

    gui::set_language(Language::english);
    check(std::wstring_view(gui::tr(gui::Text::draft_save)) == L"Save and Open", "English draft action missing.");
    gui::set_language(Language::chinese);
    check(std::wstring_view(gui::tr(gui::Text::draft_save)) == L"保存并打开" &&
          gui::error_text("Unsupported key format or algorithm.") == L"不支持的密钥文件格式或算法。",
          "Switching to Chinese did not update dialogs and errors.");

    Fixed<65> temporary{};
    temporary.fill(0x5a);
    try { WipeOnExit cleanup(temporary); throw Error("Sentinel exception."); }
    catch (const Error&) {}
    check(sodium_is_zero(temporary.data(), temporary.size()), "Optimized exception cleanup failed to clear all bytes.");
    Secret secret(32);
    const auto location = secret.data();
    secret.lock_memory();
    check(sodium_mprotect_noaccess(location) == 0, "Private-key protection failed.");
    MEMORY_BASIC_INFORMATION info{};
    check(VirtualQuery(location, &info, sizeof(info)) == sizeof(info) && info.Protect == PAGE_NOACCESS,
          "Private-key allocation remains accessible.");
    secret.clear();
    check(secret.size() == 0 && !secret.data() &&
          VirtualQuery(location, &info, sizeof(info)) == sizeof(info) && info.State == MEM_FREE,
          "Protected allocation was not released.");
}
}
void v11_tests(const Path& root) {
    v1_compatibility(root);
    std::cout << "[pass] upstream v1 fixture decryption and byte-preserving append\n";
    history_tests(root);
    std::cout << "[pass] local history, rollback, identity, concurrency and backup\n";
    targets_and_drafts(root);
    std::cout << "[pass] dropped paths, archive admission and draft switch transactions\n";
    preferences_and_cleanup(root);
    std::cout << "[pass] preferences, language and optimized sensitive-memory cleanup\n";
}
} // namespace ej::test
