#include "dxgi_provider.h"

#include "../platform/com_ptr.h"
#include "text_util.h"

#include <windows.h>
#include <winternl.h>
#include <dxgi1_6.h>
#include <d3dkmthk.h>
#include <initguid.h>   // the DXCore adapter attribute GUIDs are defined here, once
#include <dxcore.h>

#include <cstdio>
#include <map>

#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "dxcore.lib")

namespace ludoris::inventory {

std::string formatUmdVersion(long long packed) {
    const auto v = static_cast<unsigned long long>(packed);
    char buf[48];
    std::snprintf(buf, sizeof(buf), "%u.%u.%u.%u", static_cast<unsigned>((v >> 48) & 0xFFFF), static_cast<unsigned>((v >> 32) & 0xFFFF),
                  static_cast<unsigned>((v >> 16) & 0xFFFF), static_cast<unsigned>(v & 0xFFFF));
    return buf;
}

bool isBasicRenderDriver(unsigned vendorId, unsigned deviceId, const std::string& name) {
    if (vendorId == kVendorMicrosoft && deviceId == 0x8C) return true;
    return name.find("Microsoft Basic Render Driver") != std::string::npos;
}

namespace {

std::string ntstatusText(NTSTATUS s) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "NTSTATUS 0x%08lX", static_cast<unsigned long>(s));
    return buf;
}

struct KmtAdapter {
    D3DKMT_HANDLE handle = 0;
    ~KmtAdapter() {
        if (handle) {
            D3DKMT_CLOSEADAPTER close{handle};
            D3DKMTCloseAdapter(&close);
        }
    }
};

// Whether each adapter is part of the processor, by LUID, as DXCore reports it. Empty when DXCore cannot say.
std::map<std::string, bool> integratedByLuid() {
    std::map<std::string, bool> out;
    ComPtr<IDXCoreAdapterFactory> factory;
    if (FAILED(DXCoreCreateAdapterFactory(__uuidof(IDXCoreAdapterFactory), factory.putVoid()))) return out;
    const GUID attributes[] = {DXCORE_ADAPTER_ATTRIBUTE_D3D11_GRAPHICS};
    ComPtr<IDXCoreAdapterList> list;
    if (FAILED(factory->CreateAdapterList(1, attributes, __uuidof(IDXCoreAdapterList), list.putVoid()))) return out;
    for (std::uint32_t i = 0; i < list->GetAdapterCount(); ++i) {
        ComPtr<IDXCoreAdapter> adapter;
        if (FAILED(list->GetAdapter(i, __uuidof(IDXCoreAdapter), adapter.putVoid()))) continue;
        LUID luid{};
        bool integrated = false;
        if (FAILED(adapter->GetProperty(DXCoreAdapterProperty::InstanceLuid, sizeof(luid), &luid))) continue;
        if (!adapter->IsPropertySupported(DXCoreAdapterProperty::IsIntegrated)) continue;
        if (FAILED(adapter->GetProperty(DXCoreAdapterProperty::IsIntegrated, sizeof(integrated), &integrated))) continue;
        out[formatLuid(static_cast<std::uint32_t>(luid.HighPart), luid.LowPart)] = integrated;
    }
    return out;
}

}  // namespace

Result<std::vector<DxgiAdapterInfo>> DxgiAdapterProvider::enumerate() {
    ComPtr<IDXGIFactory6> factory;
    HRESULT hr = CreateDXGIFactory1(__uuidof(IDXGIFactory6), factory.putVoid());
    if (FAILED(hr))
        return makeError(ErrorCode::Unavailable, Subsystem::Inventory, "DXGI is not available, so graphics adapters cannot be listed.",
                         "CreateDXGIFactory1(IDXGIFactory6) failed: HRESULT 0x" + [&] {
                             char b[16];
                             std::snprintf(b, sizeof(b), "%08lX", static_cast<unsigned long>(hr));
                             return std::string(b);
                         }());

    const auto integrated = integratedByLuid();
    std::vector<DxgiAdapterInfo> adapters;
    for (UINT i = 0;; ++i) {
        ComPtr<IDXGIAdapter1> adapter;
        hr = factory->EnumAdapterByGpuPreference(i, DXGI_GPU_PREFERENCE_UNSPECIFIED, __uuidof(IDXGIAdapter1), adapter.putVoid());
        if (hr == DXGI_ERROR_NOT_FOUND) break;
        if (FAILED(hr)) break;
        DXGI_ADAPTER_DESC1 desc{};
        if (FAILED(adapter->GetDesc1(&desc))) continue;

        DxgiAdapterInfo a;
        a.luid = formatLuid(static_cast<std::uint32_t>(desc.AdapterLuid.HighPart), desc.AdapterLuid.LowPart);
        a.name = wideToUtf8(desc.Description);
        a.vendorId = desc.VendorId;
        a.deviceId = desc.DeviceId;
        a.subsystemId = desc.SubSysId;
        a.revision = desc.Revision;
        a.softwareFlag = (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) != 0;
        a.basicRenderDriver = isBasicRenderDriver(desc.VendorId, desc.DeviceId, a.name);

        const SourceRef dxgiSrc{"dxgi.IDXGIAdapter1.GetDesc1", "", "device"};
        if (desc.DedicatedVideoMemory > 0)
            a.dedicatedVramBytes = Measured<std::int64_t>::ok(static_cast<std::int64_t>(desc.DedicatedVideoMemory), dxgiSrc);
        else
            a.dedicatedVramBytes = Measured<std::int64_t>::missing(MetricStatus::NotCollected, "DXGI reports no dedicated video memory (the adapter uses shared system memory)", dxgiSrc);

        const SourceRef umdSrc{"dxgi.IDXGIAdapter.CheckInterfaceSupport", "", "device"};
        LARGE_INTEGER umd{};
        const HRESULT umdHr = adapter->CheckInterfaceSupport(__uuidof(IDXGIDevice), &umd);
        if (SUCCEEDED(umdHr)) a.umdDriverVersion = Measured<std::string>::ok(formatUmdVersion(umd.QuadPart), umdSrc);
        else a.umdDriverVersion = Measured<std::string>::missing(MetricStatus::Unsupported, "CheckInterfaceSupport(IDXGIDevice) says the user-mode driver version is not available for this adapter", umdSrc);

        // PCI address and hardware scheduling state through the kernel-mode thunk (read-only queries).
        const SourceRef kmtSrc{"d3dkmt.QueryAdapterInfo(ADAPTERADDRESS)", "", "device"};
        KmtAdapter kmt;
        D3DKMT_OPENADAPTERFROMLUID open{};
        open.AdapterLuid = desc.AdapterLuid;
        NTSTATUS st = D3DKMTOpenAdapterFromLuid(&open);
        if (st < 0) {
            a.pciLocation = Measured<std::string>::missing(MetricStatus::Unsupported, "D3DKMTOpenAdapterFromLuid failed: " + ntstatusText(st), kmtSrc);
        } else {
            kmt.handle = open.hAdapter;
            D3DKMT_ADAPTERADDRESS address{};
            D3DKMT_QUERYADAPTERINFO q{};
            q.hAdapter = kmt.handle;
            q.Type = KMTQAITYPE_ADAPTERADDRESS;
            q.pPrivateDriverData = &address;
            q.PrivateDriverDataSize = sizeof(address);
            st = D3DKMTQueryAdapterInfo(&q);
            if (st < 0) {
                a.pciLocation = Measured<std::string>::missing(st == static_cast<NTSTATUS>(0xC00000BBL) ? MetricStatus::Unsupported : MetricStatus::Invalid,
                                                               "D3DKMTQueryAdapterInfo(ADAPTERADDRESS) failed: " + ntstatusText(st), kmtSrc);
            } else {
                // The thunk reports bus/device/function only; the PCI domain is 0 on client Windows.
                a.pci = PciAddress{0, address.BusNumber, address.DeviceNumber, address.FunctionNumber};
                a.pciLocation = Measured<std::string>::ok(pciLocationString(*a.pci), kmtSrc);
            }

            // Hardware-accelerated GPU scheduling (HAGS) is a performance confounder; ask the adapter, not the registry.
            const SourceRef hagsSrc{"d3dkmt.QueryAdapterInfo(WDDM_2_7_CAPS)", "", "device"};
            D3DKMT_WDDM_2_7_CAPS caps{};
            D3DKMT_QUERYADAPTERINFO qc{};
            qc.hAdapter = kmt.handle;
            qc.Type = KMTQAITYPE_WDDM_2_7_CAPS;
            qc.pPrivateDriverData = &caps;
            qc.PrivateDriverDataSize = sizeof(caps);
            const NTSTATUS capsStatus = D3DKMTQueryAdapterInfo(&qc);
            if (capsStatus < 0) {
                a.hags = Measured<std::string>::missing(MetricStatus::Unsupported, "D3DKMTQueryAdapterInfo(WDDM_2_7_CAPS) failed: " + ntstatusText(capsStatus), hagsSrc);
            } else if (!caps.HwSchSupported) {
                a.hags = Measured<std::string>::ok("not supported by this GPU/driver", hagsSrc);
            } else {
                a.hags = Measured<std::string>::ok(caps.HwSchEnabled ? "enabled" : "disabled", hagsSrc);
            }
        }
        const SourceRef coreSrc{"dxcore.IsIntegrated", "", "device"};
        if (const auto found = integrated.find(a.luid); found != integrated.end())
            a.integrated = Measured<bool>::ok(found->second, coreSrc);
        else
            a.integrated = Measured<bool>::missing(MetricStatus::NotCollected, "Windows does not say whether this adapter is part of the processor", coreSrc);
        adapters.push_back(std::move(a));
    }
    if (adapters.empty())
        return makeError(ErrorCode::NotFound, Subsystem::Inventory, "No graphics adapters were found.", "IDXGIFactory6 enumerated zero adapters");
    return adapters;
}

}  // namespace ludoris::inventory
