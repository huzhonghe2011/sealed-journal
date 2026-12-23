#pragma once
#include "../src/journal/journal.hpp"
#include <iostream>
namespace ej::test {
inline void check(bool value, const char* message) { if (!value) throw Error(message); }
template<class E, class F> void rejects(F&& f, const char* message) {
    try { f(); } catch (const E&) { return; }
    throw Error(message);
}
inline Bytes snapshot(const Path& p) {
    File f(p, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, OPEN_EXISTING);
    require(f.size() <= (8u << 20), "Test fixture too large.");
    Bytes b(static_cast<size_t>(f.size()));
    f.read(b);
    return b;
}
inline void overwrite_fixture(const Path& p, View bytes) {
    File f(p, GENERIC_WRITE, 0, TRUNCATE_EXISTING);
    f.write(bytes); f.flush();
}
inline constexpr Stamp sample_time{133801632000000000ULL, 330};
void crypto_tests();
void serialization_tests();
void journal_tests(const Path&);
void v11_tests(const Path&);
void v2_codec_tests();
void v2_tests(const Path&);
void v21_tests(const Path&);
void interrupt_migration(const Path&);
void produce_interop_v2(const Path&);
void consume_interop_v2(const Path&);
void produce_interop(const Path&);
void consume_interop(const Path&);
} // namespace ej::test
