#include "gui/main_window.hpp"
#include <objbase.h>
#include <sodium.h>

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int show) {
    if (sodium_init() < 0) {
        MessageBoxW(nullptr, L"libsodium initialization failed.", L"Encrypted Journal", MB_ICONERROR);
        return 1;
    }
    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE))) {
        MessageBoxW(nullptr, L"Windows initialization failed.", L"Encrypted Journal", MB_ICONERROR);
        return 1;
    }
    int result = 1;
    try { result = ej::gui::run(instance, show); }
    catch (...) { MessageBoxW(nullptr, L"Cannot start the journal window.", L"Encrypted Journal", MB_ICONERROR); }
    CoUninitialize();
    return result;
}
