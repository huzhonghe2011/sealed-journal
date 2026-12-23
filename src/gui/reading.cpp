#include "reading.hpp"
#include "../util/utf.hpp"

namespace ej::gui {
namespace {
std::wstring_view value(const Secret& field) {
    return field.size() ? std::wstring_view(wide_data(field)) : std::wstring_view{};
}
bool valid_day(std::wstring_view text) {
    if (text.empty()) return true;
    if (text.size() != 10 || text[4] != L'-' || text[7] != L'-') return false;
    SYSTEMTIME day{};
    WipeOnExit wipe_day(day);
    for (size_t i = 0; i < text.size(); ++i) {
        if (i == 4 || i == 7) continue;
        if (text[i] < L'0' || text[i] > L'9') return false;
        auto& part = i < 4 ? day.wYear : i < 7 ? day.wMonth : day.wDay;
        part = static_cast<WORD>(part * 10 + text[i] - L'0');
    }
    FILETIME time{};
    WipeOnExit wipe_time(time);
    return SystemTimeToFileTime(&day, &time) != FALSE;
}
}
bool Filter::valid() const {
    return valid_day(value(since)) && valid_day(value(until)) &&
           (!since.size() || !until.size() || value(since) <= value(until));
}
bool Filter::matches(const Secret& heading, const Secret& date) const {
    // display_stamp already applied the original offset. No conversion to today's zone.
    const auto day = value(date).substr(0, 10);
    if ((since.size() && day < value(since)) || (until.size() && day > value(until))) return false;
    if (!title.size()) return true;
    const auto haystack = value(heading), needle = value(title);
    if (haystack.size() < needle.size()) return false;
    return FindStringOrdinal(FIND_FROMSTART, haystack.data(), static_cast<int>(haystack.size()),
                             needle.data(), static_cast<int>(needle.size()), TRUE) >= 0;
}
Page read_page(Archive& archive, Cursor at, const Filter& filter, size_t limit) {
    Page page;
    while (true) {
        const auto start = at;
        auto entry = archive.read(at);
        if (!entry) { page.next = at; break; }
        auto date = display_stamp(entry->stamp());
        const auto raw = entry->title();
        auto title = raw.empty() ? Secret{} : to_wide(raw);
        if (!filter.matches(title, date)) continue;
        if (page.rows.size() == limit) {
            page.more = true;
            page.next = start;
            break;
        }
        page.rows.push_back({start, std::move(date), std::move(title), entry->origin});
    }
    return page;
}
Coverage check_entries(Archive* archive, Cursor cursor, const Report& report) noexcept {
    if (!report.paired || report.status != Integrity::valid) return {};
    if (!report.entries()) return {EntryCheck::empty};
    if (!archive) return {};
    Coverage coverage{EntryCheck::failed};
    try {
        while (archive->read(cursor)) ++coverage.checked;
        if (coverage.checked == report.entries() && cursor == report.prefix)
            coverage.state = EntryCheck::passed;
    } catch (...) {} // Count only entries whose decryption and authentication both completed.
    return coverage;
}
Text draft_status(bool draft, bool uncertain, bool committed) {
    if (uncertain) return Text::uncertain;
    if (draft) return Text::draft;
    return committed ? Text::sealed : Text::empty_draft;
}
const wchar_t* label(Integrity status) {
    constexpr Text names[]{Text::valid, Text::header, Text::malformed, Text::truncated,
                           Text::link, Text::hash, Text::unsupported, Text::invalid_signature, Text::incomplete_archive};
    return tr(names[static_cast<size_t>(status)]);
}
const wchar_t* label(History status) {
    constexpr Text names[]{Text::unchecked, Text::no_baseline, Text::matched, Text::extended,
                           Text::rollback, Text::replaced, Text::fork, Text::identity, Text::unavailable};
    return tr(names[static_cast<size_t>(status)]);
}
std::wstring verification_text(const Report& report, Coverage coverage, bool first_open) {
    std::wstring result = tr(Text::check_files);
    result += L"\n";
    if (report.status != Integrity::valid) result += label(report.status);
    else if (!report.paired) result += tr(Text::pair_failed);
    else result += tr(Text::files_passed);
    result += L"\n\n";
    result += tr(Text::check_local);
    result += L"\n";
    result += label(report.history);
    if (first_open && (report.history == History::matched || report.history == History::extended))
        result += std::wstring(L" ") + tr(Text::new_baseline);
    if (report.history != History::unchecked && !trusted_for_write(report.history))
        result += std::wstring(L" ") + tr(Text::history_warning);
    result += L"\n\n";
    result += tr(Text::check_private);
    result += L"\n";
    switch (coverage.state) {
    case EntryCheck::skipped:
        result += tr(report.paired && report.status == Integrity::valid ? Text::locked_check : Text::skipped);
        break;
    case EntryCheck::empty: result += tr(Text::empty_check); break;
    case EntryCheck::passed:
        result += tr(Text::all_checked);
        result += std::to_wstring(coverage.checked);
        break;
    case EntryCheck::failed:
        result += tr(Text::failed_check);
        result += std::to_wstring(coverage.checked) + L" / " + std::to_wstring(report.entries());
        if (coverage.checked < report.entries())
            result += std::wstring(L"\n") + tr(Text::failed_at) + std::to_wstring(coverage.checked + 1);
        break;
    }
    return result;
}
} // namespace ej::gui
