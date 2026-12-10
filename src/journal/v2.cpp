#include "v2.hpp"

namespace ej::v2 {
namespace {
constexpr size_t kdf_size = 32, reader_envelope_size = 136, writer_envelope_size = 104;
constexpr size_t policy_size = 8 + 32 + writer_envelope_size, provenance_size = 76;
constexpr size_t genesis_size = frame_prefix_size + policy_size + provenance_size + trailer_size;
static_assert(policy_record_size == frame_prefix_size + policy_size + trailer_size);
constexpr uint32_t read_role = 1, write_role = 2;
using Signature = Fixed<signature_size>;
static_assert(crypto_sign_PUBLICKEYBYTES == 32 && crypto_sign_SEEDBYTES == 32 &&
              crypto_sign_BYTES == signature_size && crypto_kdf_KEYBYTES == 32);

bool empty(View bytes) { return sodium_is_zero(bytes.data(), bytes.size()) == 1; }
bool valid_signer(const PublicKey& key) { return crypto_core_ed25519_is_valid_point(key.data()) == 1; }
uint32_t mode(const PublicKey& key) { return key == PublicKey{} ? 0 : 1; }

Secret signing_key(View seed, PublicKey& pub) {
    require(seed.size() == 32, "Invalid private key length.");
    Secret key(crypto_sign_SECRETKEYBYTES);
    if (crypto_sign_seed_keypair(pub.data(), key.data(), seed.data())) throw Error("Key generation failed.");
    return key;
}
PublicKey signing_public(View seed) {
    PublicKey pub{};
    signing_key(seed, pub);
    return pub;
}
Bytes bound(std::string_view domain, const Header& header, View bytes) {
    Bytes out(domain.size() + header_size + bytes.size());
    Writer w(out);
    w.literal(domain); w.put(encode_header(header, FileKind::data)); w.put(bytes); w.end();
    return out;
}
void write_kdf(Writer& w, const Kdf& kdf) {
    w.u64(kdf.ops); w.u64(kdf.memory); w.put(kdf.salt);
}
Kdf read_kdf(View bytes) {
    Reader r(bytes.first(kdf_size));
    Kdf kdf{r.u64(), r.u64(), r.fixed<16>()};
    r.end();
    validate(kdf);
    return kdf;
}
Secret envelope_key(View password, const Kdf& kdf, uint32_t role) {
    auto master = derive(password, kdf);
    Secret key(32);
    if (crypto_kdf_derive_from_key(key.data(), key.size(), role, "SJ2PWKEY", master.data()))
        throw Error("Key derivation failed.");
    return key;
}
Bytes envelope_ad(const Header& header, uint32_t role, uint64_t epoch, const PublicKey& pub, View kdf) {
    Fixed<44 + kdf_size> bytes{};
    Writer w(bytes);
    w.u32(role); w.u64(epoch); w.put(pub); w.put(kdf); w.end();
    return bound("SJ2/WRAP", header, bytes);
}
Bytes wrap(const Header& header, uint32_t role, uint64_t epoch, const PublicKey& pub, View password, View secret) {
    Kdf kdf;
    kdf.salt = random_array<16>();
    auto nonce = random_array<24>();
    auto key = envelope_key(password, kdf, role);
    Bytes out(kdf_size + nonce.size() + secret.size() + tag_size);
    Writer w(out);
    write_kdf(w, kdf);
    auto cipher = encrypt(key.view(), nonce, secret, envelope_ad(header, role, epoch, pub, View(out).first(kdf_size)));
    w.put(nonce); w.put(cipher); w.end();
    return out;
}
Secret unwrap(const Header& header, uint32_t role, uint64_t epoch, const PublicKey& pub, View password, View envelope) {
    const auto kdf = read_kdf(envelope);
    Reader r(envelope.subspan(kdf_size));
    auto nonce = r.fixed<24>();
    auto key = envelope_key(password, kdf, role);
    return decrypt(key.view(), nonce, envelope.subspan(kdf_size + nonce.size()),
                   envelope_ad(header, role, epoch, pub, envelope.first(kdf_size)));
}
View read_envelope(View keys, const Header& header) {
    require(keys.size() == key_file_size, "Unexpected file length.");
    require(decode_header(keys.first(header_size), FileKind::keys) == header, "Journal and keys do not match.");
    require(equal(keys.last(32), digest(keys.first(keys.size() - 32))), "Key file checksum mismatch.");
    auto envelope = keys.subspan(header_size, reader_envelope_size);
    read_kdf(envelope);
    return envelope;
}
void write_prefix(Writer& w, Kind kind, size_t size, const Cursor& before, uint64_t epoch) {
    w.literal("SJRF"); w.u32(2); w.u32(static_cast<uint32_t>(size)); w.u32(static_cast<uint32_t>(kind));
    w.u64(checked_add(before.count, 1)); w.u64(epoch); w.put(before.head);
}
void finish_frame(const Header& header, Bytes& frame, Writer& w, View seed) {
    Signature signature{};
    if (!seed.empty()) {
        PublicKey pub{};
        auto key = signing_key(seed, pub);
        auto message = bound("SJ2/SIGN", header, View(frame).first(frame.size() - trailer_size));
        if (crypto_sign_detached(signature.data(), nullptr, message.data(), message.size(), key.data()))
            throw Error("Signing failed.");
    }
    w.put(signature); w.put(digest(View(frame).first(frame.size() - 32))); w.end();
}
Bytes policy_frame(const Header& header, const Cursor& before, Kind kind, View owner_seed,
                   View password, const Provenance& source) {
    const auto epoch = kind == Kind::genesis ? 0 : checked_add(before.epoch, 1);
    Bytes envelope(writer_envelope_size);
    PublicKey pub{};
    if (!password.empty()) {
        auto seed = random_key();
        pub = signing_public(seed.view());
        envelope = wrap(header, write_role, epoch, pub, password, seed.view());
    }
    Bytes frame(kind == Kind::genesis ? genesis_size : policy_record_size);
    Writer w(frame);
    write_prefix(w, kind, frame.size(), before, epoch);
    w.u32(mode(before.writer)); w.u32(mode(pub)); w.put(pub); w.put(envelope);
    if (kind == Kind::genesis) {
        w.u32(source.version); w.u64(source.count); w.put(source.identity); w.put(source.head);
    }
    finish_frame(header, frame, w, owner_seed);
    return frame;
}
Bytes seal_entry(const Header& header, const Cursor& at, Kind kind, Stamp stamp,
                 View text, View title, View seed) {
    WipeOnExit wipe(stamp);
    auto plain = encode_payload_v2(stamp, text, title);
    auto dek = random_key();
    auto wrapped = seal(header.reader, dek.view());
    auto nonce = random_array<24>();
    const auto cipher_size = plain.size() + tag_size;
    Bytes frame(frame_prefix_size + entry_prefix_size + cipher_size + trailer_size);
    Writer w(frame);
    write_prefix(w, kind, frame.size(), at, at.epoch);
    w.put(wrapped); w.put(nonce); w.u32(static_cast<uint32_t>(cipher_size));
    w.put(encrypt(dek.view(), nonce, plain.view(),
                  bound("SJ2/DATA", header, View(frame).first(frame_prefix_size + entry_prefix_size))));
    plain.clear();
    dek.clear();
    finish_frame(header, frame, w, seed);
    return frame;
}
}

Cursor begin() { return Cursor{header_size}; }
Bytes encode_header(const Header& header, FileKind kind) {
    Bytes bytes(header_size);
    Writer w(bytes);
    w.literal("SJAF"); w.u32(2); w.u32(static_cast<uint32_t>(kind)); w.u32(header_size);
    w.u32(1); w.u32(0); w.put(header.id); w.put(header.reader); w.put(header.owner); w.u64(0); w.end();
    return bytes;
}
Header decode_header(View bytes, FileKind kind) {
    require(detect_protocol(bytes, kind) == Protocol::v2, "Journal and keys do not match.");
    Reader r(bytes.subspan(8));
    require(r.u32() == static_cast<uint32_t>(kind) && r.u32() == header_size, "Invalid v2 file header.");
    if (r.u32() != 1) throw Unsupported("Unsupported journal version or algorithm.");
    require(r.u32() == 0, "Invalid v2 file header.");
    Header h{r.fixed<32>(), r.fixed<32>(), r.fixed<32>()};
    require(r.u64() == 0 && h.id != Hash{} && h.reader != PublicKey{} && valid_signer(h.owner),
            "Invalid v2 file header.");
    r.end();
    return h;
}
Hash identity(const Header& header) { return digest(encode_header(header, FileKind::data)); }
NewArchive generate() {
    NewArchive result{{random_array<32>(), {}, {}}, {Secret(64)}};
    if (crypto_box_keypair(result.header.reader.data(), result.owner.secrets.data()))
        throw Error("Key generation failed.");
    randombytes_buf(result.owner.secrets.data() + 32, 32);
    result.header.owner = signing_public(result.owner.signing_seed());
    return result;
}
Bytes encode_keys(const Header& header, const Owner& owner, View password) {
    Bytes bytes(key_file_size);
    Writer w(bytes);
    w.put(encode_header(header, FileKind::keys));
    w.put(wrap(header, read_role, 0, header.owner, password, owner.secrets.view()));
    w.put(digest(View(bytes).first(key_file_size - 32))); w.end();
    return bytes;
}
Owner unlock(View keys, const Header& header, View password) {
    Owner owner{unwrap(header, read_role, 0, header.owner, password, read_envelope(keys, header))};
    PublicKey reader{};
    if (crypto_scalarmult_base(reader.data(), owner.reader().data()) || reader != header.reader ||
        signing_public(owner.signing_seed()) != header.owner) throw Authentication();
    return owner;
}
void match_keys(View keys, const Header& header) { read_envelope(keys, header); }
Bytes genesis(const Header& header, View owner_seed, View write_password, const Provenance& source) {
    return policy_frame(header, begin(), Kind::genesis, owner_seed, write_password, source);
}
Bytes change_policy(const Header& header, const Cursor& at, View owner_seed, View password) {
    return policy_frame(header, at, Kind::policy, owner_seed, password, {});
}
Secret unlock_writer(const Header& header, const Cursor& at, View record, View password) {
    if (password.empty()) throw Authentication();
    require(at.writer != PublicKey{} && (record.size() == genesis_size || record.size() == policy_record_size),
            "Invalid security policy.");
    auto envelope = record.subspan(frame_prefix_size + 40, writer_envelope_size);
    auto seed = unwrap(header, write_role, at.epoch, at.writer, password, envelope);
    if (signing_public(seed.view()) != at.writer) throw Authentication();
    return seed;
}
void distinct_passwords(View read, View write) {
    require(write.empty() || read.size() != write.size() || sodium_memcmp(read.data(), write.data(), read.size()) != 0,
            "Reading and writing passwords must differ.");
}
Bytes make_entry(const Header& header, const Cursor& at, Stamp stamp, View text, View title, View seed) {
    WipeOnExit wipe(stamp);
    return seal_entry(header, at, Kind::entry, stamp, text, title, seed);
}
Bytes make_import(const Header& header, const Cursor& at, const Entry& entry, View owner_seed) {
    return seal_entry(header, at, Kind::imported, entry.stamp(), entry.text(), entry.title(), owner_seed);
}
uint32_t record_size(View first) {
    Reader r(first);
    r.literal("SJRF");
    if (r.u32() != 2) throw Unsupported("Unsupported block version.");
    const auto size = r.u32();
    require(size >= policy_record_size && size <= max_record, "Invalid record length.");
    return size;
}
Frame parse(const Header& header, const Cursor& before, View record) {
    require(record.size() == record_size(record), "Record length mismatch.");
    Reader r(record.subspan(12));
    const auto kind = static_cast<Kind>(r.u32());
    const auto sequence = r.u64(), epoch = r.u64();
    require(sequence == checked_add(before.count, 1), "Invalid record sequence.");
    if (!equal(r.take(32), before.head)) throw LinkError("Broken previous hash.");
    const auto content = r.take(record.size() - frame_prefix_size - trailer_size);
    const auto signature = r.take(signature_size);
    const auto head = r.fixed<32>();
    r.end();
    if (head != digest(record.first(record.size() - 32))) throw HashError("Block hash mismatch.");

    Cursor next = before;
    next.offset = checked_add(before.offset, record.size());
    next.count = sequence;
    next.head = head;
    EntryOrigin origin = EntryOrigin::open;
    PublicKey signer{};
    View prefix;
    switch (kind) {
    case Kind::genesis:
    case Kind::policy: {
        const bool initial = kind == Kind::genesis;
        require(initial ? before == begin() && epoch == 0 && record.size() == genesis_size :
                          before.count && !before.imports_remaining &&
                          epoch == checked_add(before.epoch, 1) && record.size() == policy_record_size,
                "Invalid security policy.");
        Reader p(content);
        const auto old = p.u32(), current = p.u32();
        const auto writer = p.fixed<32>();
        const auto envelope = p.take(writer_envelope_size);
        require(old == mode(before.writer) && current == mode(writer) &&
                (initial || writer != before.writer), "Invalid security policy.");
        if (current) {
            require(valid_signer(writer) && writer != header.owner, "Invalid security policy.");
            read_kdf(envelope);
        } else require(empty(envelope), "Invalid security policy.");
        if (initial) {
            const auto version = p.u32();
            next.imports_remaining = p.u64();
            const auto source = p.fixed<32>(), source_head = p.fixed<32>();
            require((version == 0 && !next.imports_remaining && source == Hash{} && source_head == Hash{}) ||
                    (version == 1 && source != Hash{} && (next.imports_remaining != 0) == (source_head != Hash{})),
                    "Invalid migration provenance.");
        }
        p.end();
        next.epoch = epoch;
        next.policy_offset = before.offset;
        next.writer = writer;
        signer = header.owner;
        break;
    }
    case Kind::entry:
    case Kind::imported: {
        require(before.count && epoch == before.epoch &&
                (kind == Kind::imported) == (before.imports_remaining != 0), "Invalid security policy.");
        require(record.size() >= min_entry, "Invalid record length.");
        Reader p(content.subspan(wrapped_size + 24));
        require(p.u32() == content.size() - entry_prefix_size, "Invalid ciphertext length.");
        prefix = record.first(frame_prefix_size + entry_prefix_size);
        next.entries = checked_add(before.entries, 1);
        if (kind == Kind::imported) {
            --next.imports_remaining;
            signer = header.owner;
            origin = EntryOrigin::migrated;
        } else {
            signer = before.writer;
            if (signer != PublicKey{}) origin = EntryOrigin::signed_entry;
        }
        break;
    }
    default: throw Unsupported("Unsupported v2 record type.");
    }
    if (signer == PublicKey{}) {
        if (!empty(signature)) throw SignatureError("Invalid record signature.");
    } else {
        auto message = bound("SJ2/SIGN", header, record.first(record.size() - trailer_size));
        if (crypto_sign_verify_detached(signature.data(), message.data(), message.size(), signer.data()))
            throw SignatureError("Invalid record signature.");
    }
    return {kind, origin, content, prefix, next};
}
Entry open_entry(const Header& header, View private_key, const Frame& frame) {
    require(frame.kind == Kind::entry || frame.kind == Kind::imported, "Missing entry.");
    Reader r(frame.content);
    auto wrapped = r.fixed<wrapped_size>();
    auto nonce = r.fixed<24>();
    auto cipher = r.take(r.u32());
    r.end();
    auto dek = unseal(header.reader, private_key, wrapped);
    Entry entry{decrypt(dek.view(), nonce, cipher, bound("SJ2/DATA", header, frame.associated_prefix)), frame.origin};
    dek.clear();
    validate_payload_v2(entry.payload.view());
    return entry;
}
} // namespace ej::v2
