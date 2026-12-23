#include "test.hpp"
#include "../src/util/utf.hpp"
namespace ej::test {
namespace {
Fixed<32> sha256(View source) {
    Fixed<32> hash{};
    crypto_hash_sha256(hash.data(), source.data(), source.size());
    return hash;
}
void validate_chain_cases(const Path& dir, const Bytes& valid) {
    auto file = dir / L"journal.dat";
    const auto first = size_t(header_size);
    const auto second = first + record_size(View(valid).subspan(first));
    const auto third = second + record_size(View(valid).subspan(second));
    auto verify = [&](Bytes damaged, Integrity expected, uint64_t count) {
        overwrite_fixture(file, damaged);
        Journal j(dir, dir.parent_path() / L"test-history");
        auto result = j.verify();
        check(result.status == expected && result.prefix.count == count, "Wrong verification classification.");
        if (expected != Integrity::valid) {
            rejects<FormatError>([&]{ j.append(ascii("fixture"), sample_time); }, "Appended after corruption.");
            check(equal(snapshot(file), damaged), "Rejected append altered the file.");
        }
    };
    auto broken = valid; broken[second+prefix_size] ^= 1;
    verify(broken, Integrity::hash, 1);
    broken = valid; broken[second+12] ^= 1;
    verify(broken, Integrity::link, 1);
    broken = valid; broken.erase(broken.begin()+second, broken.begin()+third);
    verify(broken, Integrity::link, 1);
    broken = valid; std::rotate(broken.begin()+second, broken.begin()+third, broken.end());
    verify(broken, Integrity::link, 1);
    broken = valid; broken.resize(third+3);
    verify(broken, Integrity::truncated, 2);
    broken = valid; broken.pop_back();
    verify(broken, Integrity::truncated, 2);
    broken = valid; broken.resize(third);
    verify(broken, Integrity::valid, 2); // Whole suffix removal needs an independent checkpoint.
    broken = valid; std::fill(broken.begin()+third+8, broken.begin()+third+12, 0xff);
    verify(broken, Integrity::malformed, 2);
    broken = valid; broken[0] ^= 1;
    verify(broken, Integrity::header, 0);
    verify(Bytes(5), Integrity::truncated, 0);
    overwrite_fixture(file, valid);
}
}
void journal_tests(const Path& root) {
    auto dir = root / L"journal";
    auto dat = dir / L"journal.dat";
    auto keys = dir / L"keys.dat";
    auto a = ascii("test password A"), b = ascii("test password B");
    Journal::create_v1(dir, a);
    rejects<FormatError>([&]{ Journal::create_v1(dir,b); }, "Existing journal overwritten.");
    Bytes valid;
    {
        Journal j(dir, dir.parent_path() / L"test-history");
        rejects<Error>([&]{ Journal duplicate(dir, root / L"test-history"); }, "Allowed two writer sessions.");
        check(j.verify().status == Integrity::valid && j.verify().prefix.count == 0, "Empty journal rejected.");
        for (auto msg : {"first synthetic entry", "second synthetic entry", "third synthetic entry"})
            j.append(ascii(msg), sample_time);
        check(j.verify().prefix.count == 3 && j.verify().status == Integrity::valid, "Valid chain rejected.");
        valid = snapshot(dat);
        auto original = load_keys(keys);
        {
            auto archive = j.unlock(a);
            rejects<Authentication>([&]{ archive.change_password(b,b); }, "Wrong current password accepted.");
            archive.change_password(a,b);
        }
        auto after = snapshot(dat);
        check(sha256(valid) == sha256(after) && valid == after, "Password change modified journal.dat.");
        auto replacement = load_keys(keys);
        check(replacement.pub == original.pub && replacement.private_nonce == original.private_nonce &&
              replacement.private_box == original.private_box, "Private key material changed.");
        check(replacement.kdf.salt != original.kdf.salt && replacement.master_nonce != original.master_nonce,
              "Password change reused salt or nonce.");
        rejects<Authentication>([&]{ j.unlock(a); }, "Old password still unlocks current keys.");
        auto archive = j.unlock(b);
        Cursor at;
        for (auto msg : {"first synthetic entry", "second synthetic entry", "third synthetic entry"}) {
            auto entry = archive.read(at);
            check(entry && equal(entry->text(), ascii(msg)), "Historical entry unreadable after rewrap.");
        }
        check(!archive.read(at), "Expected end of archive.");

        // Deny DELETE sharing to force the final replace to fail after flushing the new file.
        {
            File busy(keys, GENERIC_READ, FILE_SHARE_READ, OPEN_EXISTING);
            rejects<Error>([&]{ archive.change_password(b,a); }, "Expected key sharing conflict.");
        }
        check(equal(encode_keys(load_keys(keys)), encode_keys(replacement)), "Failed replace destroyed old keys.");
        unlock_private(load_keys(keys), b);
        bool validated_candidate = false;
        for (auto& item : std::filesystem::directory_iterator(dir)) {
            if (item.path().filename().wstring().starts_with(L"keys.pending-")) {
                unlock_private(load_keys(item.path()), a);
                validated_candidate = true;
            }
        }
        check(validated_candidate, "No verified recovery candidate after replace failure.");
    }
    validate_chain_cases(dir, valid);
    auto good_keys = snapshot(keys);
    auto foreign = generate_keys(a);
    overwrite_fixture(keys, encode_keys(foreign));
    {
        Journal j(dir, dir.parent_path() / L"test-history");
        const auto unpaired = j.verify();
        check(unpaired.status == Integrity::valid && !unpaired.paired && unpaired.history == History::unchecked,
              "A public-only scan must not claim that the files match.");
        rejects<FormatError>([&]{ j.append(ascii("fixture"),sample_time); }, "Mismatched key file accepted.");
        check(valid == snapshot(dat), "Mismatched append changed data.");
    }
    overwrite_fixture(keys, good_keys);
}
void produce_interop(const Path& dir) {
    Journal::create_v1(dir, ascii("cross-architecture test fixture"));
    Journal j(dir, dir.parent_path() / L"test-history");
    auto text = from_wide(L"架构互读\U0001F4D6");
    j.append(text.view(), sample_time);
}
void consume_interop(const Path& dir) {
    Journal j(dir, dir.parent_path() / L"test-history");
    auto report = j.verify();
    check(report.status == Integrity::valid && report.prefix.count == 1, "Cross-target verify failed.");
    auto a = j.unlock(ascii("cross-architecture test fixture"));
    Cursor c;
    auto e = a.read(c);
    auto text = from_wide(L"架构互读\U0001F4D6");
    check(e && equal(e->text(), text.view()) && e->stamp().utc == sample_time.utc &&
          e->stamp().offset_minutes == sample_time.offset_minutes && !a.read(c), "Cross-target decrypt failed.");
}
} // namespace ej::test
