#include "presentmon_probe.h"

#include "../../platform/text.h"
#include "etw_control.h"

#include <windows.h>

#include <algorithm>
#include <cwctype>
#include <fstream>

namespace ludoris::capture::presentmon {

namespace fs = std::filesystem;

namespace {

fs::path executableDirectory() {
    std::wstring buf(1024, L'\0');
    for (;;) {
        const DWORD n = GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
        if (n == 0) return {};
        if (n < buf.size()) {
            buf.resize(n);
            return fs::path(buf).parent_path();
        }
        buf.resize(buf.size() * 2);
    }
}

bool fileExists(const fs::path& p) {
    std::error_code ec;
    return fs::is_regular_file(p, ec);
}

fs::path discoverLockFile(const inventory::EnvironmentConfig& cfg) {
    if (!cfg.presentMonLockPath.empty()) return cfg.presentMonLockPath;
    if (!cfg.presentMonPath.empty()) {
        const fs::path beside = cfg.presentMonPath.parent_path() / "presentmon.lock.json";
        if (fileExists(beside)) return beside;
    }
    const fs::path exeDir = executableDirectory();
    if (exeDir.empty()) return {};
    const fs::path shipped = exeDir / "collectors" / "PresentMon" / "presentmon.lock.json";
    if (fileExists(shipped)) return shipped;
    fs::path dir = exeDir;
    for (int i = 0; i < 8 && !dir.empty(); ++i) {
        const fs::path candidate = dir / "third_party" / "presentmon" / "presentmon.lock.json";
        if (fileExists(candidate)) return candidate;
        const fs::path parent = dir.parent_path();
        if (parent == dir) break;
        dir = parent;
    }
    return {};
}

bool startsWithNoCase(const std::string& text, const std::string& prefix) {
    if (text.size() < prefix.size()) return false;
    for (std::size_t i = 0; i < prefix.size(); ++i)
        if (std::towlower(static_cast<unsigned char>(text[i])) != std::towlower(static_cast<unsigned char>(prefix[i]))) return false;
    return true;
}

}  // namespace

void to_json(nlohmann::json& j, const PresentMonProbe& p) {
    j = nlohmann::json{{"binary_status", p.binary.status},
                       {"binary_reason", p.binary.reason},
                       {"binary_path", pathToUtf8(p.binaryPath)},
                       {"rights_status", p.rightsStatus},
                       {"rights_reason", p.rightsReason},
                       {"status", p.status},
                       {"reason", p.reason},
                       {"can_start_session", p.canStartSession},
                       {"can_start_reason", p.canStartReason},
                       {"leftover_sessions", p.leftoverSessions}};
    j["active_session_count"] = p.activeSessionCount ? nlohmann::json(*p.activeSessionCount) : nlohmann::json(nullptr);
}

Result<fs::path> resolvePresentMonBinary(const inventory::EnvironmentConfig& config) {
    const fs::path lock = discoverLockFile(config);
    if (lock.empty() || !fileExists(lock))
        return makeError(ErrorCode::NotFound, Subsystem::Capture, "presentmon.lock.json was not found, so PresentMon cannot be located.");
    if (!config.presentMonPath.empty()) return config.presentMonPath;
    try {
        std::ifstream in(lock, std::ios::binary);
        const nlohmann::json j = nlohmann::json::parse(in);
        return lock.parent_path() / pathFromUtf8(j.at("asset").get<std::string>());
    } catch (const std::exception& e) {
        return makeError(ErrorCode::ParseError, Subsystem::Capture, "presentmon.lock.json could not be read.", e.what());
    }
}

Status verifyPresentMonBinary(const inventory::EnvironmentConfig& config) {
    inventory::SystemCapabilityEnvironment env(config);
    const inventory::ProbeOutcome o = env.probePresentMonBinary();
    if (o.status == MetricStatus::Ok) return Ok();
    return makeError(o.status == MetricStatus::Unsupported ? ErrorCode::Unsupported : ErrorCode::IntegrityError, Subsystem::Capture,
                     "The PresentMon binary is not verified and will not be started.", o.reason);
}

PresentMonProbe probePresentMon(inventory::ICapabilityEnvironment& environment, const inventory::EnvironmentConfig& config) {
    PresentMonProbe out;
    out.binary = environment.probePresentMonBinary();
    if (auto path = resolvePresentMonBinary(config)) out.binaryPath = path.value();

    auto token = environment.tokenFacts();
    if (!token) {
        out.rightsStatus = MetricStatus::Invalid;
        out.rightsReason = "the process token could not be read: " + token.error().userMessage;
    } else {
        out.token = token.value();
        if (token.value().elevated) {
            out.rightsStatus = MetricStatus::Ok;
            out.rightsReason = "the process is elevated, which allows real-time event traces";
        } else if (token.value().performanceLogUsersMember) {
            out.rightsStatus = MetricStatus::Ok;
            out.rightsReason = "the token includes the Performance Log Users group, which allows real-time event traces";
        } else {
            out.rightsStatus = MetricStatus::Denied;
            out.rightsReason = "the process is not elevated and its token does not include the Performance Log Users group";
        }
    }

    out.status = out.binary.status;
    out.reason = out.binary.reason;
    if (out.binary.status == MetricStatus::Ok) {
        if (out.rightsStatus == MetricStatus::Ok) {
            out.reason += "; tracing rights: " + out.rightsReason;
        } else {
            out.status = out.rightsStatus == MetricStatus::Denied ? MetricStatus::Denied : MetricStatus::Invalid;
            out.reason += "; capture is not possible from this process: " + out.rightsReason;
        }
    } else {
        out.reason += "; tracing rights: " + out.rightsReason;
    }

    // Session slots and leftovers: read-only queries.
    auto all = listEtwSessions();
    if (all) {
        out.activeSessionCount = all.value().size();
        for (const auto& n : all.value())
            if (startsWithNoCase(n, "Ludoris-PM-")) out.leftoverSessions.push_back(n);
    }

    if (out.status != MetricStatus::Ok) {
        out.canStartSession = false;
        out.canStartReason = out.reason;
    } else if (out.activeSessionCount && *out.activeSessionCount >= kEtwSessionLimit) {
        out.canStartSession = false;
        out.canStartReason = "all " + std::to_string(kEtwSessionLimit) + " Windows trace-session slots are in use";
    } else {
        out.canStartSession = true;
        out.canStartReason = out.leftoverSessions.empty() ? "PresentMon is verified and tracing rights exist"
                                                          : "PresentMon is verified and tracing rights exist; leftover Ludoris sessions should be recovered first";
    }
    return out;
}

PresentMonProbe probePresentMon(const inventory::EnvironmentConfig& config) {
    inventory::SystemCapabilityEnvironment env(config);
    return probePresentMon(env, config);
}

}  // namespace ludoris::capture::presentmon
