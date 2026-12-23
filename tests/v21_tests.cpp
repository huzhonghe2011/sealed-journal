#include "test.hpp"
#include "../src/gui/reading.hpp"
#include "../src/gui/tools.hpp"
#include "../src/journal/commit.hpp"
#include "../src/util/utf.hpp"
#include <map>

namespace ej::test {
namespace {
const auto password = ascii("synthetic v2.1 fixture");
using Snapshot = std::map<Path, Bytes>;
Snapshot files(const Path& dir) {
    Snapshot result;
    for (const auto& f : std::filesystem::directory_iterator(dir))
        if (f.is_regular_file()) result.emplace(f.path().filename(), snapshot(f.path()));
    return result;
}
Path only(const Path& dir, std::wstring_view extension) {
    for (const auto& f : std::filesystem::directory_iterator(dir))
        if (f.path().extension().native() == extension) return f.path();
    throw Error("Expected protected fixture file.");
}
void locations(const Path& root, bool modern) {
    const auto path = root / L"日记 A", db = root / L"local", moved = root / L"moved";
    std::filesystem::create_directory(root);
    if (modern) Journal::create(path, password, {}, db);
    else Journal::create_v1(path, password);
    const auto resolved = resolved_directory(path);
    auto report = Journal(path, db).inspect(true);
    check(list_locations(db).items.empty(), "A digest-only legacy record fabricated a path.");
    const auto binding = only(db, L".identity");
    const auto old = snapshot(binding);
    auto item = remember_location(db, resolved, report);
    auto list = list_locations(db);
    check(list.items.size() == 1 && list.items[0] == item && snapshot(binding) == old,
          "Backfill did not preserve the existing binding.");
    const auto local = only(db, L".location");
    const auto bytes = snapshot(local);
    const auto name = resolved.native();
    const View raw{reinterpret_cast<const Byte*>(name.data()), name.size() * sizeof(wchar_t)};
    check(std::search(bytes.begin(), bytes.end(), raw.begin(), raw.end()) == bytes.end(), "Plaintext path on disk.");
    const auto cp = only(db, modern ? L".v2-checkpoint" : L".checkpoint");
    const auto known = snapshot(cp);
    const auto before = files(db);
    overwrite_fixture(local, ascii("unreadable"));
    check(list_locations(db).unreadable == 1 && list_locations(db).items.empty(),
          "Corrupt DPAPI location was trusted.");
    overwrite_fixture(local, bytes);
    {
        Journal writer(path, db);
        check(probe_location(item) == Presence::here, "Probe conflicted with open journal.");
    }
    {
        File deny(path / L"keys.dat", GENERIC_READ, 0, OPEN_EXISTING);
        check(probe_location(item) == Presence::unavailable, "Access failure was reported missing.");
    }
    check(files(db) == before, "Probe wrote to the local store.");
    const auto target = recycle_target(item, report);
    check(still_selected(target), "Real selection did not match.");
    std::filesystem::rename(path, moved);
    check(probe_location(item) == Presence::missing, "Missing location misclassified.");
    std::filesystem::create_directory(path);
    std::filesystem::copy_file(moved / L"keys.dat", path / L"keys.dat");
    check(probe_location(item) == Presence::incomplete, "Missing data file overlooked.");
    std::filesystem::remove(path / L"keys.dat");
    std::filesystem::remove(path);
    Journal::create_v1(path, password);
    check(probe_location(item) == Presence::other, "Different journal reported as the same.");
    rejects<IdentityChanged>([&]{ still_selected(target); }, "Substitution passed final review.");
    rejects<IdentityChanged>([&]{ forget_location(db, item, Cleanup::recycled); }, "Removed reused path.");
    rejects<IdentityChanged>([&]{ remember_location(db, resolved, Journal(path, db).inspect()); },
                             "Overwrote the original location on conflict.");
    check(files(db) == before, "A rejected selection changed local state.");
    std::filesystem::rename(path, root / L"other");
    const auto second = remember_location(db, resolved_directory(moved), Journal(moved, db).inspect(true));
    {
        File deny(binding, GENERIC_READ, FILE_SHARE_READ, OPEN_EXISTING);
        rejects<Error>([&]{ forget_location(db, item, Cleanup::recycled); }, "Advisory cleanup failure missed.");
        check(saved_location(db, resolved) == item, "Lost retry token.");
        check(mark_cleanup_pending(db, item) && list_locations(db).retry == std::vector<Location>{item},
              "Did not persist the cleanup retry.");
    }
    {
        File deny(local, GENERIC_READ, FILE_SHARE_READ, OPEN_EXISTING);
        rejects<Error>([&]{ forget_location(db, item, Cleanup::recycled); }, "Partial cleanup failure missed.");
        check(!std::filesystem::exists(binding), "Binding was not cleared first.");
    }
    std::filesystem::rename(moved, path);
    const auto fresh = remember_location(db, resolved, Journal(path, db).inspect(true));
    check(list_locations(db).retry.empty() && fresh.generation != item.generation, "Reopen did not renew generation.");
    std::filesystem::rename(path, moved);
    rejects<IdentityChanged>([&]{ forget_location(db, item, Cleanup::recycled); }, "Stale retry cleared new record.");
    forget_location(db, fresh, Cleanup::recycled);
    forget_location(db, fresh, Cleanup::recycled);
    check(!std::filesystem::exists(local) && !std::filesystem::exists(binding) &&
          saved_location(db, second.path) == second && snapshot(cp) == known, "Cleanup crossed identities or paths.");
    forget_location(db, second, Cleanup::forgotten);
    check(list_locations(db).items.empty() && snapshot(cp) == known && std::filesystem::exists(moved / L"keys.dat"),
          "Forget removed files or checkpoint.");
    std::filesystem::rename(moved, path);
    check(Journal(path, db).inspect(true).history == History::matched, "Restoration lost its history.");
}
void read_only_and_filters(const Path& root, bool modern) {
    using namespace gui;
    const auto dir = root / L"source", db = root / L"history";
    std::filesystem::create_directory(root);
    if (modern) Journal::create(dir, password, {}, db);
    else Journal::create_v1(dir, password);
    Journal source(dir, db);
    auto empty = source.inspect(true);
    check(check_entries(nullptr, source.begin(), empty).state == EntryCheck::empty, "Empty entry coverage wrong.");
    remember_location(db, source.directory(), empty);
    const auto title = modern ? ascii("January Walk") : View{};
    source.seal_entry(ascii("first"), {sample_time.utc, -60}, title, {});
    source.seal_entry(ascii("second"), sample_time, {}, {});
    source.seal_entry(ascii("third"), sample_time, title, {});
    auto session = source.unlock(password);
    const auto backup = source.backup(root / L"copy");
    const auto before = files(db), original = files(dir), copied = files(backup.path);
    check(backup.path == resolved_directory(root / L"copy"), "Backup returned the wrong path.");
    {
        Journal copy(backup.path, ReadOnly::copy);
        check(!copy.writable() && !copy.resume_policy(), "Read-only inspection acquired write privileges.");
        rejects<Error>([&]{ copy.append(ascii("no"), sample_time); }, "Wrote to backup.");
        rejects<Authentication>([&]{ copy.unlock(ascii("incorrect"), nullptr, false); }, "Bad backup password accepted.");
        Report report;
        auto archive = copy.unlock(password, &report, false);
        check(matches_backup(backup, copy.directory(), report) && !matches_backup(backup, source.directory(), report),
              "Backup did not bind to actual destination.");
        check(check_entries(nullptr, copy.begin(), report).state == EntryCheck::skipped, "Claimed locked coverage.");
        auto wrong = report;
        ++wrong.prefix.offset;
        check(!matches_backup(backup, copy.directory(), wrong), "Replaced backup boundary accepted.");
        wrong = report;
        wrong.binding[0] ^= 1;
        check(!matches_backup(backup, copy.directory(), wrong), "Different backup identity accepted.");
        auto invalid = copy.begin();
        invalid.offset = report.prefix.offset + 1;
        check(check_entries(&archive, invalid, report).state == EntryCheck::failed, "Read failure reported success.");
        auto all = check_entries(&archive, copy.begin(), report);
        check(all.state == EntryCheck::passed && all.checked == 3, "Did not check the full archive.");
        auto single = read_page(archive, copy.begin(), {}, 1);
        check(single.rows.size() == 1 && single.more, "First page missing.");
        Filter range{{}, to_wide(ascii("2024-12-31")), to_wide(ascii("2024-12-31"))};
        auto first = read_page(archive, copy.begin(), range);
        check(range.valid() && first.rows.size() == 1 && !first.more, "Display offset or inclusive date ignored.");
        range.since = to_wide(ascii("2025-01-01"));
        check(!range.valid(), "Accepted a reversed interval.");
        range.until = to_wide(ascii("2025-02-29"));
        check(!range.valid(), "Accepted invalid calendar date.");
        range.until.clear();
        check(read_page(archive, copy.begin(), range).rows.size() == 2, "Open-ended range wrong.");
        range.title = to_wide(ascii("wALk"));
        auto both = read_page(archive, copy.begin(), range);
        check(both.rows.size() == (modern ? 1u : 0u), "Title/date intersection incorrect.");
        range.since.clear();
        auto filtered = read_page(archive, copy.begin(), range, 1);
        if (modern) {
            auto last = read_page(archive, filtered.next, range, 1);
            check(filtered.more && last.rows.size() == 1 && !last.more && last.rows[0].start.entries == 2,
                  "Filtered paging skipped or repeated a match.");
        }
        range = {};
        check(!range.active() && read_page(archive, copy.begin(), range).rows.size() == 3, "Reset failed.");
    }
    auto at = source.begin();
    check(session.read(at).has_value() && files(db) == before && files(dir) == original && files(backup.path) == copied,
          "Read-only inspection changed files, local records, or source session.");
}
void outcomes() {
    using namespace gui;
    struct Output {
        int fail, writes = 0;
        void seek(uint64_t) { if (fail == 1) throw Error("seek"); }
        void write(View) { ++writes; if (fail == 2) throw Error("write"); }
        void flush() { if (fail == 3) throw Error("flush"); }
    };
    for (int fail : {1, 2, 3}) {
        Output stream{fail};
        bool uncertain = false;
        auto seal = [&]{ durable_append(stream, 99, ascii("bytes"), uncertain); };
        rejects<Error>(seal, "Missed write failure.");
        check(uncertain == (fail != 1) && draft_status(true, uncertain, false) ==
              (fail == 1 ? Text::draft : Text::uncertain), "Draft outcome is misleading.");
        if (uncertain) {
            stream.fail = 0;
            rejects<Error>(seal, "Uncertain commit automatically retried.");
            check(stream.writes == 1, "Duplicated uncertain commit.");
        }
    }
    check(draft_status(false, false, true) == Text::sealed && draft_status(false, false, false) == Text::empty_draft,
          "Empty editor was confused with a confirmed commit.");
    const auto code = confirmation_code();
    check(code_matches(code, code) && code_matches(L"01234567", L"01234567") &&
          !code_matches(code, code + L"0") && !code_matches(code, code.substr(1)) &&
          !code_matches(L"1234567x", L"1234567x"), "Confirmation code validation failed.");
    check(recycle_confirmed(S_OK, true, true) && !recycle_confirmed(S_FALSE, true, true) &&
          !recycle_confirmed(E_ACCESSDENIED, true, true) && !recycle_confirmed(E_ABORT, false, true) &&
          !recycle_confirmed(S_OK, false, true) && !recycle_confirmed(S_OK, true, false),
          "Ambiguous recycle outcome authorized cleanup.");
    for (auto language : {Language::english, Language::chinese}) {
        set_language(language);
        for (auto history : {History::no_baseline, History::matched, History::extended, History::unavailable,
                             History::identity, History::fork, History::rollback, History::replaced, History::unchecked}) {
            Report r;
            r.paired = true;
            r.history = history;
            r.prefix.count = 4;
            const auto message = verification_text(r, {}, true);
            check(message.find(label(history)) != message.npos && message.find(tr(Text::locked_check)) != message.npos &&
                  message.find(tr(Text::files_passed)) != message.npos, "Missing verification result.");
            const auto failure = verification_text(r, {EntryCheck::failed, 2}, false);
            check(failure.find(L"2 / 4") != failure.npos && failure.find(tr(Text::all_checked)) == failure.npos,
                  "Partial check reported full coverage.");
        }
    }
    set_language(Language::english);
}
}
void v21_tests(const Path& root) {
    outcomes();
    locations(root / L"locations-v1", false);
    locations(root / L"locations-v2", true);
    read_only_and_filters(root / L"reading-v1", false);
    read_only_and_filters(root / L"reading-v2", true);
    std::cout << "[pass] locations, cleanup retries, seal outcomes, verification, backup and filters\n";
}
} // namespace ej::test
