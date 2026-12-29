#include "gpu.h"

#include "renderer_limits.h"
#include "spec_parse.h"
#include "platform/text.h"

#include <d3dcompiler.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>

// Bytecode generated at build time by fxc (SM 5.0): `const BYTE g_<entry>[]`.
namespace shader_bytes {
#include "VSScene.h"
#include "PSScene.h"
#include "VSFull.h"
#include "PSLoad.h"
#include "PSBlit.h"
}  // namespace shader_bytes

namespace ludoris::renderer {

namespace {

constexpr std::uint32_t kQuadCount = 3000;
constexpr std::uint32_t kRingCount = 1500;

struct FrameConstants {
    float time;
    float aspect;
    std::uint32_t seed;
    std::uint32_t loopCount;
    std::uint32_t quadCount;
    std::uint32_t ringCount;
    float pad[2];
};
static_assert(sizeof(FrameConstants) == 32);

Error gpuError(const char* what, HRESULT hr) {
    char buf[32];
    std::snprintf(buf, sizeof buf, "0x%08lX", static_cast<unsigned long>(hr));
    return makeError(ErrorCode::ProviderFailure, Subsystem::Capture, std::string("D3D/DXGI failure: ") + what, buf);
}

}  // namespace

Result<AdapterEnumeration> enumerateAdapters() {
    ComPtr<IDXGIFactory1> factory;
    if (HRESULT hr = CreateDXGIFactory1(__uuidof(IDXGIFactory1), factory.putVoid()); FAILED(hr)) return gpuError("CreateDXGIFactory1", hr);

    AdapterEnumeration out;
    for (UINT i = 0;; ++i) {
        ComPtr<IDXGIAdapter1> a;
        if (factory->EnumAdapters1(i, a.put()) == DXGI_ERROR_NOT_FOUND) break;
        DXGI_ADAPTER_DESC1 d{};
        if (FAILED(a->GetDesc1(&d))) continue;
        AdapterHandle h;
        h.info.index = static_cast<int>(i);
        h.info.name = toUtf8(d.Description);
        h.info.vendorId = d.VendorId;
        h.info.deviceId = d.DeviceId;
        h.info.luid = (static_cast<std::uint64_t>(static_cast<std::uint32_t>(d.AdapterLuid.HighPart)) << 32) | d.AdapterLuid.LowPart;
        h.info.software = (d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) != 0;
        h.info.dedicatedVideoMemory = d.DedicatedVideoMemory;
        h.adapter = a;
        out.adapters.push_back(std::move(h));
    }

    ComPtr<IDXGIFactory6> f6;
    if (SUCCEEDED(factory->QueryInterface(__uuidof(IDXGIFactory6), f6.putVoid()))) {
        for (UINT i = 0;; ++i) {
            ComPtr<IDXGIAdapter1> a;
            if (f6->EnumAdapterByGpuPreference(i, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, __uuidof(IDXGIAdapter1), a.putVoid()) ==
                DXGI_ERROR_NOT_FOUND)
                break;
            DXGI_ADAPTER_DESC1 d{};
            if (FAILED(a->GetDesc1(&d))) continue;
            const std::uint64_t luid = (static_cast<std::uint64_t>(static_cast<std::uint32_t>(d.AdapterLuid.HighPart)) << 32) | d.AdapterLuid.LowPart;
            for (const auto& h : out.adapters)
                if (h.info.luid == luid) out.highPerformanceOrder.push_back(h.info.index);
        }
    }
    return out;
}

Result<std::unique_ptr<GpuRenderer>> GpuRenderer::createDevice(const AdapterHandle& adapter) {
    std::unique_ptr<GpuRenderer> r(new GpuRenderer());
    const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0};
    D3D_FEATURE_LEVEL got{};
    HRESULT hr = D3D11CreateDevice(adapter.adapter.get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, 0, levels, static_cast<UINT>(std::size(levels)),
                                   D3D11_SDK_VERSION, r->device_.put(), &got, r->ctx_.put());
    if (FAILED(hr)) return gpuError("D3D11CreateDevice", hr);
    ComPtr<IDXGIDevice> dxgiDevice;
    ComPtr<IDXGIAdapter> parent;
    if (FAILED(hr = r->device_.as(dxgiDevice)) || FAILED(hr = dxgiDevice->GetParent(__uuidof(IDXGIAdapter), parent.putVoid())) ||
        FAILED(hr = parent->GetParent(__uuidof(IDXGIFactory2), r->factory_.putVoid())))
        return gpuError("device factory", hr);
    ComPtr<IDXGIFactory5> f5;
    BOOL tearing = FALSE;
    if (SUCCEEDED(r->factory_.as(f5)) && SUCCEEDED(f5->CheckFeatureSupport(DXGI_FEATURE_PRESENT_ALLOW_TEARING, &tearing, sizeof tearing)))
        r->tearing_ = tearing != FALSE;
    LUDORIS_CHECK(r->createPipeline());
    return r;
}

GpuRenderer::~GpuRenderer() {
    if (ctx_) {
        ctx_->ClearState();
        ctx_->Flush();
    }
}

Status GpuRenderer::createPipeline() {
    HRESULT hr = S_OK;
    if (FAILED(hr = device_->CreateVertexShader(shader_bytes::g_VSScene, sizeof shader_bytes::g_VSScene, nullptr, vsScene_.put()))) return gpuError("VSScene", hr);
    if (FAILED(hr = device_->CreateVertexShader(shader_bytes::g_VSFull, sizeof shader_bytes::g_VSFull, nullptr, vsFull_.put()))) return gpuError("VSFull", hr);
    if (FAILED(hr = device_->CreatePixelShader(shader_bytes::g_PSScene, sizeof shader_bytes::g_PSScene, nullptr, psScene_.put()))) return gpuError("PSScene", hr);
    if (FAILED(hr = device_->CreatePixelShader(shader_bytes::g_PSLoad, sizeof shader_bytes::g_PSLoad, nullptr, psLoad_.put()))) return gpuError("PSLoad", hr);
    if (FAILED(hr = device_->CreatePixelShader(shader_bytes::g_PSBlit, sizeof shader_bytes::g_PSBlit, nullptr, psBlit_.put()))) return gpuError("PSBlit", hr);

    D3D11_BUFFER_DESC bd{};
    bd.ByteWidth = sizeof(FrameConstants);
    bd.Usage = D3D11_USAGE_DYNAMIC;
    bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    if (FAILED(hr = device_->CreateBuffer(&bd, nullptr, constants_.put()))) return gpuError("constant buffer", hr);

    D3D11_BLEND_DESC blend{};
    blend.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    if (FAILED(hr = device_->CreateBlendState(&blend, opaque_.put()))) return gpuError("opaque blend", hr);
    blend.RenderTarget[0].BlendEnable = TRUE;
    blend.RenderTarget[0].SrcBlend = D3D11_BLEND_SRC_ALPHA;
    blend.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
    blend.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
    blend.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
    blend.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ZERO;
    blend.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
    if (FAILED(hr = device_->CreateBlendState(&blend, alphaBlend_.put()))) return gpuError("alpha blend", hr);
    blend.RenderTarget[0].SrcBlend = D3D11_BLEND_ONE;
    blend.RenderTarget[0].DestBlend = D3D11_BLEND_ONE;
    if (FAILED(hr = device_->CreateBlendState(&blend, additiveBlend_.put()))) return gpuError("additive blend", hr);

    D3D11_RASTERIZER_DESC rd{};
    rd.FillMode = D3D11_FILL_SOLID;
    rd.CullMode = D3D11_CULL_NONE;
    rd.DepthClipEnable = TRUE;
    if (FAILED(hr = device_->CreateRasterizerState(&rd, raster_.put()))) return gpuError("rasterizer", hr);

    D3D11_SAMPLER_DESC sd{};
    sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.MaxLOD = D3D11_FLOAT32_MAX;
    if (FAILED(hr = device_->CreateSamplerState(&sd, sampler_.put()))) return gpuError("sampler", hr);
    return Ok();
}

Status GpuRenderer::createOffscreen(double scale) {
    offSrv_.reset();
    offRtv_.reset();
    offTex_.reset();
    offW_ = std::max(limits::kMinRenderTarget, static_cast<int>(std::lround(winW_ * scale)));
    offH_ = std::max(limits::kMinRenderTarget, static_cast<int>(std::lround(winH_ * scale)));
    D3D11_TEXTURE2D_DESC td{};
    td.Width = static_cast<UINT>(offW_);
    td.Height = static_cast<UINT>(offH_);
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    HRESULT hr = device_->CreateTexture2D(&td, nullptr, offTex_.put());
    if (FAILED(hr)) return gpuError("offscreen texture", hr);
    if (FAILED(hr = device_->CreateRenderTargetView(offTex_.get(), nullptr, offRtv_.put()))) return gpuError("offscreen RTV", hr);
    if (FAILED(hr = device_->CreateShaderResourceView(offTex_.get(), nullptr, offSrv_.put()))) return gpuError("offscreen SRV", hr);
    return Ok();
}

Status GpuRenderer::attachWindow(HWND hwnd, int width, int height, double renderScale, std::uint64_t seed) {
    winW_ = width;
    winH_ = height;
    seed32_ = static_cast<std::uint32_t>(seed ^ (seed >> 32));

    DXGI_SWAP_CHAIN_DESC1 sd{};
    sd.Width = static_cast<UINT>(width);
    sd.Height = static_cast<UINT>(height);
    sd.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.SampleDesc.Count = 1;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.BufferCount = 3;
    sd.Scaling = DXGI_SCALING_STRETCH;
    sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    sd.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
    sd.Flags = tearing_ ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0;
    HRESULT hr = factory_->CreateSwapChainForHwnd(device_.get(), hwnd, &sd, nullptr, nullptr, swapChain_.put());
    if (FAILED(hr)) return gpuError("CreateSwapChainForHwnd (flip-model)", hr);
    factory_->MakeWindowAssociation(hwnd, DXGI_MWA_NO_ALT_ENTER | DXGI_MWA_NO_WINDOW_CHANGES);  // never exclusive fullscreen

    ComPtr<ID3D11Texture2D> back;
    if (FAILED(hr = swapChain_->GetBuffer(0, __uuidof(ID3D11Texture2D), back.putVoid()))) return gpuError("GetBuffer", hr);
    if (FAILED(hr = device_->CreateRenderTargetView(back.get(), nullptr, backRtv_.put()))) return gpuError("backbuffer RTV", hr);
    return createOffscreen(renderScale);
}

Status GpuRenderer::setRenderScale(double renderScale) {
    ctx_->OMSetRenderTargets(0, nullptr, nullptr);
    return createOffscreen(renderScale);
}

void GpuRenderer::updateConstants(double timeS, std::uint32_t loopCount) {
    D3D11_MAPPED_SUBRESOURCE m{};
    if (FAILED(ctx_->Map(constants_.get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) return;
    FrameConstants c{};
    c.time = static_cast<float>(std::fmod(timeS, 3600.0));
    c.aspect = static_cast<float>(offW_) / static_cast<float>(offH_);
    c.seed = seed32_;
    c.loopCount = loopCount;
    c.quadCount = kQuadCount;
    c.ringCount = kRingCount;
    std::memcpy(m.pData, &c, sizeof c);
    ctx_->Unmap(constants_.get(), 0);
}

Status GpuRenderer::compileShaders(int count, std::uint64_t nonce) {
    ID3D11RenderTargetView* off = offRtv_.get();
    const float blendFactor[4] = {0, 0, 0, 0};
    ctx_->OMSetRenderTargets(1, &off, nullptr);
    D3D11_VIEWPORT vp{0, 0, static_cast<float>(offW_), static_cast<float>(offH_), 0, 1};
    ctx_->RSSetViewports(1, &vp);
    ctx_->RSSetState(raster_.get());
    ctx_->IASetInputLayout(nullptr);
    ctx_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx_->OMSetBlendState(opaque_.get(), blendFactor, 0xFFFFFFFF);
    ctx_->VSSetShader(vsFull_.get(), nullptr, 0);
    for (int i = 0; i < count; ++i) {
        const std::string source = "float4 main(float4 p : SV_Position) : SV_Target { float v = " +
                                   std::to_string((nonce % 1'000'000 + static_cast<std::uint64_t>(i)) % 1'000'000) +
                                   ".0 * 0.000001 + p.x * 0.001; [unroll] for (int i = 0; i < 24; ++i) v = frac(v * 1.618 + 0.1); "
                                   "return float4(v, v * 0.5, v * 0.25, 1.0); }";
        ComPtr<ID3DBlob> code;
        ComPtr<ID3DBlob> errors;
        HRESULT hr = D3DCompile(source.data(), source.size(), nullptr, nullptr, nullptr, "main", "ps_5_0", 0, 0, code.put(), errors.put());
        if (FAILED(hr)) return gpuError("D3DCompile", hr);
        ComPtr<ID3D11PixelShader> shader;
        if (FAILED(hr = device_->CreatePixelShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, shader.put())))
            return gpuError("runtime pixel shader", hr);
        ctx_->PSSetShader(shader.get(), nullptr, 0);
        ctx_->Draw(3, 0);
    }
    ctx_->PSSetShader(nullptr, nullptr, 0);
    return Ok();
}

void GpuRenderer::drawFrame(double timeS, std::int64_t gpuLoad) {
    ID3D11Buffer* cb = constants_.get();
    const float blendFactor[4] = {0, 0, 0, 0};

    // Scene pass into the (possibly scaled) offscreen target.
    ID3D11RenderTargetView* off = offRtv_.get();
    ctx_->OMSetRenderTargets(1, &off, nullptr);
    D3D11_VIEWPORT vp{0, 0, static_cast<float>(offW_), static_cast<float>(offH_), 0, 1};
    ctx_->RSSetViewports(1, &vp);
    ctx_->RSSetState(raster_.get());
    const float clear[4] = {0.02f, 0.03f + 0.02f * static_cast<float>(std::sin(timeS * 0.5)), 0.06f, 1.0f};
    ctx_->ClearRenderTargetView(off, clear);
    ctx_->IASetInputLayout(nullptr);
    ctx_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    ctx_->VSSetConstantBuffers(0, 1, &cb);
    ctx_->PSSetConstantBuffers(0, 1, &cb);
    updateConstants(timeS, 0);
    ctx_->OMSetBlendState(alphaBlend_.get(), blendFactor, 0xFFFFFFFF);
    ctx_->VSSetShader(vsScene_.get(), nullptr, 0);
    ctx_->PSSetShader(psScene_.get(), nullptr, 0);
    ctx_->DrawInstanced(4, kQuadCount + kRingCount, 0, 0);

    // ALU load: a fullscreen pixel shader loop, split into draws that each stay under the pixel-iteration budget.
    if (gpuLoad > 0) {
        ctx_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx_->OMSetBlendState(additiveBlend_.get(), blendFactor, 0xFFFFFFFF);
        ctx_->VSSetShader(vsFull_.get(), nullptr, 0);
        ctx_->PSSetShader(psLoad_.get(), nullptr, 0);
        const std::int64_t chunk = gpuLoadChunk(static_cast<std::int64_t>(offW_) * offH_);
        for (std::int64_t left = gpuLoad; left > 0; left -= chunk) {
            updateConstants(timeS, static_cast<std::uint32_t>(std::min(left, chunk)));
            ctx_->Draw(3, 0);
        }
    }

    // Blit to the swap chain back buffer (scales offscreen -> window size).
    ID3D11RenderTargetView* back = backRtv_.get();
    ctx_->OMSetRenderTargets(1, &back, nullptr);
    D3D11_VIEWPORT bvp{0, 0, static_cast<float>(winW_), static_cast<float>(winH_), 0, 1};
    ctx_->RSSetViewports(1, &bvp);
    ctx_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx_->OMSetBlendState(opaque_.get(), blendFactor, 0xFFFFFFFF);
    ctx_->VSSetShader(vsFull_.get(), nullptr, 0);
    ctx_->PSSetShader(psBlit_.get(), nullptr, 0);
    ID3D11ShaderResourceView* srv = offSrv_.get();
    ID3D11SamplerState* smp = sampler_.get();
    ctx_->PSSetShaderResources(0, 1, &srv);
    ctx_->PSSetSamplers(0, 1, &smp);
    ctx_->Draw(3, 0);
    ID3D11ShaderResourceView* none = nullptr;
    ctx_->PSSetShaderResources(0, 1, &none);
}

HRESULT GpuRenderer::present(int interval) {
    const UINT flags = (interval == 0 && tearing_) ? DXGI_PRESENT_ALLOW_TEARING : 0;
    return swapChain_->Present(static_cast<UINT>(interval), flags);
}

}  // namespace ludoris::renderer
