#pragma once
#include <windows.h>

enum Hotkey { HK_CAPTURE = 1, HK_EFFECTS, HK_PANEL };

// Retorna false se alguma combinacao ja estiver em uso por outro programa
bool RegisterHotkeys(HWND hwnd);
void UnregisterHotkeys(HWND hwnd);
