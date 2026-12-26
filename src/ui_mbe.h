#pragma once
#include "settings.h"

struct UiState {
    bool capturing = false;
    const char* status = "";
    const char* message = "";
    float fps = 0, gpuMs = 0;
};
struct UiActions { bool stop = false, quit = false; };

namespace ui {
void ApplyTheme(float scale);
UiActions DrawPanel(Settings& s, const UiState& st);
}
