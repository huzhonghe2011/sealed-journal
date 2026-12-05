#include "dialogs.hpp"
#include "../util/utf.hpp"
#include "../../resources/resource.h"
#include <shobjidl.h>
#include <memory>

namespace ej::gui {
Secret read_control(HWND control, size_t limit) {
    int n = GetWindowTextLengthW(control);
    require(n >= 0 && static_cast<size_t>(n) <= limit, "Text exceeds the input limit.");
    if (!n) return {};
    Secret wide((static_cast<size_t>(n) + 1) * sizeof(wchar_t));
    auto p = reinterpret_cast<wchar_t*>(wide.data());
    if (GetWindowTextW(control, p, n + 1) != n) throw Error("Cannot read input.");
    return from_wide({p, static_cast<size_t>(n)});
}
void erase_control(HWND control) noexcept {
    if (control) {
        SetWindowTextW(control, L"");
        SendMessageW(control, EM_EMPTYUNDOBUFFER, 0, 0);
    }
}
void show_error(HWND owner, const char* message) {
    MessageBoxA(owner, message, "Encrypted Journal", MB_OK | MB_ICONERROR);
}
namespace {
struct DialogState { Passwords values; };
void clear_passwords(HWND hwnd) {
    for (auto id : {IDC_CURRENT, IDC_NEW, IDC_CONFIRM}) erase_control(GetDlgItem(hwnd, id));
}
INT_PTR CALLBACK password_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_INITDIALOG) {
        SetWindowLongPtrW(h, DWLP_USER, lp);
        for (auto id : {IDC_CURRENT, IDC_NEW, IDC_CONFIRM}) {
            if (HWND edit = GetDlgItem(h, id)) SendMessageW(edit, EM_SETLIMITTEXT, 1024, 0);
        }
        return TRUE;
    }
    if (msg == WM_CLOSE || (msg == WM_COMMAND && LOWORD(wp) == IDCANCEL)) {
        clear_passwords(h); EndDialog(h, IDCANCEL); return TRUE;
    }
    if (msg != WM_COMMAND || LOWORD(wp) != IDOK) return FALSE;
    try {
        Passwords input;
        if (auto current = GetDlgItem(h, IDC_CURRENT)) {
            input.current = read_control(current, 1024);
            require(input.current.size() != 0, "Enter the current password.");
        }
        if (auto next = GetDlgItem(h, IDC_NEW)) {
            input.replacement = read_control(next, 1024);
            auto confirm = read_control(GetDlgItem(h, IDC_CONFIRM), 1024);
            require(input.replacement.size() != 0, "Enter a new password.");
            require(confirm.size() == input.replacement.size() &&
                    sodium_memcmp(confirm.data(), input.replacement.data(), confirm.size()) == 0,
                    "The new passwords do not match.");
        }
        auto* state = reinterpret_cast<DialogState*>(GetWindowLongPtrW(h, DWLP_USER));
        state->values = std::move(input);
        clear_passwords(h); EndDialog(h, IDOK);
    } catch (const Error& error) { show_error(h, error.what()); }
      catch (...) { show_error(h, "Unable to read password input."); }
    return TRUE;
}
template<class T> struct Release { void operator()(T* p) const noexcept { p->Release(); } };
void com_check(HRESULT hr) { if (FAILED(hr)) throw Error("Windows file picker failed."); }
}
std::optional<Passwords> ask_passwords(HWND owner, int resource) {
    DialogState state;
    auto result = DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(resource), owner,
                                  password_proc, reinterpret_cast<LPARAM>(&state));
    if (result == -1) throw Error("Cannot display password dialog.");
    if (result != IDOK) return std::nullopt;
    return std::move(state.values);
}
std::optional<Path> choose_journal(HWND owner, bool create) {
    IFileDialog* raw{};
    com_check(CoCreateInstance(create ? CLSID_FileSaveDialog : CLSID_FileOpenDialog, nullptr,
            CLSCTX_INPROC_SERVER, IID_IFileDialog, reinterpret_cast<void**>(&raw)));
    std::unique_ptr<IFileDialog, Release<IFileDialog>> dialog(raw);
    FILEOPENDIALOGOPTIONS flags{};
    com_check(dialog->GetOptions(&flags));
    flags |= FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST | FOS_NOCHANGEDIR | FOS_DONTADDTORECENT;
    if (create) {
        flags &= ~FOS_OVERWRITEPROMPT;
        flags |= FOS_NOTESTFILECREATE;
    } else flags |= FOS_PICKFOLDERS;
    com_check(dialog->SetOptions(flags));
    com_check(dialog->SetTitle(create ? L"Create a journal directory" : L"Open a journal directory"));
    if (create) {
        com_check(dialog->SetFileNameLabel(L"New folder name:"));
        com_check(dialog->SetFileName(L"MyJournal"));
        com_check(dialog->SetOkButtonLabel(L"Create journal"));
    }
    HRESULT hr = dialog->Show(owner);
    if (hr == HRESULT_FROM_WIN32(ERROR_CANCELLED)) return std::nullopt;
    com_check(hr);
    IShellItem* raw_item{};
    com_check(dialog->GetResult(&raw_item));
    std::unique_ptr<IShellItem, Release<IShellItem>> item(raw_item);
    PWSTR raw_name{};
    com_check(item->GetDisplayName(SIGDN_FILESYSPATH, &raw_name));
    std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> name(raw_name, &CoTaskMemFree);
    return Path(name.get());
}
} // namespace ej::gui
