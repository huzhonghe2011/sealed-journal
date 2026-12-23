#pragma once
#include "types.hpp"
#include <windows.h>
#include <filesystem>
#include <utility>

namespace ej {
using Path = std::filesystem::path;
struct FileError : Error {
    DWORD code;
    FileError(const char* message, DWORD value) : Error(message), code(value) {}
};
std::wstring display_path(const Path&);
Path long_path(const Path&);
Path resolved_directory(const Path&);
Path local_data_directory();
bool missing(DWORD error) noexcept;
class File {
    HANDLE handle_ = INVALID_HANDLE_VALUE;
public:
    File(const Path&, DWORD access, DWORD sharing, DWORD disposition, DWORD flags = FILE_ATTRIBUTE_NORMAL);
    ~File() { if (handle_ != INVALID_HANDLE_VALUE) CloseHandle(handle_); }
    File(const File&) = delete;
    File& operator=(const File&) = delete;
    File(File&& other) noexcept : handle_(std::exchange(other.handle_, INVALID_HANDLE_VALUE)) {}
    HANDLE native() const noexcept { return handle_; }
    uint64_t size() const;
    void seek(uint64_t);
    void read(Out);
    void write(View);
    void flush();
};
Bytes read_fixed_file(const Path& path, size_t length);
void write_new_file(const Path& path, View bytes);
Bytes read_bounded(File&, size_t limit);
void write_atomic(const Path&, View);
Path temporary_name(const Path& dir, std::wstring_view prefix);
} // namespace ej
