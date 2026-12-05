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
        check(argc == 1, "Unexpected test arguments.");
        FixtureDir fixtures;
        crypto_tests(); std::cout << "[pass] crypto\n";
        serialization_tests(); std::cout << "[pass] serialization\n";
        journal_tests(fixtures.path); std::cout << "[pass] journal, sharing, password change and recovery\n";
        v11_tests(fixtures.path);
        return 0;
    } catch (const ej::Error& e) { std::cerr << "[fail] " << e.what() << '\n'; }
      catch (...) { std::cerr << "[fail] unexpected exception\n"; }
    return 1;
}
