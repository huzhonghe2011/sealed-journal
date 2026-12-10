#include "crypto.hpp"

namespace ej {
static_assert(crypto_box_PUBLICKEYBYTES == 32 && crypto_box_SECRETKEYBYTES == 32);
static_assert(crypto_box_SEALBYTES + 32 == wrapped_size);
static_assert(crypto_aead_xchacha20poly1305_ietf_KEYBYTES == 32 &&
              crypto_aead_xchacha20poly1305_ietf_NPUBBYTES == 24 &&
              crypto_aead_xchacha20poly1305_ietf_ABYTES == tag_size);
static_assert(crypto_pwhash_SALTBYTES == 16);

void validate(const Kdf& p) {
    require(p.ops >= 3 && p.ops <= 6 && p.memory >= (64ull << 20) &&
            p.memory <= (256ull << 20) && p.memory % 1024 == 0, "Unsupported KDF cost.");
}
Secret derive(View password, const Kdf& p) {
    validate(p);
    require(!password.empty() && password.size() <= 4096, "Invalid password length.");
    Secret key(32);
    if (crypto_pwhash(key.data(), key.size(), reinterpret_cast<const char*>(password.data()),
                      password.size(), p.salt.data(), p.ops, static_cast<size_t>(p.memory),
                      crypto_pwhash_ALG_ARGON2ID13) != 0) throw Error("Argon2id allocation failed.");
    return key;
}
Secret random_key() {
    Secret key(32);
    randombytes_buf(key.data(), key.size());
    return key;
}
Hash digest(View bytes) {
    Hash hash{};
    if (crypto_generichash(hash.data(), hash.size(), bytes.data(), bytes.size(), nullptr, 0))
        throw Error("Hash failed.");
    return hash;
}
Bytes encrypt(View key, const Nonce& nonce, View plain, View ad) {
    require(key.size() == 32 && plain.size() <= max_text + max_title + 28u, "Invalid AEAD input.");
    Bytes cipher(plain.size() + tag_size);
    unsigned long long size{};
    if (crypto_aead_xchacha20poly1305_ietf_encrypt(cipher.data(), &size, plain.data(), plain.size(),
            ad.data(), ad.size(), nullptr, nonce.data(), key.data()) || size != cipher.size())
        throw Error("Encryption failed.");
    return cipher;
}
Secret decrypt(View key, const Nonce& nonce, View cipher, View ad) {
    require(key.size() == 32 && cipher.size() > tag_size &&
            cipher.size() <= max_text + max_title + 28u + tag_size, "Invalid AEAD input.");
    Secret plain(cipher.size() - tag_size);
    unsigned long long size{};
    if (crypto_aead_xchacha20poly1305_ietf_decrypt(plain.data(), &size, nullptr, cipher.data(),
            cipher.size(), ad.data(), ad.size(), nonce.data(), key.data()) || size != plain.size())
        throw Authentication();
    return plain;
}
Wrapped seal(const PublicKey& pub, View dek) {
    require(dek.size() == 32, "Invalid DEK length.");
    Wrapped box{};
    if (crypto_box_seal(box.data(), dek.data(), dek.size(), pub.data())) throw Error("Key wrapping failed.");
    return box;
}
Secret unseal(const PublicKey& pub, View private_key, const Wrapped& box) {
    require(private_key.size() == 32, "Invalid private key length.");
    Secret dek(32);
    if (crypto_box_seal_open(dek.data(), box.data(), box.size(), pub.data(), private_key.data()))
        throw Authentication();
    return dek;
}
} // namespace ej
