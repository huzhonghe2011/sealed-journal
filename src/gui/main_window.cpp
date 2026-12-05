#include "main_window.hpp"
#include "dialogs.hpp"
#include "../journal/journal.hpp"
#include "../util/utf.hpp"
#include "../../resources/resource.h"
#include <memory>
#include <string>

namespace ej::gui {
namespace {
constexpr auto app_title = L"Encrypted Journal";
constexpr size_t page_size = 32;
void notice(HWND owner, const wchar_t* message) {
    MessageBoxW(owner, message, app_title, MB_OK | MB_ICONINFORMATION);
}
const wchar_t* status_name(Integrity s) {
    switch (s) {
    case Integrity::valid: return L"VALID";
    case Integrity::header: return L"INVALID FILE HEADER";
    case Integrity::malformed: return L"MALFORMED RECORD";
    case Integrity::truncated: return L"TRUNCATED";
    case Integrity::link: return L"BROKEN PREVIOUS HASH";
    case Integrity::hash: return L"BLOCK HASH MISMATCH";
    }
    return L"UNKNOWN";
}
struct Window {
    HWND h{}, editor{}, heading{}, seal{}, list{}, body{}, previous{}, next{}, status{};
    HFONT font{};
    Path directory;
    std::unique_ptr<Journal> journal;
    std::optional<Archive> archive; // Destroy before journal.
    std::vector<Cursor> pages;
    std::vector<Cursor> rows;
    Cursor after_page{};

    ~Window() { if (font) DeleteObject(font); }
    int px(int units) const { return MulDiv(units, static_cast<int>(GetDpiForWindow(h)), 96); }
    HWND control(const wchar_t* cls, const wchar_t* title, DWORD style, int id, DWORD ex = 0) {
        HWND child = CreateWindowExW(ex, cls, title, WS_CHILD | style, 0, 0, 1, 1, h,
                reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr), nullptr);
        if (!child) throw Error("Cannot create window control.");
        SendMessageW(child, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
        return child;
    }
    void init() {
        NONCLIENTMETRICSW metrics{};
        metrics.cbSize = sizeof(metrics);
        if (SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(metrics), &metrics, 0))
            font = CreateFontIndirectW(&metrics.lfMessageFont);
        heading = control(L"STATIC", L"Write a new entry", WS_VISIBLE, 0);
        const DWORD edit_style = ES_MULTILINE | ES_AUTOVSCROLL | ES_WANTRETURN | WS_VSCROLL | WS_TABSTOP;
        editor = control(L"EDIT", L"", edit_style, ID_EDITOR, WS_EX_CLIENTEDGE);
        SendMessageW(editor, EM_SETLIMITTEXT, max_text, 0);
        seal = control(L"BUTTON", L"Seal entry", WS_TABSTOP, ID_SEAL);
        previous = control(L"BUTTON", L"Previous", WS_TABSTOP, ID_PREV);
        next = control(L"BUTTON", L"Next", WS_TABSTOP, ID_NEXT);
        status = control(L"STATIC", L"Choose File > New journal or Open journal.", WS_VISIBLE, 0);
        mode();
    }
    void layout() {
        RECT r{};
        GetClientRect(h, &r);
        int m = px(16), top = px(44), footer = r.bottom - px(44);
        int width = std::max(1, static_cast<int>(r.right) - 2*m);
        int height = std::max(1, footer - top - px(10));
        MoveWindow(heading, m, px(12), width, px(24), TRUE);
        MoveWindow(editor, m, top, width, height, TRUE);
        int side = std::min(px(282), width/2);
        if (list) MoveWindow(list, m, top, side, height, TRUE);
        if (body) MoveWindow(body, m+side+px(8), top, width-side-px(8), height, TRUE);
        MoveWindow(status, m, footer+px(5), std::max(1, width-px(180)), px(30), TRUE);
        MoveWindow(seal, r.right-m-px(108), footer, px(108), px(30), TRUE);
        MoveWindow(previous, r.right-m-px(166), footer, px(80), px(30), TRUE);
        MoveWindow(next, r.right-m-px(80), footer, px(80), px(30), TRUE);
    }
    void mode() {
        const bool reading = archive.has_value();
        ShowWindow(editor, reading ? SW_HIDE : SW_SHOW); ShowWindow(seal, reading ? SW_HIDE : SW_SHOW);
        ShowWindow(previous, reading ? SW_SHOW : SW_HIDE); ShowWindow(next, reading ? SW_SHOW : SW_HIDE);
        EnableWindow(editor, journal != nullptr); EnableWindow(seal, journal != nullptr);
        SetWindowTextW(heading, reading ? L"Archive" : L"Write a new entry");
        auto menu = GetMenu(h);
        for (auto cmd : {ID_JOURNAL_NEW, ID_JOURNAL_VERIFY, ID_JOURNAL_ARCHIVE})
            EnableMenuItem(menu, cmd, MF_BYCOMMAND | (journal ? MF_ENABLED : MF_GRAYED));
        for (auto cmd : {ID_JOURNAL_LOCK, ID_SECURITY_CHANGE})
            EnableMenuItem(menu, cmd, MF_BYCOMMAND | (reading ? MF_ENABLED : MF_GRAYED));
        DrawMenuBar(h);
        layout();
    }
    void lock() {
        archive.reset();
        if (body) { erase_control(body); DestroyWindow(body); body = nullptr; }
        if (list) { SendMessageW(list, LB_RESETCONTENT, 0, 0); DestroyWindow(list); list = nullptr; }
        pages.clear(); rows.clear(); after_page = {};
        SetWindowTextW(status, journal ? L"Locked. Ready to write." : L"Choose File > New journal or Open journal.");
        mode();
        if (journal) SetFocus(editor);
    }
    bool discard_allowed() const {
        return GetWindowTextLengthW(editor) == 0 || MessageBoxW(h, L"Discard the unsealed draft?",
                app_title, MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) == IDYES;
    }
    void choose(bool create) {
        auto target = choose_journal(h, create);
        if (!target) return;
        const bool same = journal && !create && std::filesystem::equivalent(directory, *target);
        if (!same && !discard_allowed()) return;
        if (create) {
            auto pw = ask_passwords(h, IDD_CREATE);
            if (!pw) return;
            Journal::create(*target, pw->replacement.view());
        }
        if (same) {
            lock(); journal.reset(); mode();
        }
        auto opened = std::make_unique<Journal>(*target);
        lock();
        journal = std::move(opened);
        directory = *target;
        if (!same) erase_control(editor);
        lock();
        const auto title = std::wstring(app_title) + L"  |  " + directory.filename().wstring();
        SetWindowTextW(h, title.c_str());
    }
    void show_selected() {
        erase_control(body);
        auto index = SendMessageW(list, LB_GETCURSEL, 0, 0);
        if (index == LB_ERR) return;
        auto at = rows.at(static_cast<size_t>(index));
        auto entry = archive->read(at);
        require(entry.has_value(), "Missing entry.");
        auto wide = to_wide(entry->text());
        if (!SetWindowTextW(body, wide_data(wide))) throw Error("Cannot display entry.");
    }
    void page() {
        erase_control(body);
        SendMessageW(list, LB_RESETCONTENT, 0, 0);
        rows.clear();
        Cursor at = pages.back();
        while (rows.size() < page_size) {
            auto start = at;
            auto entry = archive->read(at);
            if (!entry) break;
            auto date = display_stamp(entry->stamp());
            auto added = SendMessageW(list, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(date.c_str()));
            sodium_memzero(date.data(), date.size() * sizeof(wchar_t));
            if (added == LB_ERR || added == LB_ERRSPACE) throw Error("Cannot display archive page.");
            rows.push_back(start);
        }
        after_page = at;
        EnableWindow(previous, pages.size() > 1); EnableWindow(next, at.offset < archive->end());
        if (!rows.empty()) {
            SendMessageW(list, LB_SETCURSEL, 0, 0);
            show_selected();
        }
        auto label = rows.empty() ? std::wstring(L"No entries.") :
              L"Entries " + std::to_wstring(pages.back().count+1) + L" – " + std::to_wstring(at.count);
        SetWindowTextW(status, label.c_str());
    }
    void open_archive() {
        if (!journal || archive) return;
        auto passwords = ask_passwords(h, IDD_PASSWORD);
        if (!passwords) return;
        archive.emplace(journal->unlock(passwords->current.view()));
        passwords.reset();
        try {
            list = control(L"LISTBOX", L"", WS_VISIBLE | WS_VSCROLL | WS_TABSTOP | LBS_NOTIFY |
                           LBS_NOINTEGRALHEIGHT, ID_LIST, WS_EX_CLIENTEDGE);
            body = control(L"EDIT", L"", WS_VISIBLE | WS_TABSTOP | WS_VSCROLL | ES_MULTILINE |
                           ES_AUTOVSCROLL | ES_READONLY, ID_BODY, WS_EX_CLIENTEDGE);
            pages.push_back(Cursor{}); mode(); page(); SetFocus(list);
        } catch (...) { lock(); throw; }
    }
    void command(int id, unsigned notification) {
        switch (id) {
        case ID_FILE_NEW: choose(true); break;
        case ID_FILE_OPEN: choose(false); break;
        case ID_FILE_EXIT: SendMessageW(h, WM_CLOSE, 0, 0); break;
        case ID_JOURNAL_NEW:
            if (!archive) {
                if (!discard_allowed()) return;
                erase_control(editor);
            }
            lock(); break;
        case ID_SEAL: {
            if (!journal || archive) return;
            auto text = read_control(editor, max_text);
            journal->append(text.view(), current_stamp()); text.clear(); erase_control(editor);
            SetWindowTextW(status, L"Entry sealed successfully."); SetFocus(editor); break;
        }
        case ID_EDITOR:
            if (notification == EN_MAXTEXT) SetWindowTextW(status, L"Editor limit reached. Review your draft.");
            break;
        case ID_JOURNAL_VERIFY: {
            if (!journal) return;
            auto report = journal->verify();
            std::wstring msg = L"Verified blocks: " + std::to_wstring(report.prefix.count);
            if (report.status == Integrity::valid) msg += L"\nStructure: VALID\nHash chain: VALID";
            else msg += L"\nJournal integrity verification failed.\nFirst failure: " +
                    std::wstring(status_name(report.status)) + L"\nByte offset: " + std::to_wstring(report.error_offset);
            notice(h, msg.c_str()); break;
        }
        case ID_JOURNAL_ARCHIVE: open_archive(); break;
        case ID_JOURNAL_LOCK: lock(); break;
        case ID_SECURITY_CHANGE: {
            if (!archive) return;
            auto pw = ask_passwords(h, IDD_CHANGE);
            if (!pw) return;
            archive->change_password(pw->current.view(), pw->replacement.view());
            pw.reset(); lock(); notice(h, L"Password changed. Archive locked."); break;
        }
        case ID_LIST: case ID_PREV: case ID_NEXT:
            if (!archive) return;
            try {
                if (id == ID_LIST && notification == LBN_SELCHANGE) show_selected();
                if (id == ID_PREV && pages.size() > 1) { pages.pop_back(); page(); }
                if (id == ID_NEXT && after_page.offset < archive->end()) { pages.push_back(after_page); page(); }
            } catch (...) { lock(); throw; }
            break;
        case ID_HELP_ABOUT:
            notice(h, L"Encrypted Hash-Chained Journal\nFormat version 1\n\nWrite while locked. Unlock to read history."); break;
        }
    }
};
LRESULT CALLBACK proc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    auto* w = reinterpret_cast<Window*>(GetWindowLongPtrW(h, GWLP_USERDATA));
    if (msg == WM_NCCREATE) {
        w = static_cast<Window*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
        w->h = h;
        SetWindowLongPtrW(h, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(w));
    }
    if (!w) return DefWindowProcW(h, msg, wp, lp);
    try {
        switch (msg) {
        case WM_CREATE: w->init(); return 0;
        case WM_GETMINMAXINFO: {
            auto* info = reinterpret_cast<MINMAXINFO*>(lp);
            info->ptMinTrackSize = {w->px(540), w->px(350)}; return 0;
        }
        case WM_SIZE: if (w->editor) w->layout(); return 0;
        case WM_COMMAND: w->command(LOWORD(wp), HIWORD(wp)); return 0;
        case WM_CLOSE:
            if (w->discard_allowed()) { w->lock(); erase_control(w->editor); DestroyWindow(h); } return 0;
        case WM_DESTROY: w->archive.reset(); PostQuitMessage(0); return 0;
        }
    } catch (const Authentication&) { show_error(h, "Unable to unlock journal."); }
      catch (const Error& err) { show_error(h, err.what()); }
      catch (...) { show_error(h, "Operation failed. Check storage access and available memory."); }
    if (msg == WM_CREATE) return -1;
    return DefWindowProcW(h, msg, wp, lp);
}
}
int run(HINSTANCE instance, int show) {
    WNDCLASSW cls{};
    cls.lpfnWndProc = proc; cls.hInstance = instance; cls.lpszClassName = L"EncryptedJournalWindow1";
    cls.lpszMenuName = MAKEINTRESOURCEW(IDR_MENU); cls.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    cls.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW+1);
    if (!RegisterClassW(&cls)) throw Error("Window registration failed.");
    Window state;
    HWND hwnd = CreateWindowExW(WS_EX_CONTROLPARENT, cls.lpszClassName, app_title, WS_OVERLAPPEDWINDOW,
            CW_USEDEFAULT, CW_USEDEFAULT, 880, 610, nullptr, nullptr, instance, &state);
    if (!hwnd) throw Error("Window creation failed.");
    ShowWindow(hwnd, show); UpdateWindow(hwnd);
    MSG msg{};
    BOOL result{};
    while ((result = GetMessageW(&msg, nullptr, 0, 0)) > 0) {
        if (!IsDialogMessageW(hwnd, &msg)) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    }
    return result < 0 ? 1 : static_cast<int>(msg.wParam);
}
} // namespace ej::gui
