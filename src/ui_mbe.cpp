#include "ui_mbe.h"
#include "imgui.h"
#include <algorithm>

namespace ui {
static const ImVec4 kBlue(0.16f, 0.47f, 0.95f, 1), kYellow(1.0f, 0.82f, 0.18f, 1);

void ApplyTheme(float scale) {
    ImGuiStyle st;
    ImGui::StyleColorsDark(&st);
    st.FrameRounding = st.GrabRounding = 4;
    st.ItemSpacing = ImVec2(8, 7);
    auto* c = st.Colors;
    c[ImGuiCol_WindowBg] = ImVec4(0.035f, 0.035f, 0.043f, 0.97f);
    c[ImGuiCol_FrameBg] = ImVec4(0.09f, 0.09f, 0.11f, 1);
    c[ImGuiCol_FrameBgHovered] = c[ImGuiCol_FrameBgActive] = ImVec4(0.12f, 0.16f, 0.25f, 1);
    c[ImGuiCol_Button] = c[ImGuiCol_Header] = ImVec4(0.10f, 0.28f, 0.60f, 1);
    c[ImGuiCol_ButtonHovered] = c[ImGuiCol_ButtonActive] = kBlue;
    c[ImGuiCol_SliderGrab] = c[ImGuiCol_SliderGrabActive] = c[ImGuiCol_CheckMark] = kBlue;
    c[ImGuiCol_Separator] = ImVec4(0.16f, 0.24f, 0.42f, 1);
    st.ScaleAllSizes(scale);
    ImGui::GetStyle() = st;
    ImGui::GetIO().FontGlobalScale = scale;
}

static void Section(const char* name) {
    ImGui::Spacing();
    ImGui::TextColored(kBlue, "%s", name);
    ImGui::Separator();
}

UiActions DrawPanel(Settings& s, const UiState& st) {
    UiActions a;
    const ImGuiIO& io = ImGui::GetIO();
    float width = st.capturing ? std::min(380.f * io.FontGlobalScale, io.DisplaySize.x) : io.DisplaySize.x;
    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(ImVec2(width, io.DisplaySize.y));
    ImGui::Begin("##mbe", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoMove);
    ImGui::PushItemWidth(-ImGui::CalcTextSize("Sensib. de corte ").x);

    ImGui::TextColored(kYellow, "MBE");
    ImGui::SameLine(); ImGui::TextUnformatted("\xE2\x80\x94 Motion Blur For Everyone");
    ImGui::Separator();
    ImGui::TextColored(kYellow, "%s", st.capturing ? "ATIVO" : "PRONTO");
    ImGui::SameLine(); ImGui::Text("Captura: %s", st.status);
    ImGui::Text("Saida %.0f FPS  |  GPU %.2f ms", st.fps, st.gpuMs);
    ImGui::TextWrapped("%s", st.message);

    Section("MOTION BLUR");
    ImGui::Checkbox("Efeitos ligados", &s.effects);
    float pct = s.blur * 100;
    if (ImGui::SliderFloat("Intensidade", &pct, 0, 100, "%.0f%%")) s.blur = pct / 100;
    ImGui::Checkbox("Anti-ghosting", &s.antiGhost);
    ImGui::Checkbox("Dithering temporal", &s.dither);
    ImGui::SliderFloat("Sensib. de corte", &s.sceneCut, 0.04f, 0.30f, "%.2f");

    Section("PROTECAO DE HUD");
    ImGui::Checkbox("Detectar HUD sozinho", &s.hudAuto);
    ImGui::SliderFloat("Tolerancia", &s.hudSense, 0, 1, "%.2f");
    ImGui::SliderFloat("Mira", &s.crosshair, 0, 0.15f, "%.2f");
    ImGui::SliderFloat("Cantos", &s.corners, 0, 0.35f, "%.2f");
    ImGui::SliderFloat("Faixa de cima", &s.topBand, 0, 0.3f, "%.2f");
    ImGui::SliderFloat("Faixa de baixo", &s.bottomBand, 0, 0.3f, "%.2f");
    ImGui::Checkbox("Mostrar mascara (vermelho)", &s.showMask);

    Section("IMAGEM");
    ImGui::Combo("Upscaling", &s.upscale, "Bilinear\0Catmull-Rom\0");
    ImGui::SliderFloat("Nitidez CAS", &s.sharpness, 0, 1, "%.2f");

    Section("DESEMPENHO");
    ImGui::SliderInt("Amostras", &s.samples, 4, 16);
    ImGui::SliderInt("Raio de busca", &s.radius, 2, 7);
    ImGui::Checkbox("VSync (SyncInterval 1)", &s.vsync);
    ImGui::Checkbox("Contador no canto", &s.counter);

    Section("PRESETS");
    auto preset = [&](float blur, float sharp, int samples, int radius) {
        s.blur = blur; s.sharpness = sharp; s.samples = samples; s.radius = radius; s.effects = true;
    };
    if (ImGui::Button("Suave")) preset(0.4f, 0.25f, 8, 5); ImGui::SameLine();
    if (ImGui::Button("Padrao")) preset(0.6f, 0.3f, 8, 5); ImGui::SameLine();
    if (ImGui::Button("Forte")) preset(0.9f, 0.4f, 12, 6); ImGui::SameLine();
    if (ImGui::Button("GPU fraca")) preset(0.5f, 0.0f, 5, 3);
    if (ImGui::Button("Salvar mbe.ini")) SaveSettings(s); ImGui::SameLine();
    if (ImGui::Button("Carregar")) LoadSettings(s);

    Section("ATALHOS");
    ImGui::TextColored(kYellow, "Ctrl+Alt+M"); ImGui::SameLine(); ImGui::TextUnformatted("capturar / parar");
    ImGui::TextColored(kYellow, "Ctrl+Alt+E"); ImGui::SameLine(); ImGui::TextUnformatted("efeitos on/off");
    ImGui::TextColored(kYellow, "Ctrl+Alt+P"); ImGui::SameLine(); ImGui::TextUnformatted("abrir/fechar painel");
    ImGui::Spacing();
    if (st.capturing) { if (ImGui::Button("Parar captura")) a.stop = true; ImGui::SameLine(); }
    if (ImGui::Button("Sair")) a.quit = true;

    ImGui::PopItemWidth();
    ImGui::End();
    return a;
}
}
