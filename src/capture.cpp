#include "capture.h"
#include <dwmapi.h>
#include <dxgi1_2.h>
#include <wrl/client.h>
#include <inspectable.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Graphics.h>
#include <winrt/Windows.Graphics.Capture.h>
#include <winrt/Windows.Graphics.DirectX.h>
#include <winrt/Windows.Graphics.DirectX.Direct3D11.h>
#include <windows.graphics.capture.interop.h>
#include <windows.graphics.directx.direct3d11.interop.h>
#include <algorithm>

using Microsoft::WRL::ComPtr;
namespace wgc = winrt::Windows::Graphics::Capture;
namespace wgdx = winrt::Windows::Graphics::DirectX;

struct Capture::Impl {
    HWND target = nullptr;
    HANDLE event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    bool duplication = false, lost = false, held = false;
    ComPtr<ID3D11Device> device;
    // WGC
    wgc::GraphicsCaptureItem item{ nullptr };
    wgc::Direct3D11CaptureFramePool pool{ nullptr };
    wgc::GraphicsCaptureSession session{ nullptr };
    wgdx::Direct3D11::IDirect3DDevice rtDevice{ nullptr };
    wgc::Direct3D11CaptureFrame frame{ nullptr };
    winrt::Windows::Graphics::SizeInt32 size{};
    // Desktop Duplication
    ComPtr<IDXGIOutputDuplication> dup;
    RECT monitor{};
    ULONGLONG lastAccepted = 0;
    ComPtr<ID3D11Texture2D> tex;

    ~Impl() { CloseHandle(event); }

    bool StartWgc() {
        try {
            if (!wgc::GraphicsCaptureSession::IsSupported()) return false;
            auto interop = winrt::get_activation_factory<wgc::GraphicsCaptureItem, IGraphicsCaptureItemInterop>();
            winrt::check_hresult(interop->CreateForWindow(target,
                winrt::guid_of<wgc::IGraphicsCaptureItem>(), winrt::put_abi(item)));
            ComPtr<IDXGIDevice> dxgi;
            winrt::check_hresult(device.As(&dxgi));
            winrt::check_hresult(CreateDirect3D11DeviceFromDXGIDevice(dxgi.Get(),
                reinterpret_cast<::IInspectable**>(winrt::put_abi(rtDevice))));
            size = item.Size();
            pool = wgc::Direct3D11CaptureFramePool::CreateFreeThreaded(
                rtDevice, wgdx::DirectXPixelFormat::B8G8R8A8UIntNormalized, 2, size);
            HANDLE ev = event;
            pool.FrameArrived([ev](auto&&, auto&&) { SetEvent(ev); });
            session = pool.CreateCaptureSession(item);
            try { session.IsCursorCaptureEnabled(false); } catch (...) {}
            session.StartCapture();
            return true;
        } catch (...) { return false; }
    }

    bool StartDuplication() {
        ComPtr<IDXGIDevice> dxgi; ComPtr<IDXGIAdapter> adapter;
        if (FAILED(device.As(&dxgi)) || FAILED(dxgi->GetAdapter(&adapter))) return false;
        HMONITOR mon = MonitorFromWindow(target, MONITOR_DEFAULTTONEAREST);
        ComPtr<IDXGIOutput> output;
        for (UINT i = 0; adapter->EnumOutputs(i, &output) == S_OK; ++i) {
            DXGI_OUTPUT_DESC d{}; output->GetDesc(&d);
            if (d.Monitor == mon) {
                ComPtr<IDXGIOutput1> o1;
                monitor = d.DesktopCoordinates;
                return SUCCEEDED(output.As(&o1)) && SUCCEEDED(o1->DuplicateOutput(device.Get(), &dup));
            }
            output.Reset();
        }
        return false;
    }

    // Recorta a borda/barra de titulo no modo janela
    bool ClientCrop(RECT& crop, UINT texW, UINT texH) {
        RECT client{}; POINT origin{};
        if (!GetClientRect(target, &client) || !ClientToScreen(target, &origin)) return false;
        RECT base = monitor;
        if (!duplication &&
            FAILED(DwmGetWindowAttribute(target, DWMWA_EXTENDED_FRAME_BOUNDS, &base, sizeof(base))))
            return false;
        LONG x = origin.x - base.left, y = origin.y - base.top;
        crop.left = std::clamp<LONG>(x, 0, texW);
        crop.top = std::clamp<LONG>(y, 0, texH);
        crop.right = std::clamp<LONG>(x + client.right, 0, texW);
        crop.bottom = std::clamp<LONG>(y + client.bottom, 0, texH);
        return crop.right - crop.left >= 64 && crop.bottom - crop.top >= 64;
    }
};

Capture::Capture() : p(std::make_unique<Impl>()) {}
Capture::~Capture() { Stop(); }

bool Capture::Start(ID3D11Device* device, HWND target, bool allowDuplication) {
    Stop();
    p->device = device; p->target = target; p->lost = false; p->duplication = false;
    if (p->StartWgc()) return true;
    if (allowDuplication && p->StartDuplication()) { p->duplication = true; return true; }
    Stop();
    return false;
}

void Capture::Stop() {
    Release();
    try {
        if (p->session) p->session.Close();
        if (p->pool) p->pool.Close();
    } catch (...) {}
    p->session = nullptr; p->pool = nullptr; p->item = nullptr; p->rtDevice = nullptr;
    p->dup.Reset(); p->target = nullptr;
}

bool Capture::Acquire(CapturedFrame& out) {
    if (!p->target) return false;
    if (!IsWindow(p->target)) { p->lost = true; return false; }
    Release();
    if (p->duplication) {
        if (!p->dup) { if (!p->StartDuplication()) { Sleep(100); return false; } }
        DXGI_OUTDUPL_FRAME_INFO info{}; ComPtr<IDXGIResource> res;
        HRESULT hr = p->dup->AcquireNextFrame(8, &info, &res);
        if (hr == DXGI_ERROR_WAIT_TIMEOUT) return false;
        if (FAILED(hr)) { p->dup.Reset(); return false; } // recria no proximo ciclo
        p->held = true;
        // Ignora so-cursor e atualizacoes muito proximas (nao sao quadros do jogo a 30 FPS)
        ULONGLONG now = GetTickCount64();
        if (!info.LastPresentTime.QuadPart || now - p->lastAccepted < 20 || FAILED(res.As(&p->tex))) {
            Release(); return false;
        }
        p->lastAccepted = now;
    } else {
        try {
            for (auto f = p->pool.TryGetNextFrame(); f; f = p->pool.TryGetNextFrame()) {
                if (p->frame) p->frame.Close();
                p->frame = f; // fica sempre com o mais novo
            }
            if (!p->frame) return false;
            p->held = true;
            auto s = p->frame.ContentSize();
            if (s.Width != p->size.Width || s.Height != p->size.Height) {
                p->size = s; Release();
                p->pool.Recreate(p->rtDevice, wgdx::DirectXPixelFormat::B8G8R8A8UIntNormalized, 2, s);
                return false;
            }
            auto access = p->frame.Surface().as<
                ::Windows::Graphics::DirectX::Direct3D11::IDirect3DDxgiInterfaceAccess>();
            winrt::check_hresult(access->GetInterface(IID_PPV_ARGS(p->tex.ReleaseAndGetAddressOf())));
        } catch (...) { p->lost = true; return false; }
    }
    D3D11_TEXTURE2D_DESC d{}; p->tex->GetDesc(&d);
    if (d.Format != DXGI_FORMAT_B8G8R8A8_UNORM || !p->ClientCrop(out.crop, d.Width, d.Height)) {
        Release(); return false;
    }
    out.texture = p->tex.Get();
    return true;
}

void Capture::Release() {
    p->tex.Reset();
    if (p->held && p->duplication && p->dup) p->dup->ReleaseFrame();
    if (p->frame) { try { p->frame.Close(); } catch (...) {} p->frame = nullptr; }
    p->held = false;
}

HANDLE Capture::Event() const { return p->event; }
bool Capture::UsingDuplication() const { return p->duplication; }
bool Capture::Lost() const { return p->lost; }
const char* Capture::Status() const {
    if (!p->target) return "parada";
    return p->duplication ? "Desktop Duplication" : "Windows Graphics Capture";
}
