#pragma once
#include "../util/secure_buffer.hpp"
namespace ej {
constexpr size_t tag_size = 16, wrapped_size = 80;
using Wrapped = Fixed<wrapped_size>;
struct Kdf { uint64_t ops = 3, memory = 64ull << 20; Fixed<16> salt{}; };
void validate(const Kdf&);
Secret derive(View password, const Kdf&);
template<size_t N> Fixed<N> random_array() {
    Fixed<N> a{};
    randombytes_buf(a.data(), a.size());
    return a;
}
Secret random_key();
Hash digest(View);
Bytes encrypt(View key, const Nonce&, View plain, View ad);
Secret decrypt(View key, const Nonce&, View cipher, View ad);
Wrapped seal(const PublicKey&, View dek);
Secret unseal(const PublicKey&, View private_key, const Wrapped&);
} // namespace ej
