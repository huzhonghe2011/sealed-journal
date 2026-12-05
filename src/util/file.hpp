#pragma once
#include "types.hpp"
#include <windows.h>
#include <filesystem>
#include <utility>

namespace ej {
using Path = std::filesystem::path;
class File {
    HANDLE handle_ = INVALID_HANDLE_VALUE;
public:
    File(const Path&, DWORD access, DWORD sharing, DWORD disposition);
    ~File() { if (handle_ != INVALID_HANDLE_VALUE) CloseHandle(handle_); }
    File(const File&) = delete;
    File& operator=(const File&) = delete;
    File(File&& other) noexcept : handle_(std::exchange(other.handle_, INVALID_HANDLE_VALUE)) {}
    uint64_t size() const;
    void seek(uint64_t);
    void read(Out);
    void write(View);
    void flush();
};
Bytes read_fixed_file(const Path& path, size_t length);
void write_new_file(const Path& path, View bytes);
Path temporary_name(const Path& dir, std::wstring_view prefix);
} // namespace ej
