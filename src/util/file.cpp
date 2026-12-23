#include "file.hpp"
#include "../journal/serializer.hpp"
#include "../crypto/crypto.hpp"
#include <limits>
#include <memory>
#include <shlobj.h>

namespace ej {
bool missing(DWORD error) noexcept {
    return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND;
}
std::wstring display_path(const Path& path) {
    const auto& name = path.native();
    if (name.starts_with(L"\\\\?\\UNC\\")) return L"\\\\" + name.substr(8);
    if (name.starts_with(L"\\\\?\\")) return name.substr(4);
    return name;
}
Path long_path(const Path& input) {
    const auto& raw = input.native();
    if (raw.starts_with(L"\\\\?\\")) return input;
    require(!raw.empty() && !raw.starts_with(L"\\\\.\\"), "Invalid filesystem path.");
    const auto size = GetFullPathNameW(input.c_str(), 0, nullptr, nullptr);
    if (!size) throw Error("Cannot resolve filesystem path.");
    std::wstring absolute(size, L'\0');
    const auto written = GetFullPathNameW(input.c_str(), size, absolute.data(), nullptr);
    if (!written || written >= size) throw Error("Cannot resolve filesystem path.");
    absolute.resize(written);
    if (absolute.starts_with(L"\\\\")) return Path(L"\\\\?\\UNC\\" + absolute.substr(2));
    return Path(L"\\\\?\\" + absolute);
}
Path resolved_directory(const Path& input) {
    auto path = long_path(input);
    const auto attributes = GetFileAttributesW(path.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES)
        throw FileError("Cannot access the selected directory.", GetLastError());
    require((attributes & FILE_ATTRIBUTE_DIRECTORY) != 0, "Select a directory, not a file.");
    File directory(path, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                   OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS);
    auto size = GetFinalPathNameByHandleW(directory.native(), nullptr, 0, FILE_NAME_NORMALIZED);
    if (!size) throw Error("Cannot resolve filesystem path.");
    std::wstring name(size, L'\0');
    const auto written = GetFinalPathNameByHandleW(directory.native(), name.data(), size, FILE_NAME_NORMALIZED);
    if (!written || written >= size) throw Error("Cannot resolve filesystem path.");
    name.resize(written);
    return Path(name);
}
Path local_data_directory() {
    PWSTR raw{};
    if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, KF_FLAG_DONT_VERIFY, nullptr, &raw))) return {};
    std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> owned(raw, &CoTaskMemFree);
    return long_path(Path(owned.get()) / L"SealedJournal");
}
File::File(const Path& path, DWORD access, DWORD sharing, DWORD disposition, DWORD flags) {
    const auto extended = long_path(path);
    handle_ = CreateFileW(extended.c_str(), access, sharing, nullptr, disposition, flags, nullptr);
    if (handle_ == INVALID_HANDLE_VALUE)
        throw FileError("Cannot open file. Check access and other open instances.", GetLastError());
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
        if (!WriteFile(handle_, src.data(), n, &done, nullptr)) {
            const auto code = GetLastError();
            const auto message = code == ERROR_DISK_FULL || code == ERROR_HANDLE_DISK_FULL ?
                "The destination disk is full." : code == ERROR_ACCESS_DENIED ?
                "Write access is denied." : "Disk write failed.";
            throw FileError(message, code);
        }
        if (!done) throw Error("Disk write failed.");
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
Bytes read_bounded(File& file, size_t limit) {
    const auto length = file.size();
    require(length <= limit, "Unexpected file length.");
    Bytes bytes(static_cast<size_t>(length));
    file.read(bytes);
    return bytes;
}
void write_atomic(const Path& path, View bytes) {
    const auto target = long_path(path);
    const auto temp = temporary_name(target.parent_path(), L".sealed-pending-");
    // CREATE_NEW and a same-directory rename. Never delete the existing destination.
    bool created = false;
    try {
        {
            File pending(temp, GENERIC_WRITE, 0, CREATE_NEW);
            created = true;
            pending.write(bytes);
            pending.flush();
        }
        if (!MoveFileExW(temp.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
            throw FileError("Cannot replace local settings or checkpoint.", GetLastError());
    } catch (...) {
        if (created) DeleteFileW(temp.c_str());
        throw;
    }
}
Path temporary_name(const Path& dir, std::wstring_view prefix) {
    constexpr wchar_t digits[] = L"0123456789abcdef";
    std::wstring s(prefix);
    for (auto c : random_array<16>()) { s += digits[c >> 4]; s += digits[c & 15]; }
    return dir / s;
}
} // namespace ej
