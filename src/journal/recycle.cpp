#include "recycle.hpp"
#include <shlobj.h>
#include <sherrors.h>
#include <memory>

namespace ej {
std::wstring confirmation_code() {
    std::wstring code(8, L'0');
    for (auto& digit : code) digit = static_cast<wchar_t>(L'0' + randombytes_uniform(10));
    return code;
}
bool code_matches(std::wstring_view expected, std::wstring_view entered) noexcept {
    return expected.size() == 8 && entered == expected && entered.find_first_not_of(L"0123456789") == entered.npos;
}
RecycleTarget recycle_target(const Location& item, const Report& report) {
    if (!same_archive(item, report) || resolved_directory(item.path) != item.path) throw IdentityChanged();
    const auto name = display_path(item.path);
    if (name.size() <= 3 || name[1] != L':' || name[2] != L'\\' ||
        GetDriveTypeW(name.substr(0, 3).c_str()) != DRIVE_FIXED || !item.path.has_filename())
        throw Error("This location cannot be recycled.");
    File dir(item.path, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
             OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT);
    BY_HANDLE_FILE_INFORMATION info{};
    if (!GetFileInformationByHandle(dir.native(), &info) || !(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ||
        (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) || !(info.nFileIndexHigh || info.nFileIndexLow))
        throw IdentityChanged();
    return {item, report.prefix, info.dwVolumeSerialNumber, info.nFileIndexHigh, info.nFileIndexLow};
}
bool still_selected(const RecycleTarget& target) {
    Journal check(target.location.path, ReadOnly::copy);
    return check.directory() == target.location.path &&
           recycle_target(target.location, check.inspect(false)) == target;
}
bool recycle_confirmed(HRESULT result, bool returned_item, bool vacant) noexcept {
    return (result == S_OK || result == COPYENGINE_S_DONT_PROCESS_CHILDREN) && returned_item && vacant;
}
namespace {
template<class T> struct ShellPtr {
    T* ptr{};
    ShellPtr() = default;
    ShellPtr(const ShellPtr&) = delete;
    ~ShellPtr() { if (ptr) ptr->Release(); }
    T* operator->() const { return ptr; }
};
}
bool recycle_journal(const Path& root, const RecycleTarget& target) {
    // Ask the filesystem provider for the recycle operation itself. Never
    // enqueue a delete with 'undo if possible' or handle a failure by deleting.
    ShellPtr<IShellItem> source, parent, bin, moved;
    ShellPtr<ITransferSource> transfer;
    const auto& path = target.location.path;
    const auto name = display_path(path);
    if (SHCreateItemFromParsingName(name.c_str(), nullptr, IID_PPV_ARGS(&source.ptr)) != S_OK ||
        source->GetParent(&parent.ptr) != S_OK ||
        parent->BindToHandler(nullptr, BHID_Transfer, IID_PPV_ARGS(&transfer.ptr)) != S_OK ||
        SHGetKnownFolderItem(FOLDERID_RecycleBinFolder, KF_FLAG_DEFAULT, nullptr, IID_PPV_ARGS(&bin.ptr)) != S_OK)
        return false;
    PWSTR raw{};
    if (source->GetDisplayName(SIGDN_FILESYSPATH, &raw) != S_OK || !raw) return false;
    std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> actual(raw, &CoTaskMemFree);
    if (resolved_directory(actual.get()) != path || saved_location(root, path) != target.location ||
        !still_selected(target)) throw IdentityChanged();
    const auto hr = transfer->RecycleItem(source.ptr, bin.ptr, TSF_NORMAL, &moved.ptr);
    return recycle_confirmed(hr, moved.ptr != nullptr, vacant_location(path));
}
} // namespace ej
