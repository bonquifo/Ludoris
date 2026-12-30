#include "display_probe.h"

#include "../platform/com_ptr.h"
#include "../platform/text.h"
#include "text_util.h"

#include <windows.h>
#include <dxgi1_6.h>

#include <map>

#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "user32.lib")

namespace ludoris::inventory {

Measured<double> refreshFromRational(unsigned numerator, unsigned denominator) {
    const SourceRef src{"win32.QueryDisplayConfig", "", "device"};
    if (numerator == 0 || denominator == 0)
        return Measured<double>::missing(MetricStatus::NotCollected, "the display mode reports no refresh rate (" + std::to_string(numerator) + "/" + std::to_string(denominator) + ")", src);
    auto m = Measured<double>::ok(static_cast<double>(numerator) / static_cast<double>(denominator), src);
    m.reason = "exact rational " + std::to_string(numerator) + "/" + std::to_string(denominator) + " Hz";
    return m;
}

namespace {

struct DxgiOutputFacts {
    bool hdrActive = false;
    std::string adapterLuid;
};

// Key: GDI device name of the output, e.g. "\\.\DISPLAY1".
std::map<std::wstring, DxgiOutputFacts> collectDxgiOutputs() {
    std::map<std::wstring, DxgiOutputFacts> out;
    ComPtr<IDXGIFactory1> factory;
    if (FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), factory.putVoid()))) return out;
    for (UINT a = 0;; ++a) {
        ComPtr<IDXGIAdapter1> adapter;
        if (factory->EnumAdapters1(a, adapter.put()) == DXGI_ERROR_NOT_FOUND) break;
        DXGI_ADAPTER_DESC1 desc{};
        if (FAILED(adapter->GetDesc1(&desc))) continue;
        for (UINT o = 0;; ++o) {
            ComPtr<IDXGIOutput> output;
            if (adapter->EnumOutputs(o, output.put()) == DXGI_ERROR_NOT_FOUND) break;
            ComPtr<IDXGIOutput6> output6;
            if (FAILED(output.as(output6))) continue;
            DXGI_OUTPUT_DESC1 d1{};
            if (FAILED(output6->GetDesc1(&d1))) continue;
            DxgiOutputFacts f;
            f.hdrActive = d1.ColorSpace == DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020;
            f.adapterLuid = formatLuid(static_cast<std::uint32_t>(desc.AdapterLuid.HighPart), desc.AdapterLuid.LowPart);
            out[d1.DeviceName] = f;
        }
    }
    return out;
}

const char* connectionName(DISPLAYCONFIG_VIDEO_OUTPUT_TECHNOLOGY technology) {
    switch (technology) {
        case DISPLAYCONFIG_OUTPUT_TECHNOLOGY_HD15: return "VGA";
        case DISPLAYCONFIG_OUTPUT_TECHNOLOGY_DVI: return "DVI";
        case DISPLAYCONFIG_OUTPUT_TECHNOLOGY_HDMI: return "HDMI";
        case DISPLAYCONFIG_OUTPUT_TECHNOLOGY_LVDS:
        case DISPLAYCONFIG_OUTPUT_TECHNOLOGY_DISPLAYPORT_EMBEDDED:
        case DISPLAYCONFIG_OUTPUT_TECHNOLOGY_UDI_EMBEDDED:
        case DISPLAYCONFIG_OUTPUT_TECHNOLOGY_INTERNAL: return "internal";
        case DISPLAYCONFIG_OUTPUT_TECHNOLOGY_DISPLAYPORT_EXTERNAL: return "DisplayPort";
        case DISPLAYCONFIG_OUTPUT_TECHNOLOGY_MIRACAST: return "wireless";
        case DISPLAYCONFIG_OUTPUT_TECHNOLOGY_INDIRECT_WIRED:
        case DISPLAYCONFIG_OUTPUT_TECHNOLOGY_INDIRECT_VIRTUAL: return "virtual";
        default: return nullptr;
    }
}

}  // namespace

Result<std::vector<DisplayInfo>> DisplayProbe::query() {
    UINT32 pathCount = 0;
    UINT32 modeCount = 0;
    LONG rc = GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &pathCount, &modeCount);
    if (rc != ERROR_SUCCESS)
        return makeError(ErrorCode::Unavailable, Subsystem::Inventory, "Display configuration is unavailable.", "GetDisplayConfigBufferSizes failed: " + std::to_string(rc));
    std::vector<DISPLAYCONFIG_PATH_INFO> paths(pathCount);
    std::vector<DISPLAYCONFIG_MODE_INFO> modes(modeCount);
    rc = QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &pathCount, paths.data(), &modeCount, modes.data(), nullptr);
    if (rc != ERROR_SUCCESS)
        return makeError(ErrorCode::Unavailable, Subsystem::Inventory, "Display configuration is unavailable.", "QueryDisplayConfig failed: " + std::to_string(rc));
    paths.resize(pathCount);
    modes.resize(modeCount);

    const auto outputs = collectDxgiOutputs();
    std::vector<DisplayInfo> result;
    for (const auto& path : paths) {
        DisplayInfo d;
        const UINT32 srcIdx = path.sourceInfo.modeInfoIdx;
        if (srcIdx == DISPLAYCONFIG_PATH_MODE_IDX_INVALID || srcIdx >= modes.size() || modes[srcIdx].infoType != DISPLAYCONFIG_MODE_INFO_TYPE_SOURCE)
            continue;  // no active source mode: nothing honest to report for this path
        const auto& sm = modes[srcIdx].sourceMode;
        d.width = static_cast<int>(sm.width);
        d.height = static_cast<int>(sm.height);
        d.refreshHz = refreshFromRational(path.targetInfo.refreshRate.Numerator, path.targetInfo.refreshRate.Denominator);
        d.adapterLuid = formatLuid(static_cast<std::uint32_t>(path.sourceInfo.adapterId.HighPart), path.sourceInfo.adapterId.LowPart);

        DISPLAYCONFIG_SOURCE_DEVICE_NAME name{};
        name.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME;
        name.header.size = sizeof(name);
        name.header.adapterId = path.sourceInfo.adapterId;
        name.header.id = path.sourceInfo.id;
        std::wstring gdiName;
        if (DisplayConfigGetDeviceInfo(&name.header) == ERROR_SUCCESS) gdiName = name.viewGdiDeviceName;
        d.deviceName = wideToUtf8(gdiName);

        const SourceRef pathSource{"win32.QueryDisplayConfig", "", "device"};
        if (const char* connection = connectionName(path.targetInfo.outputTechnology))
            d.connection = Measured<std::string>::ok(connection, pathSource);
        else
            d.connection = Measured<std::string>::missing(MetricStatus::NotCollected, "Windows does not name this kind of connection", pathSource);
        DISPLAYCONFIG_TARGET_DEVICE_NAME target{};
        target.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_TARGET_NAME;
        target.header.size = sizeof(target);
        target.header.adapterId = path.targetInfo.adapterId;
        target.header.id = path.targetInfo.id;
        const SourceRef targetSource{"win32.DisplayConfigGetDeviceInfo", "", "device"};
        std::string monitor;
        if (DisplayConfigGetDeviceInfo(&target.header) == ERROR_SUCCESS) monitor = sanitizeName(target.monitorFriendlyDeviceName, 64);
        d.monitorName = monitor.empty() ? Measured<std::string>::missing(MetricStatus::NotCollected, "the monitor reports no name", targetSource)
                                        : Measured<std::string>::ok(monitor, targetSource);

        const SourceRef hdrSource{"dxgi.IDXGIOutput6.GetDesc1", "", "device"};
        const auto it = gdiName.empty() ? outputs.end() : outputs.find(gdiName);
        if (it != outputs.end()) {
            d.hdrEnabled = Measured<bool>::ok(it->second.hdrActive, hdrSource);
            if (!it->second.adapterLuid.empty()) d.adapterLuid = it->second.adapterLuid;
        } else {
            d.hdrEnabled = Measured<bool>::missing(MetricStatus::NotCollected, "no DXGI output matched this display, so its color space is unknown", hdrSource);
        }
        result.push_back(std::move(d));
    }
    return result;
}

}  // namespace ludoris::inventory
