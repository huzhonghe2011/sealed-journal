#include "dialogs.hpp"
#include "../util/utf.hpp"
#include "../../resources/resource.h"
#include <commctrl.h>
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
    if (!control) return;
    // Overwrite using supported edit APIs, without creating a second plaintext buffer.
    // Native controls own their allocations. Clearing them is best effort.
    const auto style = GetWindowLongPtrW(control, GWL_STYLE);
    const bool visible = (style & WS_VISIBLE) != 0;
    const bool readonly = (style & ES_READONLY) != 0;
    if (visible) SendMessageW(control, WM_SETREDRAW, FALSE, 0);
    SendMessageW(control, EM_EMPTYUNDOBUFFER, 0, 0);
    const auto length = GetWindowTextLengthW(control);
    if (length > 0) {
        try {
            const std::wstring blanks(static_cast<size_t>(length), L' ');
            if (readonly) SendMessageW(control, EM_SETREADONLY, FALSE, 0);
            SendMessageW(control, EM_SETSEL, 0, -1);
            SendMessageW(control, EM_REPLACESEL, FALSE, reinterpret_cast<LPARAM>(blanks.c_str()));
            if (readonly) SendMessageW(control, EM_SETREADONLY, TRUE, 0);
        } catch (...) {}
    }
    SetWindowTextW(control, L"");
    SendMessageW(control, EM_EMPTYUNDOBUFFER, 0, 0);
    if (visible) {
        SendMessageW(control, WM_SETREDRAW, TRUE, 0);
        InvalidateRect(control, nullptr, TRUE);
    }
}
namespace {
int task(HWND owner, const wchar_t* text, std::span<const TASKDIALOG_BUTTON> buttons, int default_button,
         PCWSTR icon) {
    TASKDIALOGCONFIG config{};
    config.cbSize = sizeof(config);
    config.hwndParent = owner;
    config.dwFlags = TDF_ALLOW_DIALOG_CANCELLATION | TDF_POSITION_RELATIVE_TO_WINDOW;
    config.pszWindowTitle = tr(Text::title);
    config.pszContent = text;
    config.pszMainIcon = icon;
    config.pButtons = buttons.data();
    config.cButtons = static_cast<UINT>(buttons.size());
    config.nDefaultButton = default_button;
    int selected = IDCANCEL;
    if (FAILED(TaskDialogIndirect(&config, &selected, nullptr, nullptr)))
        throw Error("Cannot display confirmation dialog.");
    return selected;
}
}
void notice(HWND owner, const wchar_t* text) noexcept {
    try {
        const TASKDIALOG_BUTTON buttons[]{{IDOK, tr(Text::ok)}};
        task(owner, text, buttons, IDOK, TD_INFORMATION_ICON);
    } catch (...) { MessageBoxW(owner, text, tr(Text::title), MB_OK | MB_ICONINFORMATION); }
}
void show_error(HWND owner, const char* message) noexcept {
    auto display = [owner](PCWSTR text) {
        const TASKDIALOG_BUTTON buttons[]{{IDOK, tr(Text::ok)}};
        try { task(owner, text, buttons, IDOK, TD_ERROR_ICON); }
        catch (...) { MessageBoxW(owner, text, tr(Text::title), MB_OK | MB_ICONERROR); }
    };
    try { display(error_text(message).c_str()); }
    catch (...) { display(tr(Text::unknown_error)); }
}
bool confirm(HWND owner, const wchar_t* message, Text accept) {
    const TASKDIALOG_BUTTON buttons[]{{IDYES, tr(accept)}, {IDCANCEL, tr(Text::cancel)}};
    return task(owner, message, buttons, IDCANCEL, TD_WARNING_ICON) == IDYES;
}
DraftChoice ask_draft(HWND owner, bool has_original) {
    const TASKDIALOG_BUTTON labels[]{{IDYES, tr(Text::draft_save)}, {IDNO, tr(Text::draft_discard)},
                                    {IDCANCEL, tr(Text::draft_cancel)}};
    const auto buttons = std::span(labels).subspan(has_original ? 0 : 1);
    const auto content = tr(has_original ? Text::draft_switch : Text::draft_without_original);
    switch (task(owner, content, buttons, IDCANCEL, TD_WARNING_ICON)) {
    case IDYES: return DraftChoice::save;
    case IDNO: return DraftChoice::discard;
    default: return DraftChoice::cancel;
    }
}
Path drop_directory(HDROP drop) {
    if (DragQueryFileW(drop, 0xffffffffu, nullptr, 0) != 1) return {};
    const auto length = DragQueryFileW(drop, 0, nullptr, 0);
    if (!length) throw Error("Cannot read the dropped folder path.");
    std::wstring name(static_cast<size_t>(length) + 1, L'\0');
    if (DragQueryFileW(drop, 0, name.data(), length + 1) != length)
        throw Error("Cannot read the dropped folder path.");
    name.resize(length);
    return Path(name);
}
namespace {
constexpr wchar_t password_dialog[] = L"SealedJournalPasswordDialog";
constexpr UINT cancel_secret_dialog = WM_APP + 1;
struct DialogState { int resource; Passwords values; };
void clear_passwords(HWND hwnd) noexcept {
    for (auto id : {IDC_CURRENT, IDC_NEW, IDC_CONFIRM}) erase_control(GetDlgItem(hwnd, id));
}
INT_PTR CALLBACK password_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_INITDIALOG) {
        SetWindowLongPtrW(h, DWLP_USER, lp);
        if (!SetPropW(GetWindow(h, GW_OWNER), password_dialog, h)) {
            EndDialog(h, -1);
            return TRUE;
        }
        auto& state = *reinterpret_cast<DialogState*>(lp);
        for (auto id : {IDC_CURRENT, IDC_NEW, IDC_CONFIRM}) {
            if (HWND edit = GetDlgItem(h, id)) SendMessageW(edit, EM_SETLIMITTEXT, 1024, 0);
        }
        const bool unlocking = state.resource == IDD_PASSWORD, creating = state.resource == IDD_CREATE;
        SetWindowTextW(h, tr(unlocking ? Text::unlock_title : creating ? Text::create_button : Text::change_title));
        SetDlgItemTextW(h, IDC_CURRENT_LABEL, tr(unlocking ? Text::journal_password : Text::current_password));
        SetDlgItemTextW(h, IDC_NEW_LABEL, tr(Text::new_password));
        SetDlgItemTextW(h, IDC_CONFIRM_LABEL, tr(Text::confirm_password));
        SetDlgItemTextW(h, IDOK, tr(unlocking ? Text::unlock_button : creating ? Text::create_button : Text::change_button));
        SetDlgItemTextW(h, IDCANCEL, tr(Text::cancel));
        return TRUE;
    }
    if (msg == WM_DESTROY) {
        clear_passwords(h);
        RemovePropW(GetWindow(h, GW_OWNER), password_dialog);
        return FALSE;
    }
    if (msg == WM_CLOSE || msg == cancel_secret_dialog || (msg == WM_COMMAND && LOWORD(wp) == IDCANCEL)) {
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
            auto confirmation = read_control(GetDlgItem(h, IDC_CONFIRM), 1024);
            require(input.replacement.size() != 0, "Enter a new password.");
            require(confirmation.size() == input.replacement.size() &&
                    sodium_memcmp(confirmation.data(), input.replacement.data(), confirmation.size()) == 0,
                    "The new passwords do not match.");
        }
        auto* state = reinterpret_cast<DialogState*>(GetWindowLongPtrW(h, DWLP_USER));
        state->values = std::move(input);
        clear_passwords(h); EndDialog(h, IDOK);
    } catch (const Error& error) { clear_passwords(h); show_error(h, error.what()); }
      catch (...) { clear_passwords(h); show_error(h, "Unable to read password input."); }
    return TRUE;
}
template<class T> struct Release { void operator()(T* p) const noexcept { p->Release(); } };
void com_check(HRESULT hr) { if (FAILED(hr)) throw Error("Windows file picker failed."); }
}
void cancel_passwords(HWND owner) noexcept {
    if (auto dialog = static_cast<HWND>(GetPropW(owner, password_dialog)))
        SendMessageW(dialog, cancel_secret_dialog, 0, 0);
}
std::optional<Passwords> ask_passwords(HWND owner, int resource) {
    DialogState state{resource, {}};
    auto result = DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(resource), owner,
                                  password_proc, reinterpret_cast<LPARAM>(&state));
    if (result == -1) throw Error("Cannot display password dialog.");
    if (result != IDOK) return std::nullopt;
    return std::move(state.values);
}
std::optional<Path> choose_journal(HWND owner, Picker kind) {
    const bool create = kind != Picker::open;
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
    const bool backup = kind == Picker::backup;
    com_check(dialog->SetTitle(tr(backup ? Text::backup_title : create ? Text::create_picker : Text::open_picker)));
    com_check(dialog->SetOkButtonLabel(tr(backup ? Text::backup_button : create ? Text::create_button : Text::open_button)));
    if (create) {
        com_check(dialog->SetFileNameLabel(tr(Text::folder_name)));
        com_check(dialog->SetFileName(backup ? L"Journal-backup" : L"MyJournal"));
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
