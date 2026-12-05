#pragma once
#include "crypto.hpp"
#include "../util/file.hpp"

namespace ej {
struct KeyFile {
    PublicKey pub{};
    Kdf kdf;
    Nonce master_nonce{}, private_nonce{};
    Fixed<48> master_box{}, private_box{};
};
constexpr size_t key_file_size = 264;
Bytes encode_keys(const KeyFile&);
KeyFile decode_keys(View);
KeyFile load_keys(const Path& path);
KeyFile generate_keys(View password);
Secret unlock_private(const KeyFile&, View password);
// The caller holds the journal.dat writer handle for the whole transaction.
void change_keys(const Path& path, const PublicKey& expected, View old_password, View new_password);
} // namespace ej
