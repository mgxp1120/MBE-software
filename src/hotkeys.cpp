#include "hotkeys.h"

bool RegisterHotkeys(HWND hwnd) {
    const UINT mod = MOD_CONTROL | MOD_ALT | MOD_NOREPEAT;
    bool ok = RegisterHotKey(hwnd, HK_CAPTURE, mod, 'M') != 0;
    ok &= RegisterHotKey(hwnd, HK_EFFECTS, mod, 'E') != 0;
    ok &= RegisterHotKey(hwnd, HK_PANEL, mod, 'P') != 0;
    return ok;
}

void UnregisterHotkeys(HWND hwnd) {
    for (int id = HK_CAPTURE; id <= HK_PANEL; ++id) UnregisterHotKey(hwnd, id);
}
