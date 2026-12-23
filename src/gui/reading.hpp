#pragma once
#include "../journal/journal.hpp"
#include "strings.hpp"

namespace ej::gui {
struct Filter {
    Secret title, since, until; // NUL-terminated UTF-16 in guarded buffers
    bool valid() const;
    bool active() const { return title.size() || since.size() || until.size(); }
    bool matches(const Secret& heading, const Secret& date) const;
};
struct Row { Cursor start; Secret date, title; EntryOrigin origin; };
struct Page {
    std::vector<Row> rows;
    Cursor next;
    bool more = false;
};
Page read_page(Archive&, Cursor start, const Filter&, size_t limit = 32);
enum class EntryCheck { skipped, empty, passed, failed };
struct Coverage {
    EntryCheck state = EntryCheck::skipped;
    uint64_t checked = 0;
};
Coverage check_entries(Archive*, Cursor, const Report&) noexcept;
std::wstring verification_text(const Report&, Coverage, bool first_open);
const wchar_t* label(Integrity);
const wchar_t* label(History);
Text draft_status(bool draft, bool uncertain, bool committed);
} // namespace ej::gui
