#include "nvidia_profile.h"

#include "../../platform/text.h"

#include <windows.h>

// NVAPI SDK headers (MIT), fetched by tools\bootstrap.ps1; see third_party\nvapi\nvapi.lock.json.
#include <nvapi.h>
#include <nvapi_interface.h>
#include <NvApiDriverSettings.h>

#include <cstdio>
#include <cstring>

namespace ludoris::inspection::settings {

static_assert(kDrsMaxFrameRate == FRL_FPS_ID);
static_assert(kDrsIdleMaxFrameRate == APPIDLE_DYNAMIC_FRL_FPS_ID);
static_assert(kDrsVerticalSync == VSYNCMODE_ID);
static_assert(kDrsPreRenderLimit == PRERENDERLIMIT_ID);
static_assert(kDrsGsyncGlobal == VRR_MODE_ID);
static_assert(kDrsGsyncApplication == VRR_APP_OVERRIDE_ID);
static_assert(kDrsPowerMode == PREFERRED_PSTATE_ID);

namespace {

using QueryFn = void*(__cdecl*)(unsigned int);

struct Library {
    HMODULE module = nullptr;
    ~Library() {
        if (module) FreeLibrary(module);
    }
};

template <class F>
F resolve(QueryFn query, const char* name) {
    for (const auto& entry : nvapi_interface_table) {
        if (std::strcmp(entry.func, name) == 0) return reinterpret_cast<F>(query(entry.id));
    }
    return nullptr;
}

Error failed(const char* what, NvAPI_Status status) {
    const ErrorCode code = status == NVAPI_INVALID_USER_PRIVILEGE ? ErrorCode::Denied : ErrorCode::ProviderFailure;
    return makeError(code, Subsystem::Inspection, what, "NVAPI status " + std::to_string(status));
}

class SystemNvidiaDrs final : public NvidiaDrs {
public:
    Result<DrsRead> read(const std::filesystem::path& executable, std::span<const std::uint32_t> ids) override {
        const auto unsupported = [](const char* why) {
            return makeError(ErrorCode::Unsupported, Subsystem::Inspection, why);
        };
        Library library{LoadLibraryExW(L"nvapi64.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32)};
        if (!library.module) return unsupported("No NVIDIA driver is installed.");
        const auto query = reinterpret_cast<QueryFn>(GetProcAddress(library.module, "nvapi_QueryInterface"));
        if (!query) return unsupported("This NVIDIA driver does not offer the settings interface.");

        const auto initialize = resolve<decltype(&NvAPI_Initialize)>(query, "NvAPI_Initialize");
        const auto unload = resolve<decltype(&NvAPI_Unload)>(query, "NvAPI_Unload");
        const auto createSession = resolve<decltype(&NvAPI_DRS_CreateSession)>(query, "NvAPI_DRS_CreateSession");
        const auto destroySession = resolve<decltype(&NvAPI_DRS_DestroySession)>(query, "NvAPI_DRS_DestroySession");
        const auto loadSettings = resolve<decltype(&NvAPI_DRS_LoadSettings)>(query, "NvAPI_DRS_LoadSettings");
        const auto findApplication =
            resolve<decltype(&NvAPI_DRS_FindApplicationByName)>(query, "NvAPI_DRS_FindApplicationByName");
        const auto globalProfile =
            resolve<decltype(&NvAPI_DRS_GetCurrentGlobalProfile)>(query, "NvAPI_DRS_GetCurrentGlobalProfile");
        const auto getSetting = resolve<decltype(&NvAPI_DRS_GetSetting)>(query, "NvAPI_DRS_GetSetting");
        if (!initialize || !unload || !createSession || !destroySession || !loadSettings || !findApplication ||
            !globalProfile || !getSetting)
            return unsupported("This NVIDIA driver does not offer the settings interface.");

        if (initialize() != NVAPI_OK) return unsupported("The NVIDIA driver interface did not start.");
        struct Initialized {
            decltype(&NvAPI_Unload) unload;
            ~Initialized() { unload(); }
        } initialized{unload};

        NvDRSSessionHandle session = nullptr;
        if (const auto s = createSession(&session); s != NVAPI_OK) return failed("The driver settings could not be opened.", s);
        struct Session {
            decltype(&NvAPI_DRS_DestroySession) destroy;
            NvDRSSessionHandle handle;
            ~Session() { destroy(handle); }
        } guard{destroySession, session};
        if (const auto s = loadSettings(session); s != NVAPI_OK) return failed("The driver settings could not be read.", s);

        DrsRead out;
        const std::wstring path = executable.wstring();
        NvAPI_UnicodeString name{};
        if (path.size() >= NVAPI_UNICODE_STRING_MAX) return unsupported("The program path is too long for the driver.");
        std::memcpy(name, path.data(), path.size() * sizeof(wchar_t));

        NvDRSProfileHandle application = nullptr;
        auto found = std::make_unique<NVDRS_APPLICATION>();
        found->version = NVDRS_APPLICATION_VER;
        const auto status = findApplication(session, name, &application, found.get());
        if (status == NVAPI_OK) out.applicationProfile = true;
        else if (status != NVAPI_EXECUTABLE_NOT_FOUND) return failed("The program's driver profile could not be looked up.", status);

        NvDRSProfileHandle global = nullptr;
        if (globalProfile(session, &global) != NVAPI_OK) global = nullptr;

        auto setting = std::make_unique<NVDRS_SETTING>();
        const auto readFrom = [&](NvDRSProfileHandle profile, std::uint32_t id) {
            *setting = NVDRS_SETTING{};
            setting->version = NVDRS_SETTING_VER;
            return getSetting(session, profile, id, setting.get()) == NVAPI_OK && setting->settingType == NVDRS_DWORD_TYPE;
        };
        for (const std::uint32_t id : ids) {
            if (out.applicationProfile && readFrom(application, id)) {
                out.values.push_back({id, setting->u32CurrentValue,
                                      setting->settingLocation == NVDRS_CURRENT_PROFILE_LOCATION});
            } else if (global && readFrom(global, id)) {
                out.values.push_back({id, setting->u32CurrentValue, false});
            }
        }
        return out;
    }
};

std::string hex(std::uint32_t v) {
    char text[16]{};
    sprintf_s(text, "0x%08x", v);
    return text;
}

std::string frameRateText(std::uint32_t raw) {
    if (raw == 0) return "off";
    if (raw <= 1023) return std::to_string(raw) + " fps";
    return hex(raw);
}

std::string settingName(std::uint32_t id) {
    switch (id) {
        case kDrsMaxFrameRate: return "max_frame_rate";
        case kDrsIdleMaxFrameRate: return "idle_max_frame_rate";
        case kDrsVerticalSync: return "vertical_sync";
        case kDrsPreRenderLimit: return "max_pre_rendered_frames";
        case kDrsGsyncGlobal: return "gsync_global_mode";
        case kDrsGsyncApplication: return "gsync_application";
        case kDrsPowerMode: return "power_management_mode";
        default: return hex(id);
    }
}

std::string settingText(std::uint32_t id, std::uint32_t raw) {
    switch (id) {
        case kDrsMaxFrameRate:
        case kDrsIdleMaxFrameRate: return frameRateText(raw);
        case kDrsVerticalSync:
            if (raw == VSYNCMODE_FORCEOFF) return "off";
            if (raw == VSYNCMODE_FORCEON) return "on";
            if (raw == VSYNCMODE_PASSIVE) return "application controlled";
            if (raw == VSYNCMODE_FLIPINTERVAL2) return "on, half rate";
            if (raw == VSYNCMODE_FLIPINTERVAL3) return "on, third rate";
            if (raw == VSYNCMODE_FLIPINTERVAL4) return "on, quarter rate";
            if (raw == VSYNCMODE_VIRTUAL) return "fast";
            return hex(raw);
        case kDrsPreRenderLimit: return raw == 0 ? "application controlled" : std::to_string(raw);
        case kDrsGsyncGlobal:
            if (raw == VRR_MODE_DISABLED) return "off";
            if (raw == VRR_MODE_FULLSCREEN_ONLY) return "full screen";
            if (raw == VRR_MODE_FULLSCREEN_AND_WINDOWED) return "full screen and windowed";
            return hex(raw);
        case kDrsGsyncApplication:
            if (raw == VRR_APP_OVERRIDE_ALLOW) return "allow";
            if (raw == VRR_APP_OVERRIDE_FORCE_OFF) return "force off";
            if (raw == VRR_APP_OVERRIDE_DISALLOW) return "disallow";
            if (raw == VRR_APP_OVERRIDE_ULMB) return "ULMB";
            if (raw == VRR_APP_OVERRIDE_FIXED_REFRESH) return "fixed refresh";
            return hex(raw);
        case kDrsPowerMode:
            if (raw == PREFERRED_PSTATE_ADAPTIVE) return "adaptive";
            if (raw == PREFERRED_PSTATE_PREFER_MAX) return "prefer maximum performance";
            if (raw == PREFERRED_PSTATE_DRIVER_CONTROLLED) return "driver controlled";
            if (raw == PREFERRED_PSTATE_PREFER_CONSISTENT_PERFORMANCE) return "prefer consistent performance";
            if (raw == PREFERRED_PSTATE_PREFER_MIN) return "prefer minimum power";
            if (raw == PREFERRED_PSTATE_OPTIMAL_POWER) return "optimal power";
            return hex(raw);
        default: return hex(raw);
    }
}

}  // namespace

std::unique_ptr<NvidiaDrs> makeSystemNvidiaDrs() { return std::make_unique<SystemNvidiaDrs>(); }

NvidiaProfile readNvidiaProfile(NvidiaDrs& drs, const std::filesystem::path& executable) {
    static constexpr std::uint32_t kIds[] = {kDrsMaxFrameRate, kDrsIdleMaxFrameRate, kDrsVerticalSync, kDrsPreRenderLimit,
                                             kDrsGsyncGlobal,  kDrsGsyncApplication, kDrsPowerMode};
    NvidiaProfile out;
    auto read = drs.read(executable, kIds);
    if (!read) {
        const ErrorCode code = read.error().code;
        out.status = code == ErrorCode::Denied ? MetricStatus::Denied
                     : code == ErrorCode::Unsupported ? MetricStatus::Unsupported
                                                      : MetricStatus::Invalid;
        out.reason = read.error().userMessage;
        return out;
    }
    out.status = MetricStatus::Ok;
    out.applicationProfile = read.value().applicationProfile;
    for (const auto& v : read.value().values)
        out.settings.push_back({settingName(v.id), v.value, settingText(v.id, v.value), v.fromApplication});
    return out;
}

}  // namespace ludoris::inspection::settings
