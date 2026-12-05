#include "gui/main_window.hpp"
#include "gui/dialogs.hpp"
#include <objbase.h>
#include <sodium.h>

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int show) {
    ej::gui::set_language(ej::system_language());
    if (sodium_init() < 0) {
        ej::gui::show_error(nullptr, "libsodium initialization failed.");
        return 1;
    }
    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE))) {
        ej::gui::show_error(nullptr, "Windows initialization failed.");
        return 1;
    }
    int result = 1;
    try { result = ej::gui::run(instance, show); }
    catch (const ej::Error& err) { ej::gui::show_error(nullptr, err.what()); }
    catch (...) { ej::gui::show_error(nullptr, "Cannot start the journal window."); }
    CoUninitialize();
    return result;
}
