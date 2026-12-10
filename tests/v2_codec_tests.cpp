#include "test.hpp"
#include "../src/util/utf.hpp"

namespace ej::test {
namespace {
Bytes hex(std::string_view text) {
    Bytes bytes(text.size() / 2);
    check(sodium_hex2bin(bytes.data(), bytes.size(), text.data(), text.size(), nullptr, nullptr, nullptr) == 0,
          "Invalid v2 vector.");
    return bytes;
}
void rehash(Bytes& frame) {
    const auto hash = digest(View(frame).first(frame.size() - 32));
    std::copy(hash.begin(), hash.end(), frame.end() - 32);
}
void golden() {
    // Independent Python struct serialization, standard Ed25519 and hashlib.blake2b.
    const auto wire = hex("534a41460200000001000000800000000100000000000000"
                          "0102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f20"
                          "2122232425262728292a2b2c2d2e2f303132333435363738393a3b3c3d3e3f40"
                          "d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a"
                          "0000000000000000");
    const auto h = v2::decode_header(wire, FileKind::data);
    check(v2::encode_header(h, FileKind::data) == wire, "V2 canonical header mismatch.");
    const auto seed = hex("9d61b19deffd5a60ba844af492ec2cc44449c5697b326919703bac031cae7f60");
    const auto first = v2::genesis(h, seed, {});
    const auto expected = hex("8c5aeb3db5ac4536fbf0d50db1f4f621188ecd4aadb42779c7a628fd736e94a70e"
                              "e05d2592c33966794b8549cb329769e9c2856dbcb1dd21a8953f7e44c94b00"
                              "11b26e4373f2936fbf81bf3f2b7f4bd0a1220c0e8b5026cf1fc0e850f412ee82");
    check(first.size() == 380 && equal(View(first).last(v2::trailer_size), expected), "V2 signature/hash vector mismatch.");
    check(v2::parse(h, v2::begin(), first).next.count == 1, "V2 signed vector did not verify.");
    for (size_t field : {0, 12, 16, 20, 24, 56, 88, 120}) {
        auto bad = wire;
        bad[field] ^= 0x80;
        rejects<FormatError>([&] {
            const auto header = v2::decode_header(bad, FileKind::data);
            v2::parse(header, v2::begin(), first);
        }, "V2 header alteration accepted.");
    }
    auto unknown = wire;
    unknown[4] = 3;
    rejects<Unsupported>([&] { detect_protocol(unknown, FileKind::data); }, "Future version dispatched to v1.");
}
}
void v2_codec_tests() {
    golden();
    const auto password = ascii("codec read password");
    const auto writing = ascii("codec write password");
    auto fresh = v2::generate();
    const auto& h = fresh.header;
    auto keys = v2::encode_keys(h, fresh.owner, password);
    rejects<Authentication>([&] { v2::unlock(keys, h, writing); }, "Writer credential opened reader secrets.");
    auto first = v2::genesis(h, fresh.owner.signing_seed(), writing);
    auto at = v2::parse(h, v2::begin(), first).next;
    rejects<Authentication>([&] { v2::unlock_writer(h, at, first, password); }, "Reader credential opened writer key.");
    auto writer = v2::unlock_writer(h, at, first, writing);
    auto title = from_wide(L"English 标题 \U0001F4D6");
    auto text = ascii("encrypted synthetic body");
    auto frame = v2::make_entry(h, at, sample_time, text, title.view(), writer.view());
    auto parsed = v2::parse(h, at, frame);
    check(parsed.origin == EntryOrigin::signed_entry, "Signed entry was classified incorrectly.");
    auto entry = v2::open_entry(h, fresh.owner.reader(), parsed);
    check(equal(entry.title(), title.view()) && equal(entry.text(), text), "V2 entry did not round trip.");
    check(std::search(frame.begin(), frame.end(), title.view().begin(), title.view().end()) == frame.end(),
          "Title exposed in public bytes.");
    for (size_t field : {v2::frame_prefix_size, v2::frame_prefix_size + 80, v2::frame_prefix_size + 108}) {
        auto changed = frame; changed[field] ^= 1; rehash(changed);
        rejects<v2::SignatureError>([&] { v2::parse(h, at, changed); }, "Rehashed altered signed record accepted.");
    }
    auto changed = frame;
    std::fill(changed.end() - v2::trailer_size, changed.end() - 32, 0);
    rehash(changed);
    rejects<v2::SignatureError>([&] { v2::parse(h, at, changed); }, "Missing signature accepted.");
    changed = frame; changed[12] = 255; rehash(changed);
    rejects<Unsupported>([&] { v2::parse(h, at, changed); }, "Unknown record kind accepted.");
    changed = frame; changed[4] = 1; rehash(changed);
    rejects<Unsupported>([&] { v2::parse(h, at, changed); }, "Cross-protocol frame version accepted.");
    changed = first; changed[76] ^= 1; rehash(changed);
    rejects<FormatError>([&] { v2::parse(h, v2::begin(), changed); }, "Replacement signing public key accepted.");
    auto another = h;
    another.id[0] ^= 1;
    rejects<v2::SignatureError>([&] { v2::parse(another, at, frame); }, "Cross-archive replay accepted.");
    auto forged = v2::change_policy(h, at, writer.view(), {});
    rejects<v2::SignatureError>([&] { v2::parse(h, at, forged); }, "Writer authorized a policy downgrade.");

    const auto whitespace = from_wide(L" \u3000\u00a0");
    check(normalized_title(whitespace.view()).empty(), "Whitespace title was retained.");
    rejects<FormatError>([] { normalized_title(Bytes(max_title + 1, 'a')); }, "Oversized title accepted.");
    rejects<FormatError>([] { normalized_title(Fixed<3>{0xed, 0xa0, 0x80}); }, "Invalid Unicode title accepted.");
    rejects<FormatError>([] { normalized_title(ascii("two\nlines")); }, "Multiline title accepted.");
    Bytes largest_text(max_text, 'b'), largest_title(max_title, 'a');
    const auto largest = v2::make_entry(h, at, sample_time, largest_text, largest_title, writer.view());
    check(largest.size() == v2::max_record &&
          equal(v2::open_entry(h, fresh.owner.reader(), v2::parse(h, at, largest)).title(), largest_title),
          "Maximum v2 entry failed.");
    auto huge = largest;
    std::fill_n(huge.begin() + 8, 4, 0xff);
    rejects<FormatError>([&] { v2::record_size(huge); }, "Unbounded frame accepted.");
}
} // namespace ej::test
