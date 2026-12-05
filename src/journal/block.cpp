#include "block.hpp"
#include "../util/utf.hpp"
#include <cwchar>
#include <string>
namespace ej {
namespace {
Bytes entry_ad(const PublicKey& pub, View prefix) {
    auto ad = file_header(pub);
    ad.insert(ad.end(), prefix.begin(), prefix.end());
    return ad;
}
constexpr int64_t ticks_per_minute = 600000000;
uint64_t ticks(FILETIME t) { return (uint64_t(t.dwHighDateTime) << 32) | t.dwLowDateTime; }
SYSTEMTIME local_fields(Stamp s) {
    require(s.offset_minutes >= -1440 && s.offset_minutes <= 1440 && s.utc <= INT64_MAX,
            "Invalid entry timestamp.");
    int64_t delta = int64_t(s.offset_minutes) * ticks_per_minute;
    if ((delta < 0 && s.utc < static_cast<uint64_t>(-delta)) ||
        (delta > 0 && s.utc > static_cast<uint64_t>(INT64_MAX - delta))) throw FormatError("Invalid local time.");
    uint64_t value = static_cast<uint64_t>(static_cast<int64_t>(s.utc) + delta);
    FILETIME ft{static_cast<DWORD>(value), static_cast<DWORD>(value >> 32)};
    SYSTEMTIME local{};
    require(FileTimeToSystemTime(&ft, &local) != FALSE, "Invalid entry timestamp.");
    return local;
}
struct PayloadFields { Stamp stamp; View text; };
PayloadFields parse_payload(View v) {
    Reader r(v);
    require(r.u32() == 1, "Unsupported payload version.");
    Stamp stamp{r.u64(), r.i32()};
    local_fields(stamp);
    auto text = r.take(r.u32());
    validate_text(text);
    require(r.u32() == 0, "Unsupported payload extension.");
    r.end();
    return {stamp, text};
}
}
Stamp Entry::stamp() const { return parse_payload(payload.view()).stamp; }
View Entry::text() const { return parse_payload(payload.view()).text; }

Stamp current_stamp() {
    FILETIME now{}, local_as_utc{};
    GetSystemTimePreciseAsFileTime(&now);
    SYSTEMTIME utc{}, local{};
    if (!FileTimeToSystemTime(&now, &utc) || !SystemTimeToTzSpecificLocalTimeEx(nullptr, &utc, &local) ||
        !SystemTimeToFileTime(&local, &local_as_utc)) throw Error("Cannot determine local time.");
    FILETIME utc_ms{};
    if (!SystemTimeToFileTime(&utc, &utc_ms)) throw Error("Cannot determine UTC.");
    return {ticks(now), static_cast<int32_t>((static_cast<int64_t>(ticks(local_as_utc)) -
            static_cast<int64_t>(ticks(utc_ms))) / ticks_per_minute)};
}
std::wstring display_stamp(Stamp stamp) {
    const auto t = local_fields(stamp);
    wchar_t buf[64]{};
    const auto off = stamp.offset_minutes < 0 ? -stamp.offset_minutes : stamp.offset_minutes;
    std::swprintf(buf, 64, L"%04u-%02u-%02u %02u:%02u  UTC%c%02d:%02d",
            unsigned(t.wYear), unsigned(t.wMonth), unsigned(t.wDay), unsigned(t.wHour),
            unsigned(t.wMinute), stamp.offset_minutes < 0 ? L'-' : L'+', off / 60, off % 60);
    std::wstring result(buf);
    sodium_memzero(buf, sizeof buf);
    return result;
}
Bytes file_header(const PublicKey& pub) {
    Bytes out(header_size);
    Writer w(out);
    w.literal("EJD1"); w.u32(1); w.u32(1); w.u32(1); w.u32(1); w.put(pub); w.end();
    return out;
}
PublicKey parse_header(View bytes) {
    Reader r(bytes);
    r.literal("EJD1");
    require(r.u32() == 1 && r.u32() == 1 && r.u32() == 1 && r.u32() == 1,
            "Unsupported journal version or algorithm.");
    auto key = r.fixed<32>(); r.end();
    return key;
}
uint32_t record_size(View first12) {
    if (first12.size() < 12) throw Truncated("Truncated record header.");
    Reader r(first12);
    r.literal("EJB1"); require(r.u32() == 1, "Unsupported block version.");
    auto n = r.u32();
    require(n >= min_record && n <= max_record, "Invalid record length.");
    return n;
}
Bytes make_block(const PublicKey& pub, const Hash& previous, Stamp stamp, View text) {
    validate_text(text);
    local_fields(stamp);
    Secret payload(payload_overhead + text.size());
    Writer p(payload.out());
    p.u32(1); p.u64(stamp.utc); p.i32(stamp.offset_minutes); p.u32(static_cast<uint32_t>(text.size()));
    p.put(text); p.u32(0); p.end();
    auto dek = random_key();
    auto wrapped = seal(pub, dek.view());
    auto nonce = random_array<24>();
    auto cipher_size = static_cast<uint32_t>(payload.size() + tag_size);
    auto size = prefix_size + cipher_size + 32;
    Bytes record(size);
    Writer w(record);
    w.literal("EJB1"); w.u32(1); w.u32(size); w.put(previous);
    w.u32(wrapped_size); w.put(wrapped); w.put(nonce); w.u32(cipher_size);
    auto cipher = encrypt(dek.view(), nonce, payload.view(), entry_ad(pub, View(record).first(prefix_size)));
    dek.clear(); payload.clear();
    w.put(cipher); w.put(digest(View(record).first(size - 32))); w.end();
    return record;
}
Block parse_block(View record, const Hash& previous) {
    require(record.size() == record_size(record), "Record length mismatch.");
    Reader r(record.subspan(12));
    if (!equal(r.take(32), previous)) throw LinkError("Broken previous hash.");
    require(r.u32() == wrapped_size, "Invalid wrapped key length.");
    auto wrapped = r.fixed<wrapped_size>();
    auto nonce = r.fixed<24>();
    auto n = r.u32();
    require(n == record.size() - prefix_size - 32, "Invalid ciphertext length.");
    auto cipher = r.take(n);
    auto hash = r.fixed<32>(); r.end();
    if (!equal(hash, digest(record.first(record.size() - 32)))) throw HashError("Block hash mismatch.");
    return {wrapped, nonce, record.first(prefix_size), cipher, hash};
}
Entry open_entry(const PublicKey& pub, View private_key, const Block& block) {
    auto dek = unseal(pub, private_key, block.wrapped);
    Entry entry{decrypt(dek.view(), block.nonce, block.cipher, entry_ad(pub, block.prefix))};
    dek.clear();
    parse_payload(entry.payload.view());
    return entry;
}
} // namespace ej
