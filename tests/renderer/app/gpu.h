#pragma once
// D3D11 + DXGI flip-model rendering for the test renderer. All GPU/Win32 code lives here and in the other app/ files;
// the logic that needs unit tests lives in ../core.
#include "adapter_select.h"
#include "domain/result.h"
#include "platform/com_ptr.h"

#include <d3d11.h>
#include <dxgi1_6.h>

#include <cstdint>
#include <memory>
#include <vector>

namespace ludoris::renderer {

struct AdapterHandle {
    AdapterInfo info;
    ComPtr<IDXGIAdapter1> adapter;
};

struct AdapterEnumeration {
    std::vector<AdapterHandle> adapters;
    std::vector<int> highPerformanceOrder;  // indices, DXGI "high performance" preference first
};

Result<AdapterEnumeration> enumerateAdapters();

class GpuRenderer {
public:
    static Result<std::unique_ptr<GpuRenderer>> createDevice(const AdapterHandle& adapter);
    ~GpuRenderer();

    // Creates the flip-model swap chain (FLIP_DISCARD, windowed) and the offscreen target at `renderScale`.
    Status attachWindow(HWND hwnd, int width, int height, double renderScale, std::uint64_t seed);
    Status setRenderScale(double renderScale);

    // Compiles `count` pixel shaders that differ by `nonce` and draws each once into the offscreen target, so the driver
    // has to compile and store them. drawFrame sets all state again afterwards.
    Status compileShaders(int count, std::uint64_t nonce);
    // Records one frame (scene + optional ALU-load passes + blit). Does not present.
    void drawFrame(double timeS, std::int64_t gpuLoad);
    HRESULT present(int interval);

    bool tearingSupported() const { return tearing_; }
    int offscreenWidth() const { return offW_; }
    int offscreenHeight() const { return offH_; }

private:
    GpuRenderer() = default;
    Status createPipeline();
    Status createOffscreen(double scale);
    void updateConstants(double timeS, std::uint32_t loopCount);

    ComPtr<IDXGIFactory2> factory_;
    ComPtr<ID3D11Device> device_;
    ComPtr<ID3D11DeviceContext> ctx_;
    ComPtr<IDXGISwapChain1> swapChain_;
    ComPtr<ID3D11RenderTargetView> backRtv_;
    ComPtr<ID3D11Texture2D> offTex_;
    ComPtr<ID3D11RenderTargetView> offRtv_;
    ComPtr<ID3D11ShaderResourceView> offSrv_;
    ComPtr<ID3D11VertexShader> vsScene_, vsFull_;
    ComPtr<ID3D11PixelShader> psScene_, psLoad_, psBlit_;
    ComPtr<ID3D11Buffer> constants_;
    ComPtr<ID3D11BlendState> alphaBlend_, additiveBlend_, opaque_;
    ComPtr<ID3D11RasterizerState> raster_;
    ComPtr<ID3D11SamplerState> sampler_;
    int winW_ = 0, winH_ = 0, offW_ = 0, offH_ = 0;
    std::uint32_t seed32_ = 1;
    bool tearing_ = false;
};

}  // namespace ludoris::renderer
