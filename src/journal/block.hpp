#pragma once
#include "../crypto/crypto.hpp"
#include "serializer.hpp"

namespace ej {
constexpr uint32_t header_size = 52, prefix_size = 156, payload_overhead = 24;
constexpr uint32_t min_record = prefix_size + payload_overhead + 1 + tag_size + 32;
constexpr uint32_t max_record = min_record - 1 + max_text;
struct LinkError : FormatError { using FormatError::FormatError; };
struct EntryAuthentication : FormatError { using FormatError::FormatError; };
struct HashError : FormatError { using FormatError::FormatError; };
struct Stamp { uint64_t utc; int32_t offset_minutes; }; // Windows FILETIME, minutes east of UTC
enum class EntryOrigin { open, signed_entry, migrated };
struct Entry {
    Secret payload;
    EntryOrigin origin = EntryOrigin::open;
    View title() const;
    Stamp stamp() const;
    View text() const;
};
// The views in Block refer to the complete serialized record owned by the caller.
struct Block { Wrapped wrapped; Nonce nonce; View prefix, cipher; Hash hash; };
Bytes file_header(const PublicKey&);
PublicKey parse_header(View);
uint32_t record_size(View first12);
Bytes make_block(const PublicKey&, const Hash& previous, Stamp, View text);
Block parse_block(View record, const Hash& previous);
Entry open_entry(const PublicKey&, View private_key, const Block&);
View normalized_title(View);
Secret encode_payload_v2(Stamp, View text, View title);
void validate_payload_v2(View);
Stamp current_stamp();
Secret display_stamp(Stamp);
} // namespace ej
