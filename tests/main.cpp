#include "test.hpp"
namespace {
struct FixtureDir {
    ej::Path path;
    FixtureDir() : path(ej::temporary_name(std::filesystem::current_path(), L"journal-test-")) {
        if (!CreateDirectoryW(path.c_str(), nullptr)) throw ej::Error("Cannot create isolated fixture directory.");
    }
    ~FixtureDir() { std::error_code ignored; std::filesystem::remove_all(path, ignored); }
};
}
int wmain(int argc, wchar_t** argv) {
    using namespace ej::test;
    if (sodium_init() < 0) return 1;
    try {
        if (argc == 3 && std::wstring_view(argv[1]) == L"produce") { produce_interop(argv[2]); return 0; }
        if (argc == 3 && std::wstring_view(argv[1]) == L"consume") { consume_interop(argv[2]); return 0; }
        if (argc == 3 && std::wstring_view(argv[1]) == L"produce-v2") { produce_interop_v2(argv[2]); return 0; }
        if (argc == 3 && std::wstring_view(argv[1]) == L"consume-v2") { consume_interop_v2(argv[2]); return 0; }
        if (argc == 3 && std::wstring_view(argv[1]) == L"interrupt-migration") interrupt_migration(argv[2]);
        if (argc == 2 && std::wstring_view(argv[1]) == L"codec") {
            crypto_tests(); serialization_tests(); v2_codec_tests();
            std::cout << "[pass] crypto, v1 serialization and v2 wire codec\n";
            return 0;
        }
        check(argc == 1, "Unexpected test arguments.");
        FixtureDir fixtures;
        crypto_tests(); std::cout << "[pass] crypto\n";
        serialization_tests(); std::cout << "[pass] serialization\n";
        journal_tests(fixtures.path); std::cout << "[pass] journal, sharing, password change and recovery\n";
        v11_tests(fixtures.path);
        v2_codec_tests(); std::cout << "[pass] v2 wire codec and signing vectors\n";
        v2_tests(fixtures.path);
        v21_tests(fixtures.path);
        return 0;
    } catch (const ej::Error& e) { std::cerr << "[fail] " << e.what() << '\n'; }
      catch (...) { std::cerr << "[fail] unexpected exception\n"; }
    return 1;
}
