#include "test.hpp"
#include "../src/util/utf.hpp"
namespace ej::test {
void serialization_tests() {
    Fixed<16> bytes{};
    Writer w(bytes); w.u32(0x01020304); w.u64(0xfedcba9876543210ULL); w.i32(-420); w.end();
    const Fixed<16> golden{4,3,2,1,0x10,0x32,0x54,0x76,0x98,0xba,0xdc,0xfe,0x5c,0xfe,0xff,0xff};
    check(equal(golden, bytes), "Incorrect little-endian encoding.");
    Reader r(bytes);
    check(r.u32() == 0x01020304 && r.u64() == 0xfedcba9876543210ULL && r.i32() == -420, "Integer round trip.");
    r.end();
    rejects<Truncated>([&]{ r.u32(); }, "Short field accepted.");
    rejects<FormatError>([&]{ w.u64(1); }, "Output overflow accepted.");
    rejects<FormatError>([]{ checked_add(UINT64_MAX, 1); }, "Offset wrapped.");
    check(checked_add(UINT64_MAX-1,1) == UINT64_MAX, "Largest valid offset rejected.");

    auto header = file_header(PublicKey{});
    check(header.size() == 52 && equal(file_header(parse_header(header)), header), "Header round trip.");
    for (auto at : {0,4,8,12,16}) {
        auto bad = header; bad[at] ^= 3;
        rejects<FormatError>([&]{ parse_header(bad); }, "Invalid magic, version or suite accepted.");
    }
    // Protocol vector independently derived with Python hashlib.blake2b(digest_size=32).
    Bytes record(229, 0);
    Writer record_writer(record);
    record_writer.literal("EJB1"); record_writer.u32(1); record_writer.u32(229); record_writer.put(Hash{});
    record_writer.u32(80); record_writer.put(Wrapped{}); record_writer.put(Nonce{});
    record_writer.u32(41); record_writer.put(Fixed<41>{});
    Hash expected{};
    const char hex[] = "e980063d8b828cc6fac3ec8d3cb8245fe4bb75b39f42d7fc0b7230fd195cc74a";
    check(sodium_hex2bin(expected.data(), expected.size(), hex, sizeof(hex)-1, nullptr, nullptr, nullptr)==0,
          "Invalid test vector.");
    record_writer.put(expected); record_writer.end();
    check(equal(parse_block(record, Hash{}).hash, expected), "Canonical block vector failed.");
    for (auto at : {0,4,8,44,152}) {
        auto bad = record; bad[at] ^= 0x80;
        rejects<FormatError>([&]{ parse_block(bad, Hash{}); }, "Malformed block field accepted.");
    }
    Bytes short_header(11);
    rejects<Truncated>([&]{ record_size(short_header); }, "Truncated framing accepted.");
    auto oversized = record;
    std::fill(oversized.begin()+8, oversized.begin()+12, 0xff);
    rejects<FormatError>([&]{ record_size(oversized); }, "Oversized record accepted.");

    KeyFile k{};
    check(equal(encode_keys(decode_keys(encode_keys(k))), encode_keys(k)), "Key format round trip.");
    auto wire = encode_keys(k);
    for (auto field : {0,4,8,12,16,20,56,64,88,263}) {
        auto bad = wire; bad[field] ^= 0x80;
        rejects<FormatError>([&]{ decode_keys(bad); }, "Corrupt key file accepted.");
    }
    auto huge = wire;
    std::fill(huge.begin()+64, huge.begin()+72, 0xff);
    auto hash = digest(View(huge).first(232));
    std::copy(hash.begin(), hash.end(), huge.end()-32);
    rejects<FormatError>([&]{ decode_keys(huge); }, "Unbounded KDF memory accepted.");
    rejects<FormatError>([&]{ decode_keys(View(wire).first(231)); }, "Partial key file accepted.");
    auto trailing = wire; trailing.push_back(0);
    rejects<FormatError>([&]{ decode_keys(trailing); }, "Trailing key bytes accepted.");

    auto utf8 = from_wide(L"雪\U0001F4D6");
    auto wide = to_wide(utf8.view());
    check(std::wstring_view(wide_data(wide)) == L"雪\U0001F4D6", "Unicode round trip.");
    rejects<FormatError>([]{ validate_text(Fixed<2>{0xc0,0x80}); }, "Overlong UTF-8 accepted.");
    rejects<FormatError>([]{ validate_text(Fixed<2>{65,0}); }, "Embedded NUL accepted.");
}
} // namespace ej::test
