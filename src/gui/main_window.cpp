#include "main_window.hpp"
#include "tools.hpp"
#include "reading.hpp"
#include "../journal/migration.hpp"
#include "../util/utf.hpp"
#include "../../resources/resource.h"
#include <commctrl.h>
#include <shlobj.h>
#include <windowsx.h>
#include <wtsapi32.h>
#include <cwchar>
#include <memory>

namespace ej::gui {
namespace {
constexpr UINT_PTR idle_timer = 1;
void require_valid_target(const Report& report) {
    if (report.status == Integrity::unsupported) throw Unsupported("Unsupported journal version or algorithm.");
    if (report.status == Integrity::signature) throw Error("Invalid record signature.");
    if (report.status == Integrity::incomplete) throw Error("This journal is incomplete.");
    require(report.status == Integrity::valid, "Journal integrity verification failed.");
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
struct DraftCancelled {};

class ProgressDialog {
    IProgressDialog* dialog_{};
public:
    explicit ProgressDialog(HWND owner) {
        if (FAILED(CoCreateInstance(CLSID_ProgressDialog, nullptr, CLSCTX_INPROC_SERVER,
                                    IID_IProgressDialog, reinterpret_cast<void**>(&dialog_))))
            throw Error("Cannot display migration progress.");
        dialog_->SetTitle(tr(Text::migrate));
        dialog_->SetCancelMsg(tr(Text::migration_cancelled), nullptr);
        dialog_->StartProgressDialog(owner, nullptr, PROGDLG_MODAL | PROGDLG_NOTIME | PROGDLG_NOMINIMIZE, nullptr);
    }
    ProgressDialog(const ProgressDialog&) = delete;
    ~ProgressDialog() {
        dialog_->StopProgressDialog();
        dialog_->Release();
    }
    bool report(MigrationPhase phase, uint64_t done, uint64_t total) {
        constexpr Text phases[]{Text::migration_check, Text::migration_copy, Text::migration_compare,
                                Text::migration_publish};
        if (dialog_->HasUserCancelled()) return false;
        if (phase != previous_ || done == 0 || done == total) {
            dialog_->SetLine(1, tr(phases[static_cast<size_t>(phase)]), FALSE, nullptr);
            previous_ = phase;
        }
        dialog_->SetProgress64(done, std::max<uint64_t>(1, total));
        return true;
    }
private:
    MigrationPhase previous_ = MigrationPhase::publishing;
};

struct Window {
    HWND h{}, editor{}, heading{}, seal{}, list{}, body{}, previous{}, next{}, mode_line{}, status{}, trust_line{};
    HWND title_edit{}, title_label{}, splitter{}, draft_line{};
    HWND query{}, since{}, until{}, apply{}, clear{}, filter_hint{};
    Filter filter;
    std::vector<Location> pending_cleanup;
    bool more = false, first_open = false, committed = false, review_pending = false;
    bool splitting = false;
    int drag_offset = 0;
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
    bool draft_body() const { return editor && GetWindowTextLengthW(editor) != 0; }
    bool has_draft() const { return draft_body() || (title_edit && GetWindowTextLengthW(title_edit) != 0); }
    bool modern() const { return journal && last.protocol == Protocol::v2; }
    bool security_editable() const {
        return journal && journal->writable() && !journal->uncertain() &&
               last.status == Integrity::valid && last.paired && trusted_for_write(last.history);
    }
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
        for (auto child : {editor, heading, seal, list, body, previous, next, mode_line, status, trust_line, title_edit, title_label, splitter, draft_line,
                           query, since, until, apply, clear, filter_hint}) {
            if (child) SendMessageW(child, WM_SETFONT, reinterpret_cast<WPARAM>(replacement), TRUE);
        }
        if (list) SendMessageW(list, LB_SETITEMHEIGHT, 0, px(58));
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
        add_item(file, ID_RECYCLE, Text::recycle_menu);
        AppendMenuW(file, MF_SEPARATOR, 0, nullptr);
        add_item(file, ID_FILE_EXIT, Text::exit);

        auto history = add_menu(menu.get(), Text::journal);
        add_item(history, ID_JOURNAL_NEW, Text::write);
        add_item(history, ID_JOURNAL_ARCHIVE, Text::open_archive);
        add_item(history, ID_JOURNAL_VERIFY, Text::verify);
        add_item(history, ID_JOURNAL_LOCK, Text::lock);

        auto security = add_menu(menu.get(), Text::security);
        add_item(security, ID_SECURITY_INFO, Text::archive_settings);
        add_item(security, ID_SECURITY_CHANGE, Text::change_password);
        add_item(security, ID_WRITE_ENABLE, Text::write_enable);
        add_item(security, ID_WRITE_DISABLE, Text::write_disable);
        add_item(security, ID_WRITE_CHANGE, Text::write_change);
        add_item(security, ID_WRITE_RESET, Text::write_reset);
        AppendMenuW(security, MF_SEPARATOR, 0, nullptr);
        add_item(security, ID_SECURITY_RESET, Text::reset);
        auto tools = add_menu(menu.get(), Text::tools);
        add_item(tools, ID_LOCATIONS, Text::locations_menu);
        add_item(tools, ID_MIGRATE, Text::migrate);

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
        title_label = control(L"STATIC", SS_NOPREFIX, 0);
        title_edit = control(L"EDIT", WS_TABSTOP | ES_AUTOHSCROLL, ID_ENTRY_TITLE, WS_EX_CLIENTEDGE);
        SendMessageW(title_edit, EM_SETLIMITTEXT, max_title, 0);
        editor = control(L"EDIT", edit_style, ID_EDITOR, WS_EX_CLIENTEDGE);
        SendMessageW(editor, EM_SETLIMITTEXT, max_text, 0);
        draft_line = control(L"STATIC", SS_NOPREFIX, 0);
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
        const int title_space = modern() ? px(52) : 0;
        MoveWindow(title_label, m, top, width, px(20), TRUE);
        MoveWindow(title_edit, m, top + px(20), width, px(26), TRUE);
        if (editor) MoveWindow(editor, m, top + title_space, width, std::max(1, height - title_space), TRUE);
        MoveWindow(draft_line, m, footer + px(5), std::max(1, width - px(170)), px(26), TRUE);
        if (list && splitter && body) {
            const int field = px(106), button = px(72), gap_x = px(6);
            const int first = std::max(1, width - 2 * field - 2 * button - 4 * gap_x);
            MoveWindow(filter_hint, m, top, width, px(20), TRUE);
            top += px(22);
            int x = m;
            for (auto child : {query, since, until, apply, clear}) {
                const auto size = child == query ? first : child == apply || child == clear ? button : field;
                MoveWindow(child, x, top, size, px(27), TRUE);
                x += size + gap_x;
            }
            top += px(35);
            height = std::max(1, height - px(57));
            const int gap = px(12);
            const int available = std::max(2, width - gap);
            const auto [minimum, maximum] = pane_limits(available);
            const int side = std::clamp(MulDiv(available, preferences.reading_split, 1000), minimum, maximum);
            HDWP positions = BeginDeferWindowPos(3);
            constexpr UINT flags = SWP_NOZORDER | SWP_NOACTIVATE;
            if (positions) positions = DeferWindowPos(positions, list, nullptr, m, top, side, height, flags);
            if (positions) positions = DeferWindowPos(positions, splitter, nullptr, m + side, top, gap, height, flags);
            if (positions) positions = DeferWindowPos(positions, body, nullptr, m + side + gap, top,
                                                      available - side, height, flags);
            if (positions) EndDeferWindowPos(positions);
        }
        MoveWindow(seal, r.right - m - px(156), footer, px(156), px(30), TRUE);
        MoveWindow(previous, r.right - m - px(200), footer, px(94), px(30), TRUE);
        MoveWindow(next, r.right - m - px(94), footer, px(94), px(30), TRUE);
        MoveWindow(mode_line, m, footer + px(36), width, px(21), TRUE);
        MoveWindow(status, m, footer + px(57), width, px(21), TRUE);
        MoveWindow(trust_line, m, footer + px(78), width, px(21), TRUE);
    }
    std::pair<int, int> pane_limits(int width) const {
        return {std::min(px(180), width / 2), width - std::min(px(240), width / 2)};
    }
    void resize_panes(int position) {
        RECT client{};
        GetClientRect(h, &client);
        const int available = std::max(2, static_cast<int>(client.right) - px(16) * 2 - px(12));
        const auto [minimum, maximum] = pane_limits(available);
        preferences.reading_split = std::clamp(MulDiv(std::clamp(position, minimum, maximum), 1000, available), 200, 750);
        layout();
    }
    static LRESULT CALLBACK splitter_proc(HWND bar, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR data) {
        auto& window = *reinterpret_cast<Window*>(data);
        switch (msg) {
        case WM_GETDLGCODE: return DLGC_WANTARROWS;
        case WM_SETCURSOR: SetCursor(LoadCursorW(nullptr, IDC_SIZEWE)); return TRUE;
        case WM_LBUTTONDOWN:
            SetFocus(bar);
            window.drag_offset = GET_X_LPARAM(lp);
            window.splitting = true;
            SetCapture(bar);
            return 0;
        case WM_MOUSEMOVE:
            if (window.splitting && GetCapture() == bar) {
                POINT cursor{GET_X_LPARAM(lp), 0};
                MapWindowPoints(bar, window.h, &cursor, 1);
                window.resize_panes(cursor.x - window.drag_offset - window.px(16));
            }
            return 0;
        case WM_LBUTTONUP:
        case WM_CANCELMODE:
            if (GetCapture() == bar) ReleaseCapture();
            return 0;
        case WM_CAPTURECHANGED:
            if (std::exchange(window.splitting, false)) window.config.save(window.preferences);
            return 0;
        case WM_KEYDOWN:
            if (wp == VK_LEFT || wp == VK_RIGHT) {
                RECT r{};
                GetWindowRect(bar, &r);
                POINT p{r.left, r.top};
                ScreenToClient(window.h, &p);
                window.resize_panes(p.x - window.px(16) + window.px(wp == VK_LEFT ? -16 : 16));
                window.config.save(window.preferences);
                return 0;
            }
            break;
        case WM_SETFOCUS: case WM_KILLFOCUS:
            InvalidateRect(bar, nullptr, TRUE);
            break;
        case WM_PAINT: {
            PAINTSTRUCT paint{};
            auto dc = BeginPaint(bar, &paint);
            RECT r{};
            GetClientRect(bar, &r);
            FillRect(dc, &r, GetSysColorBrush(COLOR_WINDOW));
            const LONG middle = r.right / 2;
            RECT line{middle - 1, 0, middle + 1, r.bottom};
            FillRect(dc, &line, GetSysColorBrush(COLOR_3DSHADOW));
            if (GetFocus() == bar) DrawFocusRect(dc, &r);
            EndPaint(bar, &paint);
            return 0;
        }
        case WM_NCDESTROY: RemoveWindowSubclass(bar, splitter_proc, id); break;
        }
        return DefSubclassProc(bar, msg, wp, lp);
    }
    std::wstring policy_text() const {
        return std::wstring(tr(Text::protocol)) + L" v" + std::to_wstring(static_cast<uint32_t>(last.protocol)) +
               L"  |  " + tr(last.authenticated_sealing() ? Text::authenticated_sealing : Text::open_sealing);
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
        auto mode = std::wstring(tr(archive ? Text::unlocked : Text::locked));
        const bool uncertain = journal->uncertain() || review_pending;
        SetWindowTextW(draft_line, tr(draft_status(has_draft(), uncertain, committed)));
        if (archive && has_draft()) mode += std::wstring(L"  |  ") + tr(Text::draft);
        if (uncertain) mode += std::wstring(L"  |  ") + tr(Text::uncertain);
        else if (!journal->writable() || !trusted_for_write(last.history))
            mode += std::wstring(L"  |  ") + tr(Text::read_only);
        if (archive) {
            mode += L"  |  ";
            if (rows.empty()) mode += tr(filter.active() ? Text::no_results : Text::no_entries);
            else if (filter.active()) mode += tr(Text::matches_page) + std::to_wstring(rows.size());
            else mode += tr(Text::entries) + std::to_wstring(page_entries(pages.back()) + 1) + L"–" +
                         std::to_wstring(page_entries(rows.back().start) + 1);
        }
        mode += L"  |  " + policy_text() + L"  |  " + name;
        const auto checks = std::wstring(tr(Text::public_chain)) + L": " +
                            (last.status == Integrity::valid && !last.paired ? tr(Text::pair_failed) : label(last.status)) + L"  |  " +
                            tr(Text::authenticated) + L": " + tr(auth);
        const auto history = std::wstring(tr(Text::history)) + L": " + label(last.history);
        SetWindowTextW(mode_line, mode.c_str());
        SetWindowTextW(status, checks.c_str());
        SetWindowTextW(trust_line, history.c_str());
    }
    bool can_seal() const {
        return journal && journal->writable() && !journal->uncertain() && draft_body() && !review_pending &&
               last.status == Integrity::valid && last.paired && trusted_for_write(last.history);
    }
    void refresh() {
        const bool reading = archive.has_value();
        ShowWindow(editor, reading ? SW_HIDE : SW_SHOW);
        ShowWindow(seal, reading ? SW_HIDE : SW_SHOW);
        ShowWindow(draft_line, !reading && journal ? SW_SHOW : SW_HIDE);
        if (reading) {
            SetWindowTextW(filter_hint, tr(Text::filter_help));
            SetWindowTextW(apply, tr(Text::filter));
            SetWindowTextW(clear, tr(Text::clear));
            SendMessageW(query, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(tr(Text::title_query)));
            SendMessageW(since, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(tr(Text::from)));
            SendMessageW(until, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(tr(Text::through)));
        }
        ShowWindow(title_label, !reading && modern() ? SW_SHOW : SW_HIDE);
        ShowWindow(title_edit, !reading && modern() ? SW_SHOW : SW_HIDE);
        SetWindowTextW(title_label, tr(Text::entry_title));
        SendMessageW(title_edit, EM_SETCUEBANNER, FALSE, reinterpret_cast<LPARAM>(tr(Text::entry_title)));
        if (splitter) SetWindowTextW(splitter, tr(Text::splitter));
        if (list) InvalidateRect(list, nullptr, TRUE);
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
                         ID_SECURITY_INFO})
            EnableMenuItem(menu, cmd, MF_BYCOMMAND | (journal ? MF_ENABLED : MF_GRAYED));
        EnableMenuItem(menu, ID_JOURNAL_LOCK, MF_BYCOMMAND | (reading ? MF_ENABLED : MF_GRAYED));
        auto enable = [&](int id, bool value) {
            EnableMenuItem(menu, id, MF_BYCOMMAND | (value ? MF_ENABLED : MF_GRAYED));
        };
        const bool change = security_editable();
        enable(ID_RECYCLE, journal && !journal->uncertain() && !review_pending &&
               last.paired && last.status == Integrity::valid && last.history != History::identity);
        enable(ID_SECURITY_CHANGE, change);
        enable(ID_SECURITY_RESET, journal && !modern());
        enable(ID_WRITE_ENABLE, change && modern() && !last.authenticated_sealing());
        for (auto id : {ID_WRITE_DISABLE, ID_WRITE_CHANGE, ID_WRITE_RESET})
            enable(id, change && modern() && last.authenticated_sealing());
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
        if (splitter) { DestroyWindow(splitter); splitter = nullptr; }
        if (list) { DestroyWindow(list); list = nullptr; }
        for (auto edit : {query, since, until}) erase_control(edit);
        for (auto child : {query, since, until, apply, clear, filter_hint}) if (child) DestroyWindow(child);
        query = since = until = apply = clear = filter_hint = nullptr;
        filter = {};
        more = false;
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
        cancel_copy(h);
        if (archive) lock();
    }
    bool discard_allowed() {
        return !has_draft() || confirm(h, tr(Text::discard_prompt), Text::discard);
    }
    void clear_draft() noexcept {
        erase_control(title_edit);
        erase_control(editor);
        if (draft_body()) {
            // A committed draft must never become eligible for another append.
            DestroyWindow(editor);
            editor = nullptr;
        }
    }
    void save_draft() {
        if (!journal || !has_draft()) return;
        if (review_pending || journal->uncertain()) {
            notice(h, tr(Text::uncertain_help));
            throw DraftCancelled{};
        }
        require(draft_body(), "An entry needs a body before it can be sealed.");
        try {
            last = journal->inspect(false);
            require_valid_target(last);
            if (!trusted_for_write(last.history)) throw HistoryBlocked(last.history);
            std::optional<Passwords> credential;
            if (last.authenticated_sealing()) {
                credential = ask_passwords(h, IDD_PASSWORD, PasswordUse::writing);
                if (!credential) throw DraftCancelled{};
            }
            auto text = read_control(editor, max_text);
            auto title = modern() ? read_control(title_edit, max_title) : Secret{};
            last = journal->seal_entry(text.view(), current_stamp(), title.view(),
                                       credential ? credential->current.view() : View{}, &last);
        } catch (const HistoryBlocked& error) {
            last.history = error.status;
            refresh();
            throw;
        } catch (const DraftCancelled&) { throw; }
          catch (const WritingAuthentication&) { throw; }
          catch (const Error& error) {
            review_pending = journal->uncertain();
            refresh();
            const auto message = review_pending ? std::wstring(tr(Text::uncertain_help)) :
                                 std::wstring(tr(Text::seal_failed)) + L"\n" + error_text(error.what());
            notice(h, message.c_str());
            throw DraftCancelled{};
        }
        // append has returned a durable commit. Clear before any status or UI work can fail.
        clear_draft();
        committed = true;
        clear_reading();
        refresh();
    }
    void remember() noexcept {
        if (!journal || last.history == History::identity) return;
        try { remember_location(Journal::checkpoint_directory(), journal->directory(), last); }
        catch (...) { notice(h, tr(Text::location_failed)); }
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
                    clear_reading();
                    last = journal->recover();
                    if (!last.entries()) review_pending = false;
                    refresh();
                    notice(h, tr(Text::recover));
                }
                if (!journal->uncertain()) {
                    last = journal->inspect(true);
                    require_valid_target(last);
                    remember();
                    refresh();
                }
                SetFocus(archive ? list : editor);
                return;
            }
        }

        std::unique_ptr<Journal> candidate;
        Report staged;
        bool resumed_policy = false;
        auto check = [&](bool update) {
            staged = candidate->inspect(update);
            require_valid_target(staged);
        };
        if (!create) {
            candidate = std::make_unique<Journal>(target);
            resumed_policy = candidate->resume_policy();
            check(false);
        }
        const bool draft = has_draft(), original = journal != nullptr;
        const auto choice = draft ? ask_draft(h, original) : DraftChoice::discard;
        if (choice == DraftChoice::cancel) return;
        if (create) {
            auto password = ask_passwords(h, IDD_CREATE);
            if (!password) return;
            auto mode = choose_write_protection(h);
            if (!mode) return;
            std::optional<Passwords> writing;
            if (*mode) {
                writing = ask_passwords(h, IDD_CREATE, PasswordUse::writing);
                if (!writing) return;
            }
            Journal::create(target, password->replacement.view(), writing ? writing->replacement.view() : View{});
            writing.reset();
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
                first_open = last.history == History::no_baseline;
                committed = last.entries() > 0;
                review_pending = false;
            });
        } catch (const DraftCancelled&) {
            return;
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
        remember();
        refresh();
        show_saved_failure();
        history_warning();
        if (resumed_policy) notice(h, tr(Text::policy_resumed));
        if (!modern()) notice(h, tr(Text::legacy_explain));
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
        if (!journal->uncertain() && page_entries(at) == last.entries()) review_pending = false;
    }
    uint64_t page_entries(const Cursor& at) const { return modern() ? at.entries : at.count; }
    void page() {
        clear_page();
        auto data = read_page(*archive, pages.back(), filter);
        rows = std::move(data.rows);
        for (size_t i = 0; i < rows.size(); ++i) {
            auto added = SendMessageW(list, LB_ADDSTRING, 0, 0);
            if (added == LB_ERR || added == LB_ERRSPACE) throw Error("Cannot display archive page.");
        }
        after_page = data.next;
        more = data.more;
        EnableWindow(previous, pages.size() > 1);
        EnableWindow(next, more);
        if (!rows.empty()) {
            SendMessageW(list, LB_SETCURSEL, 0, 0);
            show_selected();
        }
        auth = rows.empty() ? Text::auth_none : Text::authenticated_page;
        status_text();
    }
    void filter_page(bool reset) {
        Filter candidate;
        auto input = [](HWND edit, size_t limit) {
            auto text = read_control(edit, limit);
            return text.size() ? to_wide(text.view()) : Secret{};
        };
        if (reset) {
            for (auto edit : {query, since, until}) erase_control(edit);
        } else {
            candidate = {input(query, max_title), input(since, 32), input(until, 32)};
            if (!candidate.valid()) { notice(h, tr(Text::invalid_range)); return; }
        }
        filter = std::move(candidate);
        pages.assign(1, journal->begin());
        page();
        SetFocus(rows.empty() ? query : list);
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
            const auto& row = rows[item.itemID];
            RECT rect = item.rcItem;
            rect.left += px(6); rect.right -= px(6);
            rect.top += px(2); rect.bottom = rect.top + px(17);
            constexpr UINT format = DT_NOPREFIX | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS;
            DrawTextW(item.hDC, row.title.size() ? wide_data(row.title) : tr(Text::untitled), -1, &rect, format);
            OffsetRect(&rect, 0, px(17));
            DrawTextW(item.hDC, wide_data(row.date), -1, &rect, format);
            if (row.origin != EntryOrigin::open) {
                OffsetRect(&rect, 0, px(17));
                DrawTextW(item.hDC, tr(row.origin == EntryOrigin::migrated ? Text::entry_migrated : Text::entry_signed),
                          -1, &rect, format);
            }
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
            filter_hint = control(L"STATIC", WS_VISIBLE | SS_NOPREFIX, 0);
            auto field = [&](int id, size_t limit) {
                HWND edit = control(L"EDIT", WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL, id, WS_EX_CLIENTEDGE);
                SendMessageW(edit, EM_SETLIMITTEXT, limit, 0);
                return edit;
            };
            query = field(ID_QUERY, max_title);
            since = field(ID_SINCE, 32);
            until = field(ID_UNTIL, 32);
            apply = control(L"BUTTON", WS_VISIBLE | WS_TABSTOP, ID_FILTER);
            clear = control(L"BUTTON", WS_VISIBLE | WS_TABSTOP, ID_CLEAR);
            list = control(L"LISTBOX", WS_VISIBLE | WS_VSCROLL | WS_TABSTOP | LBS_NOTIFY |
                           LBS_OWNERDRAWFIXED | LBS_NOINTEGRALHEIGHT, ID_LIST, WS_EX_CLIENTEDGE);
            splitter = control(L"STATIC", WS_VISIBLE | WS_TABSTOP | SS_NOTIFY, ID_SPLITTER);
            if (!SetWindowSubclass(splitter, splitter_proc, 1, reinterpret_cast<DWORD_PTR>(this)))
                throw Error("Cannot create window control.");
            body = control(L"EDIT", WS_VISIBLE | WS_TABSTOP | WS_VSCROLL | ES_MULTILINE |
                           ES_AUTOVSCROLL | ES_READONLY, ID_BODY, WS_EX_CLIENTEDGE);
            SendMessageW(body, EM_SETLIMITTEXT, max_text, 0);
            pages.push_back(journal->begin());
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
        try {
            last = journal->verify();
        } catch (...) {
            clear_reading();
            last.paired = false;
            last.history = History::unchecked;
            refresh();
            notice(h, tr(Text::verify_unavailable));
            return;
        }
        const auto coverage = check_entries(archive ? &*archive : nullptr,
            last.protocol == Protocol::v2 ? v2::begin() : Cursor{}, last);
        if (!last.paired || last.status != Integrity::valid || coverage.state == EntryCheck::failed)
            clear_reading();
        auth = coverage.state == EntryCheck::passed ? Text::auth_all :
               coverage.state == EntryCheck::failed ? Text::auth_failed : Text::auth_none;
        const auto message = verification_text(last, coverage, first_open);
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
        first_open = false;
        remember();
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
        const LONG width = std::clamp(rect.right - rect.left, static_cast<LONG>(px(640)), std::max<LONG>(px(640), work.right - work.left));
        const LONG height = std::clamp(rect.bottom - rect.top, static_cast<LONG>(px(440)), std::max<LONG>(px(440), work.bottom - work.top));
        const LONG x = std::clamp(rect.left, work.left, std::max(work.left, work.right - width));
        const LONG y = std::clamp(rect.top, work.top, std::max(work.top, work.bottom - height));
        const bool maximized = preferences.maximized;
        SetWindowPos(h, nullptr, x, y, width, height, SWP_NOZORDER | SWP_NOACTIVATE);
        return maximized ? SW_SHOWMAXIMIZED : show;
    }
    bool handle_draft() {
        if (!has_draft()) return true;
        const auto choice = ask_draft(h, true, true);
        if (choice == DraftChoice::cancel) return false;
        if (choice == DraftChoice::save) {
            save_draft();
            if (last.history == History::unavailable) {
                notice(h, tr(Text::history_saved_failed));
                return false;
            }
        }
        // Defer discarding until the requested operation actually succeeds.
        return true;
    }
    void locations() {
        const auto root = Journal::checkpoint_directory();
        auto item = choose_forget(h, root, pending_cleanup);
        if (!item) return;
        const bool active = journal && journal->directory() == item->path;
        auto message = std::wstring(tr(Text::forget_prompt));
        if (active) message += std::wstring(L"\n") + tr(Text::forget_active);
        if (!path_confirm(h, item->path, message.c_str(), Text::forget) || (active && !handle_draft())) return;
        try { forget_location(root, *item, Cleanup::forgotten); }
        catch (...) { notice(h, tr(Text::forget_failed)); return; }
        if (active) {
            clear_reading();
            clear_draft();
            journal.reset();
            last = {};
            refresh();
        }
        notice(h, tr(Text::forgotten));
    }
    void recycle() {
        if (!journal || journal->uncertain() || review_pending || !handle_draft()) return;
        const auto root = Journal::checkpoint_directory();
        const auto path = journal->directory();
        auto item = saved_location(root, path);
        if (!item || !same_archive(*item, last)) { notice(h, tr(Text::changed_target)); return; }
        const auto target = recycle_target(*item, last);
        if (!confirm_recycle(h, *item)) return;
        const auto checked = journal->inspect(false);
        if (checked.history == History::identity || recycle_target(*item, checked) != target) {
            notice(h, tr(Text::changed_target)); return;
        }
        clear_reading();
        journal.reset(); // Release the exclusive archive handle before calling the shell.
        bool moved = false;
        Text failure = Text::bin_unconfirmed;
        try { moved = recycle_journal(root, target); }
        catch (const IdentityChanged&) { failure = Text::changed_target; }
        catch (...) {}
        if (!moved) {
            try {
                auto previous = std::make_unique<Journal>(path);
                auto report = previous->inspect(false);
                if (previous->directory() == path && same_archive(*item, report)) {
                    last = report;
                    journal = std::move(previous);
                }
            } catch (...) {}
            if (!journal) last = {};
            refresh();
            notice(h, tr(failure));
            return;
        }
        clear_draft();
        last = {};
        refresh();
        try { forget_location(root, *item, Cleanup::recycled); }
        catch (...) {
            const bool persisted = mark_cleanup_pending(root, *item);
            if (!persisted) pending_cleanup.push_back(*item);
            if (!confirm(h, tr(persisted ? Text::cleanup_failed : Text::cleanup_session), Text::retry)) return;
            try { forget_location(root, *item, Cleanup::recycled); }
            catch (...) { notice(h, tr(Text::retry_failed)); return; }
        }
        notice(h, tr(Text::recycled));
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
    void migrate() {
        std::unique_ptr<Journal> other;
        Journal* source = journal.get();
        if (source) {
            const auto use_current = choose_migration_source(h);
            if (!use_current) return;
            if (!*use_current) source = nullptr;
        }
        if (!source) {
            auto target = choose_journal(h, Picker::migration_source);
            if (!target) return;
            std::error_code ignored;
            if (journal && std::filesystem::equivalent(*target, journal->directory(), ignored)) source = journal.get();
            else {
                other = std::make_unique<Journal>(*target);
                source = other.get();
            }
        }
        const auto report = source->inspect(false);
        require_valid_target(report);
        const auto versions = Migration::targets(report.protocol);
        if (versions.empty()) { notice(h, tr(Text::migration_no_path)); return; }
        if (!trusted_for_write(report.history))
            throw Error("Migration source conflicts with local history or history is unavailable.");
        const auto version = choose_migration_version(h, report.protocol, versions, report.history == History::no_baseline);
        if (!version) return;
        auto target = choose_journal(h, Picker::migration_target);
        if (!target) return;
        auto mode = choose_write_protection(h);
        if (!mode) return;
        auto read = ask_passwords(h, IDD_CREATE, PasswordUse::destination);
        if (!read) return;
        std::optional<Passwords> write;
        if (*mode) {
            write = ask_passwords(h, IDD_CREATE, PasswordUse::writing);
            if (!write) return;
        }
        auto old = ask_passwords(h, IDD_PASSWORD, PasswordUse::source);
        if (!old) return;
        try {
            ProgressDialog progress(h);
            Migration::run(*source, *version, *target, old->current.view(), read->replacement.view(),
                           write ? write->replacement.view() : View{},
                           [&](MigrationPhase phase, uint64_t done, uint64_t total) {
                               return progress.report(phase, done, total);
                           });
        } catch (const MigrationCancelled&) {
            old.reset(); read.reset(); write.reset();
            notice(h, tr(Text::migration_cancelled));
            return;
        }
        old.reset(); read.reset(); write.reset();
        other.reset();
        if (confirm(h, tr(Text::migration_open), Text::open_button)) open_target(*target);
    }
    void change_policy(v2::PolicyAction action) {
        if (!modern() || !security_editable()) return;
        if (!confirm(h, tr(Text::policy_confirm), Text::ok)) return;
        std::optional<Passwords> write;
        if (action != v2::PolicyAction::disable) {
            write = ask_passwords(h, action == v2::PolicyAction::change ? IDD_CHANGE : IDD_CREATE, PasswordUse::writing);
            if (!write) return;
        }
        auto read = ask_passwords(h, IDD_PASSWORD);
        if (!read) return;
        try {
            last = journal->change_policy(action, read->current.view(), write ? write->current.view() : View{},
                                          write ? write->replacement.view() : View{});
        } catch (...) {
            refresh();
            throw;
        }
        write.reset(); read.reset();
        lock();
        notice(h, tr(Text::policy_done));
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
                    const auto backup = journal->backup(*target);
                    check_backup(h, backup, preferences.idle_minutes);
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
        case ID_EDITOR: case ID_ENTRY_TITLE:
            if (notification == EN_CHANGE) {
                if (has_draft()) committed = false;
                EnableWindow(seal, can_seal());
                status_text();
            }
            if (notification == EN_MAXTEXT) notice(h, tr(Text::limit));
            break;
        case ID_JOURNAL_VERIFY: if (journal) verify(); break;
        case ID_JOURNAL_ARCHIVE: open_archive(); break;
        case ID_MIGRATE: migrate(); break;
        case ID_LOCATIONS: locations(); break;
        case ID_RECYCLE: recycle(); break;
        case ID_SECURITY_INFO:
            if (journal) {
                const auto message = policy_text() + L"\n\n" + tr(modern() ? Text::security_explain : Text::legacy_explain);
                notice(h, message.c_str());
            }
            break;
        case ID_WRITE_ENABLE: change_policy(v2::PolicyAction::enable); break;
        case ID_WRITE_DISABLE: change_policy(v2::PolicyAction::disable); break;
        case ID_WRITE_CHANGE: change_policy(v2::PolicyAction::change); break;
        case ID_WRITE_RESET: change_policy(v2::PolicyAction::reset); break;
        case ID_SECURITY_RESET: if (journal && !modern()) reset_history(); break;
        case ID_SECURITY_CHANGE: {
            if (!security_editable()) return;
            auto pw = ask_passwords(h, IDD_CHANGE);
            if (!pw) return;
            try { journal->change_password(pw->current.view(), pw->replacement.view()); }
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
        case ID_FILTER: case ID_CLEAR:
        case ID_LIST: case ID_PREV: case ID_NEXT:
            if (!archive) return;
            try {
                if (id == ID_FILTER || id == ID_CLEAR) filter_page(id == ID_CLEAR);
                if (id == ID_LIST && notification == LBN_SELCHANGE) show_selected();
                if (id == ID_PREV && pages.size() > 1) { pages.pop_back(); page(); }
                if (id == ID_NEXT && more) { pages.push_back(after_page); page(); }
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
            info->ptMinTrackSize = {w->px(640), w->px(440)}; return 0;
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
            if (item.CtlID == ID_LIST) { item.itemHeight = w->px(58); return TRUE; }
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
                erase_control(w->title_edit);
                erase_control(w->editor);
                w->remember_bounds();
                w->config.save(w->preferences);
            }
            return 0;
        case WM_DESTROY:
            if (w->registered) WTSUnRegisterSessionNotification(h);
            DragAcceptFiles(h, FALSE);
            w->clear_reading();
            erase_control(w->title_edit);
            erase_control(w->editor);
            PostQuitMessage(0);
            return 0;
        }
    } catch (const DraftCancelled&) {}
      catch (const WritingAuthentication&) { notice(h, tr(Text::write_auth_failed)); }
      catch (const Authentication&) { notice(h, tr(Text::unable_unlock)); }
      catch (const HistoryBlocked& err) { w->last.history = err.status; w->refresh(); w->history_warning(); }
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
        if (state.archive && msg.message == WM_KEYDOWN && msg.wParam == VK_RETURN &&
            (msg.hwnd == state.query || msg.hwnd == state.since || msg.hwnd == state.until)) {
            SendMessageW(hwnd, WM_COMMAND, ID_FILTER, 0);
            continue;
        }
        if (!shortcut(hwnd, msg) && !IsDialogMessageW(hwnd, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    if (IsWindow(hwnd)) DestroyWindow(hwnd);
    return result < 0 ? 1 : static_cast<int>(msg.wParam);
}
} // namespace ej::gui
