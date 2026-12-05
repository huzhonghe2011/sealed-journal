#pragma once

namespace ej::gui {
enum class DraftChoice { save, discard, cancel };

// The candidate has already passed its first inspection. Keep it staged while
// the draft is handled, then recheck it before accepting the switch.
template<class Save, class Recheck, class Accept>
void finish_open(DraftChoice choice, bool has_original, Save save, Recheck recheck, Accept accept) {
    if (choice == DraftChoice::cancel) return;
    if (choice == DraftChoice::save) {
        if (!has_original) return;
        save();
    }
    recheck();
    accept();
}
} // namespace ej::gui
