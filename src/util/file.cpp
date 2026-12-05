#include "file.hpp"
#include "../journal/serializer.hpp"
#include "../crypto/crypto.hpp"
#include <limits>

namespace ej {
File::File(const Path& path, DWORD access, DWORD sharing, DWORD disposition) {
    handle_ = CreateFileW(path.c_str(), access, sharing, nullptr, disposition, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle_ == INVALID_HANDLE_VALUE) throw Error("Cannot open file. Check access and other open instances.");
}
uint64_t File::size() const {
    LARGE_INTEGER n{};
    if (!GetFileSizeEx(handle_, &n) || n.QuadPart < 0) throw Error("Cannot read file size.");
    return static_cast<uint64_t>(n.QuadPart);
}
void File::seek(uint64_t offset) {
    require(offset <= INT64_MAX, "File offset overflow.");
    LARGE_INTEGER position{};
    position.QuadPart = static_cast<LONGLONG>(offset);
    if (!SetFilePointerEx(handle_, position, nullptr, FILE_BEGIN)) throw Error("Seek failed.");
}
void File::read(Out dst) {
    while (!dst.empty()) {
        DWORD done{};
        auto n = static_cast<DWORD>(std::min<size_t>(dst.size(), 1u << 20));
        if (!ReadFile(handle_, dst.data(), n, &done, nullptr)) throw Error("Disk read failed.");
        if (done == 0) throw Truncated("Truncated file.");
        dst = dst.subspan(done);
    }
}
void File::write(View src) {
    while (!src.empty()) {
        DWORD done{};
        auto n = static_cast<DWORD>(std::min<size_t>(src.size(), 1u << 20));
        if (!WriteFile(handle_, src.data(), n, &done, nullptr) || !done)
            throw Error("Disk write failed.");
        src = src.subspan(done);
    }
}
void File::flush() { if (!FlushFileBuffers(handle_)) throw Error("Disk flush failed."); }
Bytes read_fixed_file(const Path& path, size_t length) {
    File file(path, GENERIC_READ, FILE_SHARE_READ, OPEN_EXISTING);
    require(file.size() == length, "Unexpected file length.");
    Bytes bytes(length);
    file.read(bytes);
    return bytes;
}
void write_new_file(const Path& path, View bytes) {
    File file(path, GENERIC_WRITE, 0, CREATE_NEW);
    file.write(bytes);
    file.flush();
}
Path temporary_name(const Path& dir, std::wstring_view prefix) {
    constexpr wchar_t digits[] = L"0123456789abcdef";
    std::wstring s(prefix);
    for (auto c : random_array<16>()) { s += digits[c >> 4]; s += digits[c & 15]; }
    return dir / s;
}
} // namespace ej
