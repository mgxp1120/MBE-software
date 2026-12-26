#include <windows.h>
#include <winrt/base.h>
#include "imgui.h"
#include "imgui_impl_win32.h"
#include "imgui_impl_dx11.h"
#include "capture.h"
#include "renderer_dx11.h"
#include "ui_mbe.h"
#include "hotkeys.h"
#include "overlay.h"

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND, UINT, WPARAM, LPARAM);

namespace {
Renderer renderer;
Capture capture;
Settings settings;
HWND window = nullptr, game = nullptr;
bool capturing = false, panel = true, hidden = false, redraw = true;
const char* message = "Abra o jogo em janela/sem bordas e, com ele em foco, aperte Ctrl+Alt+M.";

void StopCapture(const char* why) {
    capture.Stop(); renderer.ResetHistory();
    capturing = false; panel = true; hidden = false; game = nullptr; redraw = true; message = why;
    overlay::SetWindowed(window);
    ShowWindow(window, SW_SHOW);
}

void StartCapture() {
    HWND target = GetForegroundWindow();
    if (!target || target == window || IsIconic(target)) {
        message = "Clique no jogo primeiro e entao aperte Ctrl+Alt+M."; redraw = true; return;
    }
    game = target; panel = false; hidden = false; renderer.ResetHistory();
    overlay::SetFullscreen(window, game, true);
    // O fallback so e permitido se o overlay nao aparecer na captura (evita efeito espelho)
    if (!capture.Start(renderer.Device(), game, overlay::ExcludedFromCapture(window))) {
        StopCapture("Nao foi possivel capturar essa janela."); return;
    }
    capturing = true; redraw = true; message = "Capturando.";
}

LRESULT CALLBACK WndProc(HWND h, UINT msg, WPARAM w, LPARAM l) {
    if (ImGui_ImplWin32_WndProcHandler(h, msg, w, l)) return 1;
    switch (msg) {
    case WM_SIZE:
        if (w != SIZE_MINIMIZED) { renderer.Resize(LOWORD(l), HIWORD(l)); redraw = true; }
        return 0;
    case WM_HOTKEY:
        if (w == HK_CAPTURE) { if (capturing) StopCapture("Captura parada."); else StartCapture(); }
        else if (w == HK_EFFECTS) { settings.effects = !settings.effects; redraw = true; }
        else if (w == HK_PANEL && capturing) {
            panel = !panel; redraw = true;
            overlay::SetFullscreen(window, game, !panel); // painel aberto recebe o mouse
        }
        return 0;
    case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(h, msg, w, l);
}
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    winrt::init_apartment(winrt::apartment_type::single_threaded);

    WNDCLASSEXW wc{ sizeof(wc) };
    wc.lpfnWndProc = WndProc; wc.hInstance = inst; wc.lpszClassName = L"MBEWindow";
    wc.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
    RegisterClassExW(&wc);
    window = CreateWindowExW(0, wc.lpszClassName, L"MBE \u2014 Motion Blur For Everyone",
        WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX, 80, 40, 400, 800,
        nullptr, nullptr, inst, nullptr);
    overlay::SetWindowed(window);

    std::string error;
    if (!renderer.Init(window, error)) {
        MessageBoxA(window, error.c_str(), "MBE", MB_ICONERROR); return 1;
    }
    LoadSettings(settings);
    ImGui::CreateContext();
    ImGui::GetIO().IniFilename = nullptr;
    ui::ApplyTheme(GetDpiForWindow(window) / 96.f);
    ImGui_ImplWin32_Init(window);
    ImGui_ImplDX11_Init(renderer.Device(), renderer.Context());
    if (!RegisterHotkeys(window)) message = "Aviso: algum atalho ja esta em uso por outro programa.";

    MSG msg{};
    ULONGLONG lastDraw = 0, fpsStart = GetTickCount64();
    int presented = 0; float fps = 0;
    bool running = true;
    while (running) {
        // Dorme ate chegar quadro, mensagem ou o tempo de redesenhar a interface
        HANDLE ev = capture.Event();
        bool dd = capturing && capture.UsingDuplication();
        MsgWaitForMultipleObjects(capturing && !dd ? 1 : 0, &ev, FALSE, dd ? 1 : 33, QS_ALLINPUT);
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) running = false;
            TranslateMessage(&msg); DispatchMessageW(&msg);
        }
        if (!running) break;

        bool newFrame = false;
        if (capturing) {
            // Alt+Tab: esconde o overlay quando o jogo perde o foco
            HWND fg = GetForegroundWindow();
            bool hide = IsIconic(game) || (fg && fg != game && fg != window);
            if (hide != hidden) {
                hidden = hide; renderer.ResetHistory();
                ShowWindow(window, hide ? SW_HIDE : SW_SHOWNA);
            }
            CapturedFrame frame;
            if (capture.Acquire(frame)) {
                if (!hidden) { renderer.PushFrame(frame); newFrame = true; }
                capture.Release();
            }
            if (capture.Lost()) StopCapture("O jogo foi fechado ou a captura se perdeu.");
        }

        ULONGLONG now = GetTickCount64();
        if (now - fpsStart >= 1000) {
            fps = presented * 1000.f / (now - fpsStart); presented = 0; fpsStart = now;
        }
        // Durante o jogo so apresenta quadro novo; o painel redesenha a ~30 Hz
        bool uiDue = panel && now - lastDraw >= 33;
        if (hidden || IsIconic(window) || !(newFrame || uiDue || redraw)) continue;
        lastDraw = now; redraw = false;

        renderer.BeginFrame();
        if (capturing) renderer.RenderEffects(settings, newFrame);

        ImGui_ImplDX11_NewFrame(); ImGui_ImplWin32_NewFrame(); ImGui::NewFrame();
        UiActions actions;
        if (panel) actions = ui::DrawPanel(settings,
            { capturing, capture.Status(), message, capturing ? fps : 0, renderer.GpuMs() });
        if (capturing && settings.counter) overlay::DrawCounter(fps, renderer.GpuMs(), capture.Status());
        ImGui::Render();
        // RenderEffects muda o render target; o ImGui desenha direto no backbuffer
        renderer.BindBackBuffer();
        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
        renderer.Present(settings.vsync);
        if (newFrame) presented++;

        if (actions.stop) StopCapture("Captura parada.");
        if (actions.quit) DestroyWindow(window);
    }

    UnregisterHotkeys(window);
    capture.Stop();
    ImGui_ImplDX11_Shutdown(); ImGui_ImplWin32_Shutdown(); ImGui::DestroyContext();
    return 0;
}
