#pragma once
#include <d3d11.h>
#include <memory>

struct CapturedFrame {
    ID3D11Texture2D* texture = nullptr; // valida ate Release()
    RECT crop{};                        // area cliente do jogo dentro da textura
};

class Capture {
public:
    Capture();
    ~Capture();
    bool Start(ID3D11Device* device, HWND target, bool allowDuplication);
    void Stop();
    bool Acquire(CapturedFrame& out); // false = nenhum quadro novo
    void Release();
    HANDLE Event() const;             // sinalizado quando chega quadro (WGC)
    bool UsingDuplication() const;
    bool Lost() const;                // janela fechada ou captura perdida
    const char* Status() const;
private:
    struct Impl;
    std::unique_ptr<Impl> p;
};
