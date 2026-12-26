#pragma once
#include <windows.h>
#include <string>

struct Settings {
    bool  effects = true;
    float blur = 0.6f;          // 0..1
    float sharpness = 0.3f;     // 0..1
    float sceneCut = 0.12f;     // erro medio que conta como corte de cena
    int   upscale = 1;          // 0 bilinear, 1 Catmull-Rom
    int   samples = 8;          // 4..16
    int   radius = 5;           // 2..7
    bool  antiGhost = true;
    bool  dither = true;
    bool  vsync = false;        // SyncInterval 0/1
    bool  counter = true;
    bool  hudAuto = true;
    float hudSense = 0.35f;     // tolerancia: maior = protege HUD translucida
    float crosshair = 0.04f;
    float corners = 0.15f;
    float topBand = 0.0f;
    float bottomBand = 0.0f;
    bool  showMask = false;     // depuracao, nao e salvo
};

inline std::wstring IniPath() {
    wchar_t p[MAX_PATH]{};
    GetModuleFileNameW(nullptr, p, MAX_PATH);
    std::wstring s(p);
    return s.substr(0, s.find_last_of(L"\\/") + 1) + L"mbe.ini";
}

template <class F> void ForEachSetting(Settings& s, F f) {
    f(L"effects", s.effects); f(L"blur", s.blur); f(L"sharpness", s.sharpness);
    f(L"sceneCut", s.sceneCut); f(L"upscale", s.upscale); f(L"samples", s.samples);
    f(L"radius", s.radius); f(L"antiGhost", s.antiGhost); f(L"dither", s.dither);
    f(L"vsync", s.vsync); f(L"counter", s.counter);
    f(L"hudAuto", s.hudAuto); f(L"hudSense", s.hudSense); f(L"crosshair", s.crosshair);
    f(L"corners", s.corners); f(L"topBand", s.topBand); f(L"bottomBand", s.bottomBand);
}

inline bool SaveSettings(Settings s) {
    auto path = IniPath();
    bool ok = true;
    ForEachSetting(s, [&](const wchar_t* k, auto& v) {
        ok &= WritePrivateProfileStringW(L"mbe", k, std::to_wstring(v).c_str(), path.c_str()) != 0;
    });
    return ok;
}

inline void LoadSettings(Settings& s) {
    auto path = IniPath();
    ForEachSetting(s, [&](const wchar_t* k, auto& v) {
        wchar_t buf[32]{};
        if (GetPrivateProfileStringW(L"mbe", k, L"", buf, 32, path.c_str()))
            v = static_cast<std::remove_reference_t<decltype(v)>>(_wtof(buf));
    });
}
