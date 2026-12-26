#include "renderer_dx11.h"
#include <d3dcompiler.h>
#include <algorithm>

namespace {
struct alignas(16) Constants {
    float srcTexel[2], lumaTexel[2];
    float strength, sharpness, sceneCut; UINT frameIndex;
    UINT upscaleMode, samples, flags; int radius;
};

ComPtr<ID3DBlob> Compile(const void* code, size_t size, const char* entry, const char* target,
                         std::string& error) {
    ComPtr<ID3DBlob> out, log;
    if (FAILED(D3DCompile(code, size, "mbe.hlsl", nullptr, nullptr, entry, target,
                          D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &out, &log))) {
        error = log ? static_cast<const char*>(log->GetBufferPointer()) : "Falha no D3DCompile";
        return nullptr;
    }
    return out;
}
}

bool Renderer::Init(HWND hwnd, std::string& error) {
    D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_11_0;
    DXGI_SWAP_CHAIN_DESC1 sd{};
    ComPtr<IDXGIDevice> dxgi; ComPtr<IDXGIAdapter> adapter; ComPtr<IDXGIFactory2> factory;
    ComPtr<IDXGISwapChain1> swap1;
    if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
            D3D11_CREATE_DEVICE_BGRA_SUPPORT, &level, 1, D3D11_SDK_VERSION, &device, nullptr, &ctx)) ||
        FAILED(device.As(&dxgi)) || FAILED(dxgi->GetAdapter(&adapter)) ||
        FAILED(adapter->GetParent(IID_PPV_ARGS(&factory)))) {
        error = "Nao foi possivel criar o dispositivo DirectX 11"; return false;
    }
    RECT rc{}; GetClientRect(hwnd, &rc);
    sd.Width = outW = rc.right; sd.Height = outH = rc.bottom;
    sd.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    sd.SampleDesc.Count = 1;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.BufferCount = 2;
    sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    sd.Flags = DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT;
    if (FAILED(factory->CreateSwapChainForHwnd(device.Get(), hwnd, &sd, nullptr, nullptr, &swap1)) ||
        FAILED(swap1.As(&swap))) { error = "Falha ao criar o SwapChain"; return false; }
    factory->MakeWindowAssociation(hwnd, DXGI_MWA_NO_ALT_ENTER);
    swap->SetMaximumFrameLatency(1);
    waitable = swap->GetFrameLatencyWaitableObject();
    Resize(outW, outH);

    HRSRC res = FindResourceW(nullptr, L"MBE_HLSL", MAKEINTRESOURCEW(10) /* RT_RCDATA */);
    if (!res) { error = "Shader nao encontrado no executavel"; return false; }
    const void* code = LockResource(LoadResource(nullptr, res));
    size_t size = SizeofResource(nullptr, res);
    auto v = Compile(code, size, "VSMain", "vs_5_0", error);
    if (!v || FAILED(device->CreateVertexShader(v->GetBufferPointer(), v->GetBufferSize(), nullptr, &vs)))
        return false;
    auto pixel = [&](const char* entry, ComPtr<ID3D11PixelShader>& ps) {
        auto b = Compile(code, size, entry, "ps_5_0", error);
        return b && SUCCEEDED(device->CreatePixelShader(b->GetBufferPointer(), b->GetBufferSize(), nullptr, &ps));
    };
    if (!pixel("PSLuma", psLuma) || !pixel("PSMotion", psMotion) || !pixel("PSMedian", psMedian) ||
        !pixel("PSResidual", psResidual) || !pixel("PSBlur", psBlur) ||
        !pixel("PSUpscale", psUpscale) || !pixel("PSCas", psCas)) return false;

    D3D11_BUFFER_DESC bd{ sizeof(Constants), D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER };
    D3D11_SAMPLER_DESC smp{};
    smp.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    smp.AddressU = smp.AddressV = smp.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    smp.MaxLOD = D3D11_FLOAT32_MAX;
    if (FAILED(device->CreateBuffer(&bd, nullptr, &cb)) || FAILED(device->CreateSamplerState(&smp, &sampler)))
        return false;
    for (auto& t : timers) {
        D3D11_QUERY_DESC q{ D3D11_QUERY_TIMESTAMP_DISJOINT };
        device->CreateQuery(&q, &t.disjoint);
        q.Query = D3D11_QUERY_TIMESTAMP;
        device->CreateQuery(&q, &t.begin); device->CreateQuery(&q, &t.end);
    }
    return true;
}

void Renderer::Resize(UINT w, UINT h) {
    if (!swap || !w || !h) return;
    ctx->OMSetRenderTargets(0, nullptr, nullptr);
    back.Reset(); ctx->Flush();
    swap->ResizeBuffers(0, w, h, DXGI_FORMAT_UNKNOWN, DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT);
    ComPtr<ID3D11Texture2D> b;
    if (SUCCEEDED(swap->GetBuffer(0, IID_PPV_ARGS(&b)))) device->CreateRenderTargetView(b.Get(), nullptr, &back);
    outW = w; outH = h;
}

bool Renderer::Make(Target& t, UINT w, UINT h, DXGI_FORMAT f, UINT mips) {
    if (t.tex && t.w == w && t.h == h) return true;
    t = {};
    D3D11_TEXTURE2D_DESC d{};
    d.Width = w; d.Height = h; d.MipLevels = mips; d.ArraySize = 1; d.Format = f;
    d.SampleDesc.Count = 1;
    d.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
    if (mips != 1) d.MiscFlags = D3D11_RESOURCE_MISC_GENERATE_MIPS;
    if (FAILED(device->CreateTexture2D(&d, nullptr, &t.tex)) ||
        FAILED(device->CreateRenderTargetView(t.tex.Get(), nullptr, &t.rtv)) ||
        FAILED(device->CreateShaderResourceView(t.tex.Get(), nullptr, &t.srv))) { t = {}; return false; }
    t.w = w; t.h = h;
    return true;
}

void Renderer::PushFrame(const CapturedFrame& f) {
    UINT w = f.crop.right - f.crop.left, h = f.crop.bottom - f.crop.top;
    if (src[0].w != w || src[0].h != h) frames = 0;
    cur ^= 1;
    bool ok = true;
    for (int i = 0; i < 2; i++) {
        ok &= Make(src[i], w, h, DXGI_FORMAT_B8G8R8A8_UNORM);
        ok &= Make(luma[i], std::max(w / 4, 16u), std::max(h / 4, 16u), DXGI_FORMAT_R8_UNORM, 3);
    }
    ok &= Make(mvRaw, std::max(w / 8, 8u), std::max(h / 8, 8u), DXGI_FORMAT_R16G16B16A16_FLOAT);
    ok &= Make(mv, mvRaw.w, mvRaw.h, DXGI_FORMAT_R16G16B16A16_FLOAT);
    ok &= Make(residual, 64, 64, DXGI_FORMAT_R16_FLOAT, 7);
    ok &= Make(blurred, w, h, DXGI_FORMAT_B8G8R8A8_UNORM);
    if (!ok) { frames = 0; return; }
    D3D11_BOX box{ (UINT)f.crop.left, (UINT)f.crop.top, 0, (UINT)f.crop.right, (UINT)f.crop.bottom, 1 };
    ctx->CopySubresourceRegion(src[cur].tex.Get(), 0, 0, 0, 0, f.texture, 0, &box);
    frames++; frameIndex++;
}

void Renderer::Pass(ID3D11PixelShader* ps, ID3D11RenderTargetView* rtv, D3D11_VIEWPORT vp,
                    ID3D11ShaderResourceView* a, ID3D11ShaderResourceView* b,
                    ID3D11ShaderResourceView* c, ID3D11ShaderResourceView* d) {
    ID3D11ShaderResourceView* srvs[4] = { a, b, c, d };
    ID3D11ShaderResourceView* none[4] = {};
    ctx->PSSetShaderResources(0, 4, none);
    ctx->OMSetRenderTargets(1, &rtv, nullptr);
    ctx->RSSetViewports(1, &vp);
    ctx->PSSetShaderResources(0, 4, srvs);
    ctx->PSSetShader(ps, nullptr, 0);
    ctx->Draw(3, 0);
    ctx->PSSetShaderResources(0, 4, none);
}

void Renderer::BeginFrame() {
    WaitForSingleObjectEx(waitable, 100, TRUE);
    const float black[4] = { 0.03f, 0.03f, 0.035f, 1 };
    ctx->ClearRenderTargetView(back.Get(), black);
}

void Renderer::RenderEffects(const Settings& s) {
    if (!frames || !src[cur].tex) return;
    ReadTimers();
    Timer& t = timers[timer];
    bool timing = !t.pending && t.disjoint;
    if (timing) { ctx->Begin(t.disjoint.Get()); ctx->End(t.begin.Get()); }

    ctx->IASetInputLayout(nullptr);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->VSSetShader(vs.Get(), nullptr, 0);
    ctx->RSSetState(nullptr);
    ctx->OMSetBlendState(nullptr, nullptr, 0xffffffff);
    ctx->PSSetSamplers(0, 1, sampler.GetAddressOf());

    Constants c{};
    c.srcTexel[0] = 1.f / src[cur].w; c.srcTexel[1] = 1.f / src[cur].h;
    c.lumaTexel[0] = 1.f / luma[cur].w; c.lumaTexel[1] = 1.f / luma[cur].h;
    c.strength = s.blur; c.sharpness = s.sharpness; c.sceneCut = s.sceneCut;
    c.frameIndex = frameIndex; c.upscaleMode = s.upscale;
    c.samples = std::clamp(s.samples, 4, 16); c.radius = std::clamp(s.radius, 2, 7);
    c.flags = (s.antiGhost ? 1u : 0u) | (s.dither ? 2u : 0u);
    ctx->UpdateSubresource(cb.Get(), 0, nullptr, &c, 0, 0);
    ctx->PSSetConstantBuffers(0, 1, cb.GetAddressOf());

    auto full = [](const Target& x) { return D3D11_VIEWPORT{ 0, 0, (float)x.w, (float)x.h, 0, 1 }; };
    auto lumaPass = [&](UINT i) {
        Pass(psLuma.Get(), luma[i].rtv.Get(), full(luma[i]), src[i].srv.Get());
        ctx->OMSetRenderTargets(0, nullptr, nullptr);
        ctx->GenerateMips(luma[i].srv.Get());
    };

    ID3D11ShaderResourceView* image = src[cur].srv.Get();
    if (s.effects && s.blur > 0 && frames >= 2) {
        UINT prev = cur ^ 1;
        // Recalcula as duas lumas: custo baixo e evita historico velho ao religar efeitos
        lumaPass(prev); lumaPass(cur);
        Pass(psMotion.Get(), mvRaw.rtv.Get(), full(mvRaw), luma[cur].srv.Get(), luma[prev].srv.Get());
        Pass(psMedian.Get(), mv.rtv.Get(), full(mv), mvRaw.srv.Get());
        Pass(psResidual.Get(), residual.rtv.Get(), full(residual),
             luma[cur].srv.Get(), luma[prev].srv.Get(), mv.srv.Get());
        ctx->OMSetRenderTargets(0, nullptr, nullptr);
        ctx->GenerateMips(residual.srv.Get());
        Pass(psBlur.Get(), blurred.rtv.Get(), full(blurred),
             src[cur].srv.Get(), src[prev].srv.Get(), mv.srv.Get(), residual.srv.Get());
        image = blurred.srv.Get();
    }

    // Mantem a proporcao (barras pretas se necessario)
    float scale = std::min((float)outW / src[cur].w, (float)outH / src[cur].h);
    UINT dw = std::max(1u, (UINT)(src[cur].w * scale)), dh = std::max(1u, (UINT)(src[cur].h * scale));
    D3D11_VIEWPORT dst{ (float)((outW - dw) / 2), (float)((outH - dh) / 2), (float)dw, (float)dh, 0, 1 };
    if (!s.effects && c.upscaleMode) { c.upscaleMode = 0; ctx->UpdateSubresource(cb.Get(), 0, nullptr, &c, 0, 0); }
    if (s.effects && s.sharpness > 0 && Make(scaled, dw, dh, DXGI_FORMAT_B8G8R8A8_UNORM)) {
        Pass(psUpscale.Get(), scaled.rtv.Get(), full(scaled), image);
        Pass(psCas.Get(), back.Get(), dst, scaled.srv.Get());
    } else {
        Pass(psUpscale.Get(), back.Get(), dst, image);
    }

    if (timing) {
        ctx->End(t.end.Get()); ctx->End(t.disjoint.Get());
        t.pending = true; timer = (timer + 1) % 4;
    }
}

void Renderer::ReadTimers() {
    for (auto& t : timers) {
        D3D11_QUERY_DATA_TIMESTAMP_DISJOINT d{}; UINT64 a = 0, b = 0;
        const UINT f = D3D11_ASYNC_GETDATA_DONOTFLUSH;
        if (!t.pending || ctx->GetData(t.disjoint.Get(), &d, sizeof(d), f) != S_OK) continue;
        if (ctx->GetData(t.begin.Get(), &a, sizeof(a), f) == S_OK &&
            ctx->GetData(t.end.Get(), &b, sizeof(b), f) == S_OK && !d.Disjoint)
            gpuMs = float((b - a) * 1000.0 / d.Frequency);
        t.pending = false;
    }
}

void Renderer::Present(bool vsync) {
    swap->Present(vsync ? 1 : 0, 0);
}
