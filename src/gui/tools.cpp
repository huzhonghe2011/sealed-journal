#include "tools.hpp"
#include "../../resources/resource.h"
#include "../util/utf.hpp"
#include <atomic>
#include <memory>
#include <thread>
#include <cstring>
#include <cstdlib>
#include <cwchar>

namespace ej::gui {
namespace {
template<class T> T& state(HWND h) {
    return *reinterpret_cast<T*>(GetWindowLongPtrW(h, DWLP_USER));
}
void caption(HWND h, int id, Text text) { SetDlgItemTextW(h, id, tr(text)); }
void show_path(HWND h, const Path& path) {
    auto edit = GetDlgItem(h, IDC_PATH);
    SendMessageW(edit, EM_SETLIMITTEXT, 65536, 0);
    SetWindowTextW(edit, display_path(path).c_str());
    SendMessageW(edit, EM_SETSEL, 0, 0);
    SendMessageW(edit, EM_SCROLLCARET, 0, 0);
}
bool copy_path(HWND owner, const Path& path) {
    const auto name = display_path(path);
    const auto bytes = (name.size() + 1) * sizeof(wchar_t);
    HGLOBAL data = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (!data) return false;
    auto buffer = GlobalLock(data);
    if (!buffer) { GlobalFree(data); return false; }
    std::memcpy(buffer, name.c_str(), bytes);
    GlobalUnlock(data);
    bool ok = false;
    if (OpenClipboard(owner)) {
        ok = EmptyClipboard() && SetClipboardData(CF_UNICODETEXT, data);
        CloseClipboard();
    }
    if (!ok) GlobalFree(data);
    return ok;
}
void parent_folder(HWND h, const Path& path) {
    const auto parent = path.parent_path();
    try {
        File dir(parent, FILE_LIST_DIRECTORY, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                 OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS);
        const auto name = display_path(parent);
        SHELLEXECUTEINFOW run{};
        run.cbSize = sizeof(run);
        run.hwnd = h;
        run.fMask = SEE_MASK_FLAG_NO_UI;
        run.lpVerb = L"open";
        run.lpFile = name.c_str();
        run.nShow = SW_SHOWNORMAL;
        if (ShellExecuteExW(&run)) return;
        throw FileError("Cannot access the selected directory.", GetLastError());
    } catch (const FileError& error) {
        auto message = error.code == ERROR_ACCESS_DENIED ? Text::parent_denied :
            missing(error.code) && vacant_location(parent) ? Text::parent_missing : Text::parent_unavailable;
        notice(h, tr(message));
    }
}
struct Scan {
    LocationList list;
    std::vector<std::atomic<int>> results;
    std::atomic<size_t> next{};
    std::atomic<bool> stop{};
    explicit Scan(const Path& root) : list(list_locations(root)), results(list.items.size()) {}
    void run() noexcept {
        while (!stop.load()) {
            const auto i = next.fetch_add(1);
            if (i >= list.items.size()) return;
            results[i] = 1 + static_cast<int>(probe_location(list.items[i]));
        }
    }
};
struct LocationsDialog {
    Path root;
    std::span<const Location> pending;
    std::shared_ptr<Scan> scan;
    std::optional<Location> forget;
    ~LocationsDialog() { if (scan) scan->stop = true; }
    int selected(HWND h) const {
        return static_cast<int>(SendDlgItemMessageW(h, IDC_PATHS, LB_GETCURSEL, 0, 0));
    }
    void update(HWND h, bool changed) {
        constexpr Text descriptions[]{Text::checking, Text::here, Text::gone, Text::offline,
                                      Text::incomplete_location, Text::other_location};
        int i = selected(h);
        const bool valid = i >= 0 && static_cast<size_t>(i) < scan->list.items.size();
        if (changed) {
            show_path(h, valid ? scan->list.items[i].path : Path{});
            for (auto id : {IDC_COPY_PATH, IDC_PARENT, IDC_FORGET}) EnableWindow(GetDlgItem(h, id), valid);
        }
        if (!valid) { caption(h, IDC_STATE, Text::locations_empty); EnableWindow(GetDlgItem(h, IDC_RETRY), FALSE); return; }
        auto status = descriptions[scan->results[i].load()];
        caption(h, IDC_STATE, status);
        const auto& item = scan->list.items[i];
        const auto& retry = scan->list.retry;
        const bool requested = std::find(retry.begin(), retry.end(), item) != retry.end() ||
                               std::find(pending.begin(), pending.end(), item) != pending.end();
        EnableWindow(GetDlgItem(h, IDC_RETRY), requested && status == Text::gone);
    }
    void refresh(HWND h) {
        if (scan) scan->stop = true;
        scan = std::make_shared<Scan>(root);
        caption(h, IDC_INSTRUCTIONS, scan->list.unreadable ? Text::damaged_list : Text::locations_help);
        auto list = GetDlgItem(h, IDC_PATHS);
        SendMessageW(list, LB_RESETCONTENT, 0, 0);
        size_t width = 0;
        for (const auto& item : scan->list.items) {
            auto name = display_path(item.path);
            auto pos = SendMessageW(list, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(name.c_str()));
            if (pos < 0) throw Error("Cannot create window control.");
            width = std::max(width, name.size());
        }
        SendMessageW(list, LB_SETHORIZONTALEXTENT, MulDiv(static_cast<int>(width), GetDpiForWindow(h), 5), 0);
        SendMessageW(list, LB_SETCURSEL, 0, 0);
        update(h, true);
        // Workers own only immutable snapshots and atomic results, never HWNDs
        // or pointers to the dialog. A disconnected share cannot block closing.
        for (size_t i = 0; i < std::min<size_t>(scan->list.items.size(), 3); ++i)
            std::thread([job = scan] { job->run(); }).detach();
    }
};
INT_PTR CALLBACK locations_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    try {
        if (msg == WM_INITDIALOG) {
            SetWindowLongPtrW(h, DWLP_USER, lp);
            SetWindowTextW(h, tr(Text::locations_title));
            caption(h, IDC_COPY_PATH, Text::copy_path);
            caption(h, IDC_PARENT, Text::open_parent);
            caption(h, IDC_FORGET, Text::forget);
            caption(h, IDC_RETRY, Text::retry);
            caption(h, IDC_REFRESH, Text::refresh);
            caption(h, IDCANCEL, Text::close);
            state<LocationsDialog>(h).refresh(h);
            if (!SetTimer(h, 1, 350, nullptr)) throw Error("Cannot create window control.");
            return TRUE;
        }
        if (msg == WM_CLOSE || (msg == WM_COMMAND && LOWORD(wp) == IDCANCEL)) {
            EndDialog(h, IDCANCEL); return TRUE;
        }
        if (msg != WM_TIMER && msg != WM_COMMAND) return FALSE;
        auto& dialog = state<LocationsDialog>(h);
        if (msg == WM_TIMER) { dialog.update(h, false); return TRUE; }
        if (LOWORD(wp) == IDC_PATHS && HIWORD(wp) == LBN_SELCHANGE) { dialog.update(h, true); return TRUE; }
        if (LOWORD(wp) == IDC_REFRESH) { dialog.refresh(h); return TRUE; }
        const int i = dialog.selected(h);
        if (i < 0) return FALSE;
        auto item = dialog.scan->list.items.at(i);
        switch (LOWORD(wp)) {
        case IDC_COPY_PATH: if (!copy_path(h, item.path)) notice(h, tr(Text::clipboard_failed)); break;
        case IDC_PARENT: parent_folder(h, item.path); break;
        case IDC_FORGET: dialog.forget = item; EndDialog(h, IDOK); break;
        case IDC_RETRY:
            if (!IsWindowEnabled(GetDlgItem(h, IDC_RETRY))) return TRUE;
            if (path_confirm(h, item.path, tr(Text::retry_prompt), Text::retry)) {
                try { forget_location(dialog.root, item, Cleanup::recycled); }
                catch (...) { notice(h, tr(Text::retry_failed)); break; }
                dialog.refresh(h);
            }
            break;
        default: return FALSE;
        }
        return TRUE;
    } catch (...) { EndDialog(h, -1); return TRUE; }
}

struct PathConfirm { const Path& path; const wchar_t* prompt; Text action; };
INT_PTR CALLBACK path_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    try {
        if (msg == WM_INITDIALOG) {
            const auto& data = *reinterpret_cast<const PathConfirm*>(lp);
            SetWindowTextW(h, tr(Text::title));
            show_path(h, data.path);
            SetDlgItemTextW(h, IDC_NAME, data.path.filename().c_str());
            SetDlgItemTextW(h, IDC_INSTRUCTIONS, data.prompt);
            caption(h, IDOK, data.action);
            caption(h, IDCANCEL, Text::cancel);
            SetFocus(GetDlgItem(h, IDCANCEL));
            return FALSE;
        }
        if (msg == WM_CLOSE || (msg == WM_COMMAND && LOWORD(wp) == IDCANCEL)) {
            EndDialog(h, IDCANCEL); return TRUE;
        }
        if (msg == WM_COMMAND && LOWORD(wp) == IDOK) { EndDialog(h, IDOK); return TRUE; }
    } catch (...) { EndDialog(h, -1); return TRUE; }
    return FALSE;
}

struct Challenge { const Location& item; std::wstring code; };
INT_PTR CALLBACK challenge_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    try {
        if (msg == WM_INITDIALOG) {
            SetWindowLongPtrW(h, DWLP_USER, lp);
            auto& challenge = state<Challenge>(h);
            SetWindowTextW(h, tr(Text::recycle_title));
            show_path(h, challenge.item.path);
            SetDlgItemTextW(h, IDC_NAME, challenge.item.path.filename().c_str());
            caption(h, IDC_INSTRUCTIONS, Text::recycle_explain);
            SetDlgItemTextW(h, IDC_CHALLENGE, challenge.code.c_str());
            caption(h, IDOK, Text::proceed);
            caption(h, IDCANCEL, Text::cancel);
            SendDlgItemMessageW(h, IDC_CODE, EM_SETLIMITTEXT, 32, 0);
            SetFocus(GetDlgItem(h, IDC_CODE));
            return FALSE;
        }
        if (msg == WM_CLOSE || (msg == WM_COMMAND && LOWORD(wp) == IDCANCEL)) {
            EndDialog(h, IDCANCEL); return TRUE;
        }
        if (msg != WM_COMMAND || LOWORD(wp) != IDOK) return FALSE;
        wchar_t entered[33]{};
        GetDlgItemTextW(h, IDC_CODE, entered, 33);
        if (!code_matches(state<Challenge>(h).code, entered)) {
            notice(h, tr(Text::code_wrong));
            SetDlgItemTextW(h, IDC_CODE, L"");
            SetFocus(GetDlgItem(h, IDC_CODE));
            return TRUE;
        }
        EndDialog(h, IDOK);
        return TRUE;
    } catch (...) { EndDialog(h, -1); return TRUE; }
}

constexpr wchar_t copy_dialog[] = L"SealedJournalCopyDialog";
struct CopyDialog {
    const Backup& backup;
    Journal& journal;
    Archive& archive;
    unsigned idle;
    ULONGLONG activity;
    void read(HWND h) {
        const auto total = backup.source.entries();
        if (!total) { caption(h, IDC_STATE, Text::empty_check); return; }
        wchar_t number[24]{};
        GetDlgItemTextW(h, IDC_NUMBER, number, 24);
        wchar_t* end{};
        auto n = std::wcstoull(number, &end, 10);
        if (*end || !n || n > total) { notice(h, tr(Text::bad_number)); return; }
        auto output = GetDlgItem(h, IDC_SAMPLE);
        erase_control(output);
        auto at = journal.begin();
        for (uint64_t i = 1; i <= n; ++i) {
            auto entry = archive.read(at);
            require(entry.has_value(), "Missing entry.");
            if (i != n) continue;
            auto title = entry->title().empty() ? Secret{} : to_wide(entry->title());
            auto date = display_stamp(entry->stamp());
            auto body = to_wide(entry->text());
            auto append = [&](const wchar_t* str) {
                SendMessageW(output, EM_REPLACESEL, FALSE, reinterpret_cast<LPARAM>(str));
            };
            SendMessageW(output, EM_SETREADONLY, FALSE, 0);
            append(title.size() ? wide_data(title) : tr(Text::untitled));
            append(L"\r\n"); append(wide_data(date)); append(L"\r\n\r\n"); append(wide_data(body));
            SendMessageW(output, EM_SETREADONLY, TRUE, 0);
            SendMessageW(output, EM_SETSEL, 0, 0);
            SendMessageW(output, EM_SCROLLCARET, 0, 0);
        }
        const auto info = std::wstring(tr(Text::copy_scope)) + std::to_wstring(n) + L" / " +
                          std::to_wstring(total) + tr(Text::show_number) + std::to_wstring(n);
        SetDlgItemTextW(h, IDC_STATE, info.c_str());
    }
};
INT_PTR CALLBACK copy_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    try {
        if (msg == WM_INITDIALOG) {
            SetWindowLongPtrW(h, DWLP_USER, lp);
            if (!SetPropW(GetWindow(h, GW_OWNER), copy_dialog, h)) { EndDialog(h, -1); return TRUE; }
            auto& copy = state<CopyDialog>(h);
            SetWindowTextW(h, tr(Text::check_copy));
            show_path(h, copy.backup.path);
            caption(h, IDC_INSTRUCTIONS, Text::copy_help);
            caption(h, IDC_CHECK, Text::view_entry);
            caption(h, IDCANCEL, Text::close);
            SendDlgItemMessageW(h, IDC_SAMPLE, EM_SETLIMITTEXT, max_text + max_title + 256, 0);
            SendDlgItemMessageW(h, IDC_NUMBER, EM_SETLIMITTEXT, 20, 0);
            SetDlgItemTextW(h, IDC_NUMBER, L"1");
            const bool any = copy.backup.source.entries() != 0;
            EnableWindow(GetDlgItem(h, IDC_NUMBER), any);
            EnableWindow(GetDlgItem(h, IDC_CHECK), any);
            copy.read(h);
            if (copy.idle && !SetTimer(h, 1, 1000, nullptr)) { EndDialog(h, -1); return TRUE; }
            SetFocus(GetDlgItem(h, any ? IDC_NUMBER : IDCANCEL));
            return FALSE;
        }
        if (msg == WM_DESTROY) {
            RemovePropW(GetWindow(h, GW_OWNER), copy_dialog);
            erase_control(GetDlgItem(h, IDC_SAMPLE));
            return FALSE;
        }
        if (msg == WM_TIMER) {
            auto& copy = state<CopyDialog>(h);
            if (GetTickCount64() - copy.activity >= copy.idle * 60000ULL) EndDialog(h, IDCANCEL);
            return TRUE;
        }
        if (msg == WM_CLOSE || (msg == WM_COMMAND && LOWORD(wp) == IDCANCEL)) {
            EndDialog(h, IDCANCEL); return TRUE;
        }
        if (msg == WM_COMMAND && LOWORD(wp) == IDC_CHECK) {
            auto& copy = state<CopyDialog>(h);
            copy.activity = GetTickCount64();
            copy.read(h);
            return TRUE;
        }
    } catch (...) { EndDialog(h, -1); return TRUE; }
    return FALSE;
}
}
std::optional<Location> choose_forget(HWND h, const Path& root, std::span<const Location> pending) {
    LocationsDialog dialog{root, pending, {}, {}};
    const auto rc = DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDD_LOCATIONS), h,
                                    locations_proc, reinterpret_cast<LPARAM>(&dialog));
    if (rc == -1) throw Error("Local history is unavailable.");
    return rc == IDOK ? dialog.forget : std::nullopt;
}
bool path_confirm(HWND h, const Path& path, const wchar_t* message, Text action) {
    PathConfirm data{path, message, action};
    const auto rc = DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDD_PATH_CONFIRM), h,
                                    path_proc, reinterpret_cast<LPARAM>(&data));
    if (rc == -1) throw Error("Cannot display confirmation dialog.");
    return rc == IDOK;
}
bool confirm_recycle(HWND h, const Location& item) {
    Challenge prompt{item, confirmation_code()};
    const auto rc = DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDD_RECYCLE), h,
                                    challenge_proc, reinterpret_cast<LPARAM>(&prompt));
    if (rc == -1) throw Error("Cannot display confirmation dialog.");
    if (rc != IDOK) return false;
    return path_confirm(h, item.path, tr(Text::recycle_final), Text::move_to_bin);
}
void cancel_copy(HWND owner) noexcept {
    if (auto dialog = static_cast<HWND>(GetPropW(owner, copy_dialog))) SendMessageW(dialog, WM_CLOSE, 0, 0);
}
bool matches_backup(const Backup& backup, const Path& path, const Report& copy) {
    return path == backup.path && copy.status == Integrity::valid && copy.paired &&
           copy.protocol == backup.source.protocol && copy.binding == backup.source.binding &&
           copy.prefix == backup.source.prefix;
}
void check_backup(HWND h, const Backup& backup, unsigned idle_minutes) {
    if (!path_confirm(h, backup.path, tr(Text::backup_done), Text::check_copy)) return;
    try {
        Journal copy(backup.path, ReadOnly::copy);
        require(matches_backup(backup, copy.directory(), copy.inspect(false)), "Journal integrity verification failed.");
        auto password = ask_passwords(h, IDD_PASSWORD, PasswordUse::backup);
        if (!password) return;
        Report report;
        auto reader = copy.unlock(password->current.view(), &report, false);
        password.reset();
        require(matches_backup(backup, copy.directory(), report), "Journal integrity verification failed.");
        CopyDialog dialog{backup, copy, reader, idle_minutes, GetTickCount64()};
        if (DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDD_COPY), h, copy_proc,
                            reinterpret_cast<LPARAM>(&dialog)) == -1) throw Error("Cannot display entry.");
    } catch (const Authentication&) { notice(h, tr(Text::copy_unlock_failed)); }
      catch (const FileError& e) {
        notice(h, tr(missing(e.code) && vacant_location(backup.path) ? Text::copy_missing : Text::copy_access));
    } catch (...) { notice(h, tr(Text::copy_failed)); }
}
} // namespace ej::gui
