#include "overlay.h"
#include "imgui.h"
#include <cstdio>

#ifndef WDA_EXCLUDEFROMCAPTURE
#define WDA_EXCLUDEFROMCAPTURE 0x00000011
#endif

namespace overlay {
void SetWindowed(HWND hwnd) {
    SetWindowDisplayAffinity(hwnd, WDA_NONE);
    SetWindowLongPtrW(hwnd, GWL_EXSTYLE, 0);
    SetWindowLongPtrW(hwnd, GWL_STYLE, WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_VISIBLE);
    UINT dpi = GetDpiForWindow(hwnd);
    RECT rc{ 0, 0, MulDiv(380, dpi, 96), MulDiv(760, dpi, 96) };
    AdjustWindowRectExForDpi(&rc, WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX, FALSE, 0, dpi);
    SetWindowPos(hwnd, HWND_NOTOPMOST, 80, 40, rc.right - rc.left, rc.bottom - rc.top, SWP_FRAMECHANGED | SWP_SHOWWINDOW);
}

void SetFullscreen(HWND hwnd, HWND game, bool clickThrough) {
    MONITORINFO mi{ sizeof(mi) };
    GetMonitorInfoW(MonitorFromWindow(game, MONITOR_DEFAULTTONEAREST), &mi);
    const RECT& r = mi.rcMonitor;
    SetWindowDisplayAffinity(hwnd, WDA_EXCLUDEFROMCAPTURE);
    LONG_PTR ex = WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_LAYERED;
    if (clickThrough) ex |= WS_EX_TRANSPARENT;
    SetWindowLongPtrW(hwnd, GWL_EXSTYLE, ex);
    SetLayeredWindowAttributes(hwnd, 0, 255, LWA_ALPHA);
    SetWindowLongPtrW(hwnd, GWL_STYLE, WS_POPUP | WS_VISIBLE);
    SetWindowPos(hwnd, HWND_TOPMOST, r.left, r.top, r.right - r.left, r.bottom - r.top,
                 SWP_FRAMECHANGED | SWP_NOACTIVATE | SWP_SHOWWINDOW);
}

bool ExcludedFromCapture(HWND hwnd) {
    DWORD a = 0;
    return GetWindowDisplayAffinity(hwnd, &a) && a == WDA_EXCLUDEFROMCAPTURE;
}

void DrawCounter(float fps, float gpuMs, const char* status) {
    char text[128];
    snprintf(text, sizeof(text), "MBE  %.0f FPS  |  GPU %.2f ms  |  %s", fps, gpuMs, status);
    ImVec2 size = ImGui::CalcTextSize(text);
    ImVec2 pos(ImGui::GetIO().DisplaySize.x - size.x - 18, 10);
    auto* dl = ImGui::GetForegroundDrawList();
    dl->AddRectFilled(ImVec2(pos.x - 8, pos.y - 5), ImVec2(pos.x + size.x + 8, pos.y + size.y + 5),
                      IM_COL32(8, 8, 10, 190), 4);
    dl->AddText(pos, IM_COL32(255, 209, 46, 255), text);
}
}
