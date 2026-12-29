#pragma once
// The NVIDIA driver's settings for one program, read through NVAPI's profile (DRS) interface. Read-only: a session is
// created, loaded, read and destroyed; nothing is ever created, changed or saved.
#include "settings_snapshot.h"
#include "../../domain/result.h"

#include <cstdint>
#include <filesystem>
#include <memory>
#include <span>
#include <vector>

namespace ludoris::inspection::settings {

// Public NVAPI setting identifiers (NvApiDriverSettings.h).
inline constexpr std::uint32_t kDrsMaxFrameRate = 0x10835002;          // FRL_FPS_ID, "Max Frame Rate"
inline constexpr std::uint32_t kDrsIdleMaxFrameRate = 0x10835016;      // APPIDLE_DYNAMIC_FRL_FPS_ID
inline constexpr std::uint32_t kDrsVerticalSync = 0x00A879CF;          // VSYNCMODE_ID
inline constexpr std::uint32_t kDrsPreRenderLimit = 0x007BA09E;        // PRERENDERLIMIT_ID, "Low Latency Mode: On" is 1
inline constexpr std::uint32_t kDrsGsyncGlobal = 0x1194F158;           // VRR_MODE_ID
inline constexpr std::uint32_t kDrsGsyncApplication = 0x10A879CF;      // VRR_APP_OVERRIDE_ID
inline constexpr std::uint32_t kDrsPowerMode = 0x1057EB71;             // PREFERRED_PSTATE_ID

struct DrsValue {
    std::uint32_t id = 0;
    std::uint32_t value = 0;
    bool fromApplication = false;   // the program's own profile sets it (otherwise the global profile)
};
struct DrsRead {
    bool applicationProfile = false;
    std::vector<DrsValue> values;   // only settings a profile sets; the driver default is not listed
};

class NvidiaDrs {
public:
    virtual ~NvidiaDrs() = default;
    virtual Result<DrsRead> read(const std::filesystem::path& executable, std::span<const std::uint32_t> ids) = 0;
};
// nvapi64.dll from System32. Reading fails with Unsupported when there is no NVIDIA driver.
std::unique_ptr<NvidiaDrs> makeSystemNvidiaDrs();

NvidiaProfile readNvidiaProfile(NvidiaDrs& drs, const std::filesystem::path& executable);

}  // namespace ludoris::inspection::settings
