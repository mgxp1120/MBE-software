#pragma once
#include <windows.h>

// Janela de saida (overlay) e contador de telemetria
namespace overlay {
void SetWindowed(HWND hwnd);
void SetFullscreen(HWND hwnd, HWND game, bool clickThrough);
bool ExcludedFromCapture(HWND hwnd);
void DrawCounter(float fps, float gpuMs, const char* status);
}
