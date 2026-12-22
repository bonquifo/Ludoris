// Self-owned PE fixture: d3d11.dll and dxgi.dll are delay-loaded. Never executed.
#include <windows.h>
#include <d3d11.h>
#include <dxgi.h>

int main(int argc, char**) {
    if (argc > 1000) {
        IDXGIFactory1* factory = nullptr;
        CreateDXGIFactory1(IID_PPV_ARGS(&factory));
        ID3D11Device* device = nullptr;
        D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &device, nullptr, nullptr);
    }
    return 0;
}
