#include "migration.hpp"
#include "staging.hpp"

namespace ej {
namespace {
void step(const MigrationProgress& progress, MigrationPhase phase, uint64_t done = 0, uint64_t total = 0) {
    if (progress && !progress(phase, done, total)) throw MigrationCancelled();
}
void valid_source(const Report& report) {
    if (report.status == Integrity::unsupported) throw Unsupported("Unsupported journal version or algorithm.");
    require(report.status == Integrity::valid, "Migration source failed integrity verification.");
    if (!trusted_for_write(report.history)) throw Error("Migration source conflicts with local history or history is unavailable.");
}
bool below(const Path& location, const Path& directory) {
    for (auto current = location; current.has_relative_path(); current = current.parent_path()) {
        std::error_code ignored;
        if (std::filesystem::equivalent(current, directory, ignored)) return true;
    }
    return false;
}
}
const Migration::Route Migration::routes_[]{{Protocol::v1, Protocol::v2, v1_to_v2}};
std::vector<Protocol> Migration::targets(Protocol source) {
    std::vector<Protocol> versions;
    for (const auto& route : routes_)
        if (route.from == source && route.to > source) versions.push_back(route.to);
    return versions;
}
void Migration::run(Journal& source, Protocol target_version, const Path& target, View source_password,
                    View target_password, View target_write_password, const MigrationProgress& progress) {
    const auto version = source.protocol();
    for (const auto& route : routes_) {
        if (route.from == version && route.to == target_version && route.to > version) {
            route.run(source, target, source_password, target_password, target_write_password, progress);
            return;
        }
    }
    throw Unsupported("No supported upgrade path for those journal versions.");
}
void Migration::v1_to_v2(Journal& source, const Path& target, View old_password, View new_password,
                         View write_password, const MigrationProgress& progress) {
    step(progress, MigrationPhase::checking);
    require(!source.uncertain(), "Previous write outcome uncertain. Reopen and inspect the archive before retrying.");
    const auto absolute = long_path(target);
    require(!below(resolved_directory(absolute.parent_path()), source.directory()), "Choose a destination outside the source journal.");
    v2::distinct_passwords(new_password, write_password);

    // The original writer handle prevents changes to the log. Pin keys.dat too.
    File source_keys(source.directory() / L"keys.dat", GENERIC_READ, FILE_SHARE_READ, OPEN_EXISTING);
    const auto before = source.inspect(false);
    valid_source(before);
    auto archive = source.unlock(old_password, nullptr, false);

    Staging stage(target);
    auto fresh = v2::generate();
    const auto& header = fresh.header;
    const auto total = before.entries();
    const v2::Provenance provenance{1, total, digest(file_header(before.public_key)), before.prefix.head};
    const auto initial = v2::genesis(header, fresh.owner.signing_seed(), write_password, provenance);
    auto state = v2::parse(header, v2::begin(), initial).next;
    write_new_file(stage.temp() / L"keys.dat", v2::encode_keys(header, fresh.owner, new_password));
    {
        File file(stage.temp() / L"journal.dat", GENERIC_WRITE, 0, CREATE_NEW);
        file.write(v2::encode_header(header, FileKind::data));
        file.write(initial);
        Cursor at;
        step(progress, MigrationPhase::copying, 0, total);
        while (auto entry = archive.read(at)) {
            auto record = v2::make_import(header, state, *entry, fresh.owner.signing_seed());
            entry.reset();
            state = v2::parse(header, state, record).next;
            file.write(record);
            step(progress, MigrationPhase::copying, state.entries, total);
        }
        require(state.entries == total && state.imports_remaining == 0, "Migration verification found different journal entries.");
        file.flush();
    }
    fresh.owner.secrets.clear();
    step(progress, MigrationPhase::comparing, 0, total);
    {
        Journal result(stage.temp(), {}, true);
        Report verification;
        auto reread = result.unlock(new_password, &verification, false);
        require(verification.prefix == state, "Migration verification found different journal entries.");
        if (!write_password.empty()) result.writer_seed(header, verification, write_password);
        auto at = source.begin(), copied = result.begin();
        uint64_t compared = 0;
        while (auto original = archive.read(at)) {
            const auto converted = reread.read(copied);
            require(converted && converted->origin == EntryOrigin::migrated &&
                    equal(original->title(), converted->title()) && equal(original->text(), converted->text()),
                    "Migration verification found different journal entries.");
            auto a = original->stamp(), b = converted->stamp();
            WipeOnExit wipe_a(a), wipe_b(b);
            require(a.utc == b.utc && a.offset_minutes == b.offset_minutes, "Migration verification found different journal entries.");
            original.reset();
            step(progress, MigrationPhase::comparing, ++compared, total);
        }
        require(compared == total && !reread.read(copied), "Migration verification found different journal entries.");
    }
    step(progress, MigrationPhase::publishing);
    const auto current = source.inspect(false);
    valid_source(current);
    require(current.prefix == before.prefix && current.binding == before.binding,
            "Archive or local history changed. Review it again.");
    // The target's independent history is persisted before the same-volume rename.
    const Checkpoints checkpoint(source.checkpoints_, stage.target(), v2::identity(header), 2);
    checkpoint.store(state, true);
    stage.publish();
}
} // namespace ej
