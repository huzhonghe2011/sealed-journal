#include "test.hpp"
namespace ej::test {
void crypto_tests() {
    auto key = random_key();
    auto wrong = random_key();
    auto nonce = random_array<24>();
    auto ad = ascii("test-ad");
    auto msg = ascii("synthetic payload");
    auto box = encrypt(key.view(), nonce, msg, ad);
    check(equal(decrypt(key.view(), nonce, box, ad).view(), msg), "AEAD round trip.");
    rejects<Authentication>([&]{ decrypt(wrong.view(), nonce, box, ad); }, "Wrong key accepted.");
    auto changed = box; changed[0] ^= 1;
    rejects<Authentication>([&]{ decrypt(key.view(), nonce, changed, ad); }, "Modified ciphertext accepted.");
    auto other_nonce = nonce; other_nonce[23] ^= 1;
    rejects<Authentication>([&]{ decrypt(key.view(), other_nonce, box, ad); }, "Modified nonce accepted.");
    rejects<Authentication>([&]{ decrypt(key.view(), nonce, box, ascii("other")); }, "Modified AD accepted.");

    auto k = generate_keys(ascii("fixture A"));
    auto priv = unlock_private(k, ascii("fixture A"));
    rejects<Authentication>([&]{ unlock_private(k, ascii("fixture B")); }, "Wrong password accepted.");
    auto wrapped = seal(k.pub, key.view());
    check(equal(unseal(k.pub, priv.view(), wrapped).view(), key.view()), "Wrapped DEK round trip.");
    wrapped[wrapped.size()-1] ^= 1;
    rejects<Authentication>([&]{ unseal(k.pub, priv.view(), wrapped); }, "Modified wrapped DEK accepted.");
    auto k2 = generate_keys(ascii("fixture A"));
    auto priv2 = unlock_private(k2, ascii("fixture A"));
    auto original = seal(k.pub, key.view());
    rejects<Authentication>([&]{ unseal(k2.pub, priv2.view(), original); }, "Wrong recipient accepted.");

    auto data = make_block(k.pub, Hash{}, sample_time, msg);
    auto got = open_entry(k.pub, priv.view(), parse_block(data, Hash{}));
    check(equal(got.text(), msg) && got.stamp().offset_minutes == 330 &&
          got.stamp().utc == sample_time.utc, "Payload round trip failed.");
    // The public verifier accepts a recomputed public hash. AEAD binds the original position.
    Hash changed_parent{}; changed_parent[0] = 1;
    data[12] = 1;
    auto hash = digest(View(data).first(data.size()-32));
    std::copy(hash.begin(), hash.end(), data.end()-32);
    auto parsed = parse_block(data, changed_parent);
    rejects<Authentication>([&]{ open_entry(k.pub, priv.view(), parsed); }, "Reparented ciphertext accepted.");

    Bytes boundary(max_text, 'A');
    auto largest = make_block(k.pub, Hash{}, sample_time, boundary);
    check(largest.size() == max_record, "Largest block has wrong wire length.");
    check(equal(open_entry(k.pub, priv.view(), parse_block(largest, Hash{})).text(), boundary),
          "Largest payload failed round trip.");
    boundary.push_back('B');
    rejects<FormatError>([&]{ make_block(k.pub, Hash{}, sample_time, boundary); }, "Oversized entry accepted.");
    rejects<FormatError>([&]{ make_block(k.pub, Hash{}, sample_time, View{}); }, "Empty entry accepted.");

    k.private_box[2] ^= 1;
    rejects<Authentication>([&]{ unlock_private(k, ascii("fixture A")); }, "Modified private key accepted.");
}
} // namespace ej::test
