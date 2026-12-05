#include "main_window.hpp"
#include "dialogs.hpp"
#include "../journal/journal.hpp"
#include "../util/utf.hpp"
#include "../../resources/resource.h"
#include <commctrl.h>
#include <wtsapi32.h>
#include <cwchar>
#include <memory>

namespace ej::gui {
namespace {
constexpr size_t page_size = 32;
constexpr UINT_PTR idle_timer = 1;
const wchar_t* label(Integrity status) {
    constexpr Text names[]{Text::valid, Text::header, Text::malformed, Text::truncated,
                           Text::link, Text::hash, Text::unsupported};
    return tr(names[static_cast<size_t>(status)]);
}
const wchar_t* label(History status) {
    constexpr Text names[]{Text::unchecked, Text::no_baseline, Text::matched, Text::extended,
                           Text::rollback, Text::replaced, Text::fork, Text::identity, Text::unavailable};
    return tr(names[static_cast<size_t>(status)]);
}
void require_valid_target(const Report& report) {
    if (report.status == Integrity::unsupported) throw Unsupported("Unsupported journal version or algorithm.");
    require(report.status == Integrity::valid, "Journal integrity verification failed.");
}
std::wstring display_path(const Path& path) {
    const auto& name = path.native();
    if (name.starts_with(L"\\\\?\\UNC\\")) return L"\\\\" + name.substr(8);
    if (name.starts_with(L"\\\\?\\")) return name.substr(4);
    return name;
}
void add_item(HMENU menu, int id, Text label) {
    if (!AppendMenuW(menu, MF_STRING, id, tr(label))) throw Error("Cannot create window control.");
}
HMENU add_menu(HMENU root, Text label) {
    HMENU menu = CreatePopupMenu();
    if (!menu) throw Error("Cannot create window control.");
    if (!AppendMenuW(root, MF_POPUP, reinterpret_cast<UINT_PTR>(menu), tr(label))) {
        DestroyMenu(menu);
        throw Error("Cannot create window control.");
    }
    return menu;
}
struct IdleItem { int id; unsigned minutes; Text label; };
constexpr IdleItem idle_items[]{{ID_IDLE_0, 0, Text::idle_off}, {ID_IDLE_1, 1, Text::idle_1},
    {ID_IDLE_5, 5, Text::idle_5}, {ID_IDLE_10, 10, Text::idle_10}, {ID_IDLE_30, 30, Text::idle_30}};
struct Busy {
    bool& flag;
    explicit Busy(bool& value) : flag(value) { flag = true; }
    ~Busy() { flag = false; }
};
struct Dropped {
    HDROP handle;
    ~Dropped() { if (handle) DragFinish(handle); }
};
struct Row { Cursor start; Secret date; };

struct Window {
    HWND h{}, editor{}, heading{}, seal{}, list{}, body{}, previous{}, next{}, mode_line{}, status{}, trust_line{};
    HFONT font{};
    Config config;
    Preferences preferences = config.load(system_language());
    std::unique_ptr<Journal> journal;
    std::optional<Archive> archive; // Destroy before journal.
    std::vector<Cursor> pages;
    std::vector<Row> rows;
    Cursor after_page{};
    Report last{};
    Text auth = Text::auth_none;
    bool busy = false, registered = false, timer = false;
    ULONGLONG last_input = 0;

    ~Window() { if (font) DeleteObject(font); }
    int px(int units) const { return MulDiv(units, static_cast<int>(GetDpiForWindow(h)), 96); }
    bool has_draft() const { return editor && GetWindowTextLengthW(editor) != 0; }
    HWND control(const wchar_t* cls, DWORD style, int id, DWORD ex = 0) {
        HWND child = CreateWindowExW(ex, cls, L"", WS_CHILD | style, 0, 0, 1, 1, h,
                reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr), nullptr);
        if (!child) throw Error("Cannot create window control.");
        SendMessageW(child, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
        return child;
    }
    void scale_font() {
        NONCLIENTMETRICSW metrics{};
        metrics.cbSize = sizeof(metrics);
        HFONT replacement = nullptr;
        if (SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS, sizeof(metrics), &metrics, 0, GetDpiForWindow(h)))
            replacement = CreateFontIndirectW(&metrics.lfMessageFont);
        if (!replacement) return;
        for (auto child : {editor, heading, seal, list, body, previous, next, mode_line, status, trust_line}) {
            if (child) SendMessageW(child, WM_SETFONT, reinterpret_cast<WPARAM>(replacement), TRUE);
        }
        if (list) SendMessageW(list, LB_SETITEMHEIGHT, 0, px(23));
        if (font) DeleteObject(font);
        font = replacement;
    }
    void build_menu() {
        using Menu = std::unique_ptr<std::remove_pointer_t<HMENU>, decltype(&DestroyMenu)>;
        Menu menu(CreateMenu(), DestroyMenu);
        if (!menu) throw Error("Cannot create window control.");
        auto file = add_menu(menu.get(), Text::file);
        add_item(file, ID_FILE_NEW, Text::new_journal);
        add_item(file, ID_FILE_OPEN, Text::open_journal);
        add_item(file, ID_FILE_CLOSE, Text::close_journal);
        add_item(file, ID_FILE_BACKUP, Text::backup);
        AppendMenuW(file, MF_SEPARATOR, 0, nullptr);
        add_item(file, ID_FILE_EXIT, Text::exit);

        auto history = add_menu(menu.get(), Text::journal);
        add_item(history, ID_JOURNAL_NEW, Text::write);
        add_item(history, ID_JOURNAL_ARCHIVE, Text::open_archive);
        add_item(history, ID_JOURNAL_VERIFY, Text::verify);
        add_item(history, ID_JOURNAL_LOCK, Text::lock);

        auto security = add_menu(menu.get(), Text::security);
        add_item(security, ID_SECURITY_CHANGE, Text::change_password);
        add_item(security, ID_SECURITY_RESET, Text::reset);

        auto settings = add_menu(menu.get(), Text::settings);
        auto language = add_menu(settings, Text::language);
        if (!AppendMenuW(language, MF_STRING, ID_LANG_ZH, L"简体中文 (zh-CN)") ||
            !AppendMenuW(language, MF_STRING, ID_LANG_EN, L"English (en-US)"))
            throw Error("Cannot create window control.");
        auto idle = add_menu(settings, Text::idle);
        for (const auto& item : idle_items) add_item(idle, item.id, item.label);
        add_item(settings, ID_LOCK_SESSION, Text::session);
        add_item(settings, ID_LOCK_SUSPEND, Text::suspend);
        add_item(settings, ID_WINDOW_PLACEMENT, Text::placement);
        add_item(add_menu(menu.get(), Text::help), ID_HELP_ABOUT, Text::about);

        const auto old = GetMenu(h);
        if (!SetMenu(h, menu.get())) throw Error("Cannot create window control.");
        menu.release();
        if (old) DestroyMenu(old);
    }
    void init() {
        scale_font();
        heading = control(L"STATIC", WS_VISIBLE, 0);
        const DWORD edit_style = ES_MULTILINE | ES_AUTOVSCROLL | ES_WANTRETURN | WS_VSCROLL | WS_TABSTOP;
        editor = control(L"EDIT", edit_style, ID_EDITOR, WS_EX_CLIENTEDGE);
        SendMessageW(editor, EM_SETLIMITTEXT, max_text, 0);
        seal = control(L"BUTTON", WS_TABSTOP, ID_SEAL);
        previous = control(L"BUTTON", WS_TABSTOP, ID_PREV);
        next = control(L"BUTTON", WS_TABSTOP, ID_NEXT);
        mode_line = control(L"STATIC", WS_VISIBLE | SS_ENDELLIPSIS | SS_NOPREFIX, 0);
        status = control(L"STATIC", WS_VISIBLE | SS_ENDELLIPSIS | SS_NOPREFIX, 0);
        trust_line = control(L"STATIC", WS_VISIBLE | SS_ENDELLIPSIS | SS_NOPREFIX, 0);
        registered = WTSRegisterSessionNotification(h, NOTIFY_FOR_THIS_SESSION);
        DragAcceptFiles(h, TRUE);
        build_menu();
        refresh();
    }
    void layout() {
        RECT r{};
        GetClientRect(h, &r);
        int m = px(16), top = px(44), footer = r.bottom - px(104);
        int width = std::max(1, static_cast<int>(r.right) - 2 * m);
        int height = std::max(1, footer - top - px(8));
        MoveWindow(heading, m, px(12), width, px(25), TRUE);
        MoveWindow(editor, m, top, width, height, TRUE);
        int side = std::min(px(270), width / 2);
        if (list) MoveWindow(list, m, top, side, height, TRUE);
        if (body) MoveWindow(body, m + side + px(8), std::max(top, 0), std::max(1, width - side - px(8)), height, TRUE);
        MoveWindow(seal, r.right - m - px(156), footer, px(156), px(30), TRUE);
        MoveWindow(previous, r.right - m - px(200), footer, px(94), px(30), TRUE);
        MoveWindow(next, r.right - m - px(94), footer, px(94), px(30), TRUE);
        MoveWindow(mode_line, m, footer + px(36), width, px(21), TRUE);
        MoveWindow(status, m, footer + px(57), width, px(21), TRUE);
        MoveWindow(trust_line, m, footer + px(78), width, px(21), TRUE);
    }
    void status_text() {
        if (!journal) {
            SetWindowTextW(mode_line, tr(Text::no_archive));
            SetWindowTextW(status, has_draft() ? tr(Text::draft) : L"");
            SetWindowTextW(trust_line, L"");
            return;
        }
        auto name = display_path(journal->directory().filename());
        if (name.empty()) name = display_path(journal->directory());
        auto mode = std::wstring(tr(archive ? Text::unlocked : Text::locked)) + L"  |  " +
                    tr(has_draft() ? Text::draft : Text::empty_draft);
        if (journal->uncertain()) mode += std::wstring(L"  |  ") + tr(Text::uncertain);
        else if (!journal->writable() || !trusted_for_write(last.history))
            mode += std::wstring(L"  |  ") + tr(Text::read_only);
        if (archive) {
            mode += L"  |  ";
            if (rows.empty()) mode += tr(Text::no_entries);
            else mode += tr(Text::entries) + std::to_wstring(pages.back().count + 1) + L"–" +
                         std::to_wstring(after_page.count);
        }
        mode += L"  |  " + name;
        const auto checks = std::wstring(tr(Text::public_chain)) + L": " + label(last.status) + L"  |  " +
                            tr(Text::authenticated) + L": " + tr(auth);
        const auto history = std::wstring(tr(Text::history)) + L": " + label(last.history);
        SetWindowTextW(mode_line, mode.c_str());
        SetWindowTextW(status, checks.c_str());
        SetWindowTextW(trust_line, history.c_str());
    }
    bool can_seal() const {
        return journal && journal->writable() && !journal->uncertain() && has_draft() &&
               last.status == Integrity::valid && trusted_for_write(last.history);
    }
    void refresh() {
        const bool reading = archive.has_value();
        ShowWindow(editor, reading ? SW_HIDE : SW_SHOW);
        ShowWindow(seal, reading ? SW_HIDE : SW_SHOW);
        ShowWindow(previous, reading ? SW_SHOW : SW_HIDE);
        ShowWindow(next, reading ? SW_SHOW : SW_HIDE);
        if (!editor && journal) {
            editor = control(L"EDIT", ES_MULTILINE | ES_AUTOVSCROLL | ES_WANTRETURN | WS_VSCROLL | WS_TABSTOP,
                             ID_EDITOR, WS_EX_CLIENTEDGE);
            SendMessageW(editor, EM_SETLIMITTEXT, max_text, 0);
            ShowWindow(editor, reading ? SW_HIDE : SW_SHOW);
        }
        EnableWindow(editor, journal != nullptr);
        EnableWindow(seal, can_seal());
        SetWindowTextW(heading, tr(reading ? Text::heading_read : Text::heading_write));
        SetWindowTextW(seal, tr(Text::seal));
        SetWindowTextW(previous, tr(Text::previous));
        SetWindowTextW(next, tr(Text::next));
        std::wstring title = tr(Text::title);
        if (journal) title += L"  |  " + display_path(journal->directory());
        SetWindowTextW(h, title.c_str());
        auto menu = GetMenu(h);
        for (auto cmd : {ID_FILE_CLOSE, ID_FILE_BACKUP, ID_JOURNAL_NEW, ID_JOURNAL_VERIFY, ID_JOURNAL_ARCHIVE,
                         ID_SECURITY_RESET})
            EnableMenuItem(menu, cmd, MF_BYCOMMAND | (journal ? MF_ENABLED : MF_GRAYED));
        EnableMenuItem(menu, ID_JOURNAL_LOCK, MF_BYCOMMAND | (reading ? MF_ENABLED : MF_GRAYED));
        const bool change = reading && journal->writable() && !journal->uncertain() && trusted_for_write(last.history);
        EnableMenuItem(menu, ID_SECURITY_CHANGE, MF_BYCOMMAND | (change ? MF_ENABLED : MF_GRAYED));
        CheckMenuItem(menu, ID_LANG_EN, MF_BYCOMMAND |
                      (preferences.language == Language::english ? MF_CHECKED : MF_UNCHECKED));
        CheckMenuItem(menu, ID_LANG_ZH, MF_BYCOMMAND |
                      (preferences.language == Language::chinese ? MF_CHECKED : MF_UNCHECKED));
        for (const auto& item : idle_items)
            CheckMenuItem(menu, item.id, MF_BYCOMMAND |
                          (preferences.idle_minutes == item.minutes ? MF_CHECKED : MF_UNCHECKED));
        CheckMenuItem(menu, ID_LOCK_SESSION, MF_BYCOMMAND | (preferences.lock_session ? MF_CHECKED : MF_UNCHECKED));
        CheckMenuItem(menu, ID_LOCK_SUSPEND, MF_BYCOMMAND | (preferences.lock_suspend ? MF_CHECKED : MF_UNCHECKED));
        CheckMenuItem(menu, ID_WINDOW_PLACEMENT, MF_BYCOMMAND | (preferences.remember_placement ? MF_CHECKED : MF_UNCHECKED));
        DrawMenuBar(h);
        layout();
        status_text();
    }
    void clear_page() noexcept {
        erase_control(body);
        if (list) SendMessageW(list, LB_RESETCONTENT, 0, 0);
        rows.clear(); // Secret dates are freed and wiped.
    }
    void clear_reading() noexcept {
        archive.reset();
        clear_page();
        if (body) { DestroyWindow(body); body = nullptr; }
        if (list) { DestroyWindow(list); list = nullptr; }
        pages.clear();
        after_page = {};
        auth = Text::auth_none;
        if (timer) { KillTimer(h, idle_timer); timer = false; }
    }
    void lock() {
        clear_reading();
        refresh();
        if (journal && IsWindowEnabled(h)) SetFocus(editor);
    }
    void system_lock() {
        cancel_passwords(h);
        if (archive) lock();
    }
    bool discard_allowed() {
        return !has_draft() || confirm(h, tr(Text::discard_prompt), Text::discard);
    }
    void clear_draft() noexcept {
        erase_control(editor);
        if (has_draft()) {
            // A committed draft must never become eligible for another append.
            DestroyWindow(editor);
            editor = nullptr;
        }
    }
    void save_draft() {
        if (!journal || !has_draft()) return;
        try {
            auto text = read_control(editor, max_text);
            last = journal->append(text.view(), current_stamp(), &last);
            text.clear();
        } catch (const HistoryBlocked& error) {
            last.history = error.status;
            refresh();
            throw;
        } catch (...) {
            refresh();
            throw;
        }
        // append has returned a durable commit. Clear before any status or UI work can fail.
        clear_draft();
    }
    void history_warning() noexcept {
        if (trusted_for_write(last.history)) return;
        try {
            const auto message = std::wstring(tr(Text::history)) + L": " + label(last.history) + L"\n\n" +
                                 tr(Text::history_warning);
            notice(h, message.c_str());
        } catch (...) { notice(h, tr(Text::history_warning)); }
    }
    void open_target(const Path& target, bool create = false) {
        if (!create && journal) {
            const auto resolved = resolved_directory(target);
            std::error_code ignored;
            if (resolved == journal->directory() || std::filesystem::equivalent(resolved, journal->directory(), ignored)) {
                if (journal->uncertain()) {
                    last = journal->recover();
                    refresh();
                    notice(h, tr(Text::recover));
                }
                SetFocus(archive ? list : editor);
                return;
            }
        }

        std::unique_ptr<Journal> candidate;
        Report staged;
        auto check = [&](bool update) {
            staged = candidate->inspect(update);
            require_valid_target(staged);
        };
        if (!create) {
            candidate = std::make_unique<Journal>(target);
            check(false);
        }
        const bool draft = has_draft(), original = journal != nullptr;
        const auto choice = draft ? ask_draft(h, original) : DraftChoice::discard;
        if (choice == DraftChoice::cancel) return;
        if (create) {
            auto password = ask_passwords(h, IDD_CREATE);
            if (!password) return;
            Journal::create(target, password->replacement.view());
            password.reset();
            candidate = std::make_unique<Journal>(target);
            check(false);
        }

        bool saved = false, checkpoint_failed = false;
        auto show_saved_failure = [&] {
            if (checkpoint_failed) notice(h, tr(Text::history_saved_failed));
        };
        try {
            finish_open(choice, original, [&] {
                save_draft();
                saved = true;
                checkpoint_failed = last.history == History::unavailable;
            }, [&] { check(true); }, [&] {
                clear_reading();
                if (!saved && draft) clear_draft();
                journal = std::move(candidate);
                last = staged;
            });
        } catch (const Error& error) {
            if (!saved) throw;
            refresh();
            show_saved_failure();
            const auto message = tr(Text::target_after_save) + error_text(error.what());
            notice(h, message.c_str());
            return;
        } catch (...) {
            if (!saved) throw;
            refresh();
            show_saved_failure();
            const auto message = std::wstring(tr(Text::target_after_save)) + tr(Text::unknown_error);
            notice(h, message.c_str());
            return;
        }
        refresh();
        show_saved_failure();
        history_warning();
        SetFocus(editor);
    }
    void show_selected() {
        erase_control(body);
        auto index = SendMessageW(list, LB_GETCURSEL, 0, 0);
        if (index == LB_ERR) return;
        auto at = rows.at(static_cast<size_t>(index)).start;
        auto entry = archive->read(at);
        require(entry.has_value(), "Missing entry.");
        auto wide = to_wide(entry->text());
        if (!SetWindowTextW(body, wide_data(wide))) throw Error("Cannot display entry.");
    }
    void page() {
        clear_page();
        Cursor at = pages.back();
        while (rows.size() < page_size) {
            auto start = at;
            auto entry = archive->read(at);
            if (!entry) break;
            rows.push_back({start, display_stamp(entry->stamp())});
            auto added = SendMessageW(list, LB_ADDSTRING, 0, 0);
            if (added == LB_ERR || added == LB_ERRSPACE) throw Error("Cannot display archive page.");
        }
        after_page = at;
        EnableWindow(previous, pages.size() > 1);
        EnableWindow(next, at.offset < archive->end());
        if (!rows.empty()) {
            SendMessageW(list, LB_SETCURSEL, 0, 0);
            show_selected();
        }
        auth = rows.empty() ? Text::auth_none : Text::authenticated_page;
        status_text();
    }
    void draw_date(const DRAWITEMSTRUCT& item) {
        const auto saved = SaveDC(item.hDC);
        if (saved == 0) return;
        const bool selected = (item.itemState & ODS_SELECTED) != 0;
        FillRect(item.hDC, &item.rcItem, GetSysColorBrush(selected ? COLOR_HIGHLIGHT : COLOR_WINDOW));
        if (item.itemID < rows.size()) {
            SetBkMode(item.hDC, TRANSPARENT);
            SetTextColor(item.hDC, GetSysColor(selected ? COLOR_HIGHLIGHTTEXT : COLOR_WINDOWTEXT));
            if (font) SelectObject(item.hDC, font);
            RECT rect = item.rcItem;
            rect.left += px(5);
            DrawTextW(item.hDC, wide_data(rows[item.itemID].date), -1, &rect,
                      DT_NOPREFIX | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
        }
        if (item.itemState & ODS_FOCUS) DrawFocusRect(item.hDC, &item.rcItem);
        RestoreDC(item.hDC, saved);
    }
    void reading_failed(Text result) {
        clear_reading();
        auth = result;
        refresh();
        SetFocus(editor);
    }
    void restart_timer() {
        if (timer) { KillTimer(h, idle_timer); timer = false; }
        last_input = GetTickCount64();
        if (!archive || !preferences.idle_minutes) return;
        timer = SetTimer(h, idle_timer, 1000, nullptr) != 0;
        if (!timer) { system_lock(); notice(h, tr(Text::timer_error)); }
    }
    void open_archive() {
        if (!journal || archive) return;
        if (preferences.lock_session && !registered) {
            registered = WTSRegisterSessionNotification(h, NOTIFY_FOR_THIS_SESSION);
            if (!registered) notice(h, tr(Text::session_error));
        }
        auto passwords = ask_passwords(h, IDD_PASSWORD);
        if (!passwords) return;
        try {
            archive.emplace(journal->unlock(passwords->current.view(), &last));
            passwords.reset();
            list = control(L"LISTBOX", WS_VISIBLE | WS_VSCROLL | WS_TABSTOP | LBS_NOTIFY |
                           LBS_OWNERDRAWFIXED | LBS_NOINTEGRALHEIGHT, ID_LIST, WS_EX_CLIENTEDGE);
            body = control(L"EDIT", WS_VISIBLE | WS_TABSTOP | WS_VSCROLL | ES_MULTILINE |
                           ES_AUTOVSCROLL | ES_READONLY, ID_BODY, WS_EX_CLIENTEDGE);
            SendMessageW(body, EM_SETLIMITTEXT, max_text, 0);
            pages.push_back(Cursor{});
            page();
            refresh();
            SetFocus(list);
            restart_timer();
        } catch (const EntryAuthentication&) {
            passwords.reset();
            reading_failed(Text::auth_failed);
            throw;
        } catch (...) {
            passwords.reset();
            reading_failed(Text::auth_none);
            throw;
        }
        if (archive && !archive->memory_locked()) notice(h, tr(Text::memory_unlocked));
        if (archive) history_warning();
    }
    void verify() {
        last = journal->verify();
        auto message = std::wstring(tr(Text::blocks)) + std::to_wstring(last.prefix.count) + L"\n" +
                       tr(Text::public_chain) + L": " + label(last.status);
        if (last.status != Integrity::valid) {
            clear_reading();
            message += std::wstring(L"\n") + tr(Text::first_error) + std::to_wstring(last.error_offset);
        }
        message += std::wstring(L"\n") + tr(Text::authenticated) + L": " + tr(auth) + L"\n" +
                   tr(Text::history) + L": " + label(last.history);
        if (!trusted_for_write(last.history)) message += std::wstring(L"\n\n") + tr(Text::history_warning);
        refresh();
        notice(h, message.c_str());
    }
    void reset_history() {
        auto checked = journal->inspect();
        require_valid_target(checked);
        if (checked.history == History::matched) { notice(h, tr(Text::present_baseline)); return; }
        auto message = std::wstring(tr(Text::history_reset)) + L"\n\n" +
                       journal->directory().filename().wstring() + L"\n" + tr(Text::blocks) +
                       std::to_wstring(checked.prefix.count) + L"\n" + tr(Text::history) + L": " +
                       label(checked.history);
        if (!confirm(h, message.c_str(), Text::history_reset_button)) return;
        last = journal->reset_history(checked);
        refresh();
        notice(h, tr(Text::history_reset_done));
    }
    void persist() {
        if (!config.save(preferences)) notice(h, tr(Text::config_error));
    }
    bool settings(int id) {
        if (id == ID_LANG_EN || id == ID_LANG_ZH) {
            preferences.language = id == ID_LANG_ZH ? Language::chinese : Language::english;
            set_language(preferences.language);
            build_menu();
        } else if (id == ID_LOCK_SESSION) preferences.lock_session = !preferences.lock_session;
        else if (id == ID_LOCK_SUSPEND) preferences.lock_suspend = !preferences.lock_suspend;
        else if (id == ID_WINDOW_PLACEMENT) {
            preferences.remember_placement = !preferences.remember_placement;
            if (!preferences.remember_placement) preferences.placement.reset();
            else remember_bounds();
        } else {
            const auto item = std::find_if(std::begin(idle_items), std::end(idle_items),
                                           [id](const auto& candidate) { return candidate.id == id; });
            if (item == std::end(idle_items)) return false;
            preferences.idle_minutes = item->minutes;
            restart_timer();
        }
        refresh();
        persist();
        return true;
    }
    void remember_bounds() {
        if (!preferences.remember_placement || IsIconic(h)) return;
        preferences.maximized = IsZoomed(h);
        if (!preferences.maximized) {
            RECT rect{};
            if (GetWindowRect(h, &rect)) preferences.placement = rect;
        }
    }
    int restore_bounds(int show) {
        if (!preferences.remember_placement || !preferences.placement) return show;
        auto rect = *preferences.placement;
        MONITORINFO info{};
        info.cbSize = sizeof(info);
        if (!GetMonitorInfoW(MonitorFromRect(&rect, MONITOR_DEFAULTTONEAREST), &info)) return show;
        const auto& work = info.rcWork;
        const LONG width = std::clamp(rect.right - rect.left, 240L, std::max(240L, work.right - work.left));
        const LONG height = std::clamp(rect.bottom - rect.top, 180L, std::max(180L, work.bottom - work.top));
        const LONG x = std::clamp(rect.left, work.left, std::max(work.left, work.right - width));
        const LONG y = std::clamp(rect.top, work.top, std::max(work.top, work.bottom - height));
        const bool maximized = preferences.maximized;
        SetWindowPos(h, nullptr, x, y, width, height, SWP_NOZORDER | SWP_NOACTIVATE);
        return maximized ? SW_SHOWMAXIMIZED : show;
    }
    void close_journal() {
        if (!discard_allowed()) return;
        clear_reading();
        clear_draft();
        journal.reset();
        last = {};
        refresh();
    }
    void exit() {
        if (!discard_allowed()) return;
        clear_reading();
        clear_draft();
        remember_bounds();
        persist();
        DestroyWindow(h);
    }
    void command(int id, unsigned notification) {
        if (settings(id)) return;
        switch (id) {
        case ID_FILE_NEW: case ID_FILE_OPEN: {
            const bool create = id == ID_FILE_NEW;
            if (auto target = choose_journal(h, create ? Picker::create : Picker::open))
                open_target(*target, create);
            break;
        }
        case ID_FILE_CLOSE: close_journal(); break;
        case ID_FILE_BACKUP:
            if (journal && confirm(h, tr(Text::backup_warning), Text::backup_button)) {
                if (auto target = choose_journal(h, Picker::backup)) {
                    journal->backup(*target);
                    notice(h, tr(Text::backup_done));
                }
            }
            break;
        case ID_FILE_EXIT: exit(); break;
        case ID_JOURNAL_NEW: case ID_JOURNAL_LOCK: lock(); break;
        case ID_SEAL:
            if (!journal || archive || !has_draft()) return;
            save_draft();
            refresh();
            if (last.history == History::unavailable) notice(h, tr(Text::history_saved_failed));
            SetFocus(editor);
            break;
        case ID_EDITOR:
            if (notification == EN_CHANGE) {
                EnableWindow(seal, can_seal());
                status_text();
            }
            if (notification == EN_MAXTEXT) notice(h, tr(Text::limit));
            break;
        case ID_JOURNAL_VERIFY: if (journal) verify(); break;
        case ID_JOURNAL_ARCHIVE: open_archive(); break;
        case ID_SECURITY_RESET: if (journal) reset_history(); break;
        case ID_SECURITY_CHANGE: {
            if (!archive) return;
            auto pw = ask_passwords(h, IDD_CHANGE);
            if (!pw || !archive) return;
            try { archive->change_password(pw->current.view(), pw->replacement.view()); }
            catch (const HistoryBlocked& error) {
                pw.reset();
                last.history = error.status;
                lock();
                throw;
            } catch (...) { pw.reset(); lock(); throw; }
            pw.reset();
            lock();
            notice(h, tr(Text::password_done));
            break;
        }
        case ID_LIST: case ID_PREV: case ID_NEXT:
            if (!archive) return;
            try {
                if (id == ID_LIST && notification == LBN_SELCHANGE) show_selected();
                if (id == ID_PREV && pages.size() > 1) { pages.pop_back(); page(); }
                if (id == ID_NEXT && after_page.offset < archive->end()) { pages.push_back(after_page); page(); }
            } catch (const EntryAuthentication&) { reading_failed(Text::auth_failed); throw; }
              catch (...) { reading_failed(Text::auth_none); throw; }
            break;
        case ID_HELP_ABOUT: notice(h, tr(Text::about_text)); break;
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
            info->ptMinTrackSize = {w->px(640), w->px(370)}; return 0;
        }
        case WM_SIZE: if (w->editor) w->layout(); return 0;
        case WM_WINDOWPOSCHANGED:
            if (IsWindowVisible(h)) w->remember_bounds();
            break; // DefWindowProc sends WM_SIZE and WM_MOVE.
        case WM_DPICHANGED: {
            const auto& r = *reinterpret_cast<const RECT*>(lp);
            SetWindowPos(h, nullptr, r.left, r.top, r.right - r.left, r.bottom - r.top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
            w->scale_font();
            w->layout();
            return 0;
        }
        case WM_MEASUREITEM: {
            auto& item = *reinterpret_cast<MEASUREITEMSTRUCT*>(lp);
            if (item.CtlID == ID_LIST) { item.itemHeight = w->px(23); return TRUE; }
            break;
        }
        case WM_DRAWITEM:
            if (wp == ID_LIST) { w->draw_date(*reinterpret_cast<const DRAWITEMSTRUCT*>(lp)); return TRUE; }
            break;
        case WM_COMMAND:
            if (!w->busy) { Busy scope(w->busy); w->command(LOWORD(wp), HIWORD(wp)); }
            return 0;
        case WM_DROPFILES: {
            Dropped drop{reinterpret_cast<HDROP>(wp)};
            if (w->busy || !IsWindowEnabled(h)) return 0;
            Busy scope(w->busy);
            auto target = drop_directory(drop.handle);
            DragFinish(std::exchange(drop.handle, nullptr));
            if (target.empty()) notice(h, tr(Text::multiple_drop));
            else w->open_target(target);
            return 0;
        }
        case WM_WTSSESSION_CHANGE:
            if (w->preferences.lock_session && (wp == WTS_SESSION_LOCK || wp == WTS_SESSION_LOGOFF ||
                wp == WTS_CONSOLE_DISCONNECT || wp == WTS_REMOTE_DISCONNECT)) w->system_lock();
            return 0;
        case WM_POWERBROADCAST:
            if (w->preferences.lock_suspend && (wp == PBT_APMSUSPEND || wp == PBT_APMRESUMEAUTOMATIC))
                w->system_lock();
            return TRUE;
        case WM_TIMER:
            if (wp == idle_timer && w->archive &&
                GetTickCount64() - w->last_input >= w->preferences.idle_minutes * 60000ULL)
                w->system_lock();
            return 0;
        case WM_CLOSE:
            if (!w->busy) { Busy scope(w->busy); w->exit(); }
            return 0;
        case WM_QUERYENDSESSION: w->system_lock(); return TRUE;
        case WM_ENDSESSION:
            if (wp) {
                w->clear_reading();
                erase_control(w->editor);
                w->remember_bounds();
                w->config.save(w->preferences);
            }
            return 0;
        case WM_DESTROY:
            if (w->registered) WTSUnRegisterSessionNotification(h);
            DragAcceptFiles(h, FALSE);
            w->clear_reading();
            erase_control(w->editor);
            PostQuitMessage(0);
            return 0;
        }
    } catch (const Authentication&) { notice(h, tr(Text::unable_unlock)); }
      catch (const HistoryBlocked&) { w->history_warning(); }
      catch (const Error& err) { show_error(h, err.what()); }
      catch (...) { notice(h, tr(Text::unknown_error)); }
    if (msg == WM_CREATE) return -1;
    if (msg == WM_COMMAND || msg == WM_DROPFILES) return 0;
    return DefWindowProcW(h, msg, wp, lp);
}
bool shortcut(HWND window, const MSG& message) {
    if (message.message != WM_KEYDOWN || !(GetKeyState(VK_CONTROL) & 0x8000) ||
        (GetKeyState(VK_MENU) & 0x8000) || (GetKeyState(VK_SHIFT) & 0x8000)) return false;
    int command;
    switch (message.wParam) {
    case 'O': command = ID_FILE_OPEN; break;
    case 'S': command = ID_SEAL; break;
    case 'N': command = ID_JOURNAL_NEW; break;
    case 'L': command = ID_JOURNAL_LOCK; break;
    default: return false;
    }
    if (!(message.lParam & (1LL << 30))) SendMessageW(window, WM_COMMAND, command, 0);
    return true;
}
}
int run(HINSTANCE instance, int show) {
    Window state;
    set_language(state.preferences.language);
    WNDCLASSW cls{};
    cls.lpfnWndProc = proc; cls.hInstance = instance; cls.lpszClassName = L"EncryptedJournalWindow1";
    cls.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    cls.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
    if (!RegisterClassW(&cls)) throw Error("Window registration failed.");
    HWND hwnd = CreateWindowExW(WS_EX_CONTROLPARENT, cls.lpszClassName, tr(Text::title), WS_OVERLAPPEDWINDOW,
            CW_USEDEFAULT, CW_USEDEFAULT, 880, 610, nullptr, nullptr, instance, &state);
    if (!hwnd) throw Error("Window creation failed.");
    ShowWindow(hwnd, state.restore_bounds(show));
    state.remember_bounds();
    UpdateWindow(hwnd);
    MSG msg{};
    BOOL result{};
    while ((result = GetMessageW(&msg, nullptr, 0, 0)) > 0) {
        const bool input = (msg.message >= WM_KEYFIRST && msg.message <= WM_KEYLAST) ||
                           (msg.message >= WM_MOUSEFIRST && msg.message <= WM_MOUSELAST);
        if (input) state.last_input = GetTickCount64();
        if (!shortcut(hwnd, msg) && !IsDialogMessageW(hwnd, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    if (IsWindow(hwnd)) DestroyWindow(hwnd);
    return result < 0 ? 1 : static_cast<int>(msg.wParam);
}
} // namespace ej::gui
