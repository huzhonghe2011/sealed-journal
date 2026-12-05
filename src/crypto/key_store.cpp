#include "key_store.hpp"
#include "../journal/serializer.hpp"

namespace ej {
namespace {
Bytes key_prefix(const KeyFile& k) {
    Bytes out(88);
    Writer w(out);
    w.literal("EJK1"); w.u32(1);
    w.u32(1); w.u32(0x13); w.u32(1); w.u32(1);
    w.put(k.pub); w.u64(k.kdf.ops); w.u64(k.kdf.memory); w.put(k.kdf.salt);
    w.end();
    return out;
}
Bytes private_ad(const PublicKey& pub) {
    Bytes ad(4 + 4 + 4 + 4 + pub.size());
    Writer w(ad);
    w.literal("EJPK"); w.u32(1); w.u32(1); w.u32(1); w.put(pub); w.end();
    return ad;
}
void wrap_master(KeyFile& k, View password, View master) {
    k.kdf = Kdf{};
    k.kdf.salt = random_array<16>();
    k.master_nonce = random_array<24>();
    auto kek = derive(password, k.kdf);
    auto cipher = encrypt(kek.view(), k.master_nonce, master, key_prefix(k));
    std::copy(cipher.begin(), cipher.end(), k.master_box.begin());
}
Secret unwrap_master(const KeyFile& k, View password) {
    auto kek = derive(password, k.kdf);
    return decrypt(kek.view(), k.master_nonce, k.master_box, key_prefix(k));
}
Secret private_from_master(const KeyFile& k, View master) {
    auto priv = decrypt(master, k.private_nonce, k.private_box, private_ad(k.pub));
    PublicKey calculated{};
    if (crypto_scalarmult_base(calculated.data(), priv.data()) || !equal(calculated, k.pub))
        throw Authentication();
    return priv;
}
}
Bytes encode_keys(const KeyFile& k) {
    Bytes bytes(key_file_size);
    Writer w(bytes);
    w.put(key_prefix(k)); w.put(k.master_nonce); w.put(k.master_box);
    w.put(k.private_nonce); w.put(k.private_box);
    w.put(digest(View(bytes).first(key_file_size - 32))); w.end();
    return bytes;
}
KeyFile decode_keys(View bytes) {
    Reader r(bytes);
    r.literal("EJK1");
    if (!(r.u32() == 1 && r.u32() == 1 && r.u32() == 0x13 &&
            r.u32() == 1 && r.u32() == 1)) throw Unsupported("Unsupported key format or algorithm.");
    KeyFile k;
    k.pub = r.fixed<32>(); k.kdf.ops = r.u64(); k.kdf.memory = r.u64();
    validate(k.kdf);
    k.kdf.salt = r.fixed<16>(); k.master_nonce = r.fixed<24>(); k.master_box = r.fixed<48>();
    k.private_nonce = r.fixed<24>(); k.private_box = r.fixed<48>();
    auto checksum = r.fixed<32>(); r.end();
    require(equal(checksum, digest(bytes.first(key_file_size - 32))), "Key file checksum mismatch.");
    return k;
}
KeyFile load_keys(const Path& path) { return decode_keys(read_fixed_file(path, key_file_size)); }
KeyFile generate_keys(View password) {
    KeyFile k;
    Secret priv(32);
    if (crypto_box_keypair(k.pub.data(), priv.data())) throw Error("Key generation failed.");
    auto master = random_key();
    k.private_nonce = random_array<24>();
    auto cipher = encrypt(master.view(), k.private_nonce, priv.view(), private_ad(k.pub));
    priv.clear();
    std::copy(cipher.begin(), cipher.end(), k.private_box.begin());
    wrap_master(k, password, master.view());
    return k;
}
Secret unlock_private(const KeyFile& k, View password) {
    auto master = unwrap_master(k, password);
    return private_from_master(k, master.view());
}
void change_keys(const Path& path, const PublicKey& expected, View old_password, View new_password) {
    auto k = load_keys(path);
    require(equal(expected, k.pub), "Journal and keys do not match.");
    auto master = unwrap_master(k, old_password);
    private_from_master(k, master.view()); // Validate the original pair before committing.
    wrap_master(k, new_password, master.view());
    const auto tmp = temporary_name(path.parent_path(), L"keys.pending-");
    write_new_file(tmp, encode_keys(k));
    try {
        auto checked = load_keys(tmp);
        auto recovered = unwrap_master(checked, new_password);
        if (sodium_memcmp(recovered.data(), master.data(), 32) != 0 ||
            !equal(encode_keys(checked), encode_keys(k))) throw Authentication();
        master.clear();
    } catch (...) {
        DeleteFileW(tmp.c_str());
        throw;
    }
    // Preserve a fully verified candidate on an ambiguous replacement failure.
    if (!ReplaceFileW(path.c_str(), tmp.c_str(), nullptr, 0, nullptr, nullptr))
        throw Error("Key replacement failed. Preserve keys.dat and keys.pending-* for recovery.");
}
} // namespace ej
