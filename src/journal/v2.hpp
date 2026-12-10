#pragma once
#include "block.hpp"
#include "checkpoint.hpp"
#include "protocol.hpp"

namespace ej::v2 {
constexpr size_t header_size = 128, key_file_size = 296;
constexpr size_t policy_record_size = 304;
constexpr size_t frame_prefix_size = 64, signature_size = 64, trailer_size = 96;
constexpr size_t entry_prefix_size = wrapped_size + 24 + 4;
constexpr size_t min_entry = frame_prefix_size + entry_prefix_size + 29 + tag_size + trailer_size;
constexpr size_t max_record = min_entry - 1 + max_text + max_title;
struct SignatureError : FormatError { using FormatError::FormatError; };
enum class Kind : uint32_t { genesis = 1, policy = 2, entry = 3, imported = 4 };
enum class PolicyAction { enable, disable, change, reset };
struct Header {
    Hash id{};
    PublicKey reader{}, owner{};
    bool operator==(const Header&) const = default;
};
struct Provenance {
    uint32_t version{};
    uint64_t count{};
    Hash identity{}, head{};
};
struct Owner {
    Secret secrets; // X25519 private key followed by independent Ed25519 seed.
    View reader() const { return secrets.view().first(32); }
    View signing_seed() const { return secrets.view().subspan(32, 32); }
};
struct NewArchive {
    Header header;
    Owner owner;
};
struct Frame {
    Kind kind;
    EntryOrigin origin;
    View content, associated_prefix;
    Cursor next;
};

Cursor begin();
Bytes encode_header(const Header&, FileKind);
Header decode_header(View, FileKind);
Hash identity(const Header&);
NewArchive generate();
Bytes encode_keys(const Header&, const Owner&, View password);
Owner unlock(View keys, const Header&, View password);
void match_keys(View keys, const Header&);
Bytes genesis(const Header&, View owner_seed, View write_password, const Provenance& = {});
Bytes change_policy(const Header&, const Cursor&, View owner_seed, View new_write_password);
Secret unlock_writer(const Header&, const Cursor&, View policy_frame, View password);
void distinct_passwords(View read, View write);
Bytes make_entry(const Header&, const Cursor&, Stamp, View text, View title, View signing_seed = {});
Bytes make_import(const Header&, const Cursor&, const Entry&, View owner_seed);
uint32_t record_size(View);
Frame parse(const Header&, const Cursor&, View frame);
Entry open_entry(const Header&, View private_key, const Frame&);
} // namespace ej::v2
