#pragma once
#include <d3d11.h>
#include <dxgi1_3.h>
#include <wrl/client.h>
#include <string>
#include "capture.h"
#include "settings.h"

using Microsoft::WRL::ComPtr;

struct Target {
    ComPtr<ID3D11Texture2D> tex;
    ComPtr<ID3D11RenderTargetView> rtv;
    ComPtr<ID3D11ShaderResourceView> srv;
    UINT w = 0, h = 0;
};

class Renderer {
public:
    bool Init(HWND hwnd, std::string& error);
    void Resize(UINT w, UINT h);
    void PushFrame(const CapturedFrame& frame); // Frame(t) vira Frame(t-1)
    void ResetHistory() { frames = 0; }
    void BeginFrame();                          // espera a fila e limpa a tela
    void RenderEffects(const Settings& s, bool newFrame);
    void BindBackBuffer() { ctx->OMSetRenderTargets(1, back.GetAddressOf(), nullptr); }
    void Present(bool vsync);
    float GpuMs() const { return gpuMs; }
    ID3D11Device* Device() const { return device.Get(); }
    ID3D11DeviceContext* Context() const { return ctx.Get(); }
private:
    bool Make(Target& t, UINT w, UINT h, DXGI_FORMAT f, UINT mips = 1);
    void Pass(ID3D11PixelShader* ps, ID3D11RenderTargetView* rtv, D3D11_VIEWPORT vp,
              ID3D11ShaderResourceView* a, ID3D11ShaderResourceView* b = nullptr,
              ID3D11ShaderResourceView* c = nullptr, ID3D11ShaderResourceView* d = nullptr,
              ID3D11ShaderResourceView* e = nullptr);
    void Process(const Settings& s);
    void ReadTimers();

    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> ctx;
    ComPtr<IDXGISwapChain2> swap;
    ComPtr<ID3D11RenderTargetView> back;
    HANDLE waitable = nullptr;
    ComPtr<ID3D11VertexShader> vs;
    ComPtr<ID3D11PixelShader> psHud, psMask, psLuma, psCoarse, psRefine, psMedian, psResidual, psBlur, psUpscale, psCas;
    ComPtr<ID3D11Buffer> cb;
    ComPtr<ID3D11SamplerState> sampler;
    bool blurValid = false;
    UINT lumaFrame[2] = {};
    Target src[2], luma[2], hud[2], hudMask, mvCoarse, mvRaw, mv, residual, blurred, scaled;
    struct Timer { ComPtr<ID3D11Query> disjoint, begin, end; bool pending = false; } timers[4];
    UINT outW = 0, outH = 0, cur = 0, frames = 0, frameIndex = 0, timer = 0;
    float gpuMs = 0;
};
