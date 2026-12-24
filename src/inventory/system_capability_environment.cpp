#include "system_capability_environment.h"

#include "file_trust.h"
#include "text_util.h"

#include <windows.h>
#include <pdh.h>
#include <pdhmsg.h>

#include <nlohmann/json.hpp>

#include <fstream>

#pragma comment(lib, "pdh.lib")

namespace ludoris::inventory {

namespace fs = std::filesystem;

std::wstring pdhWildcardPath(std::string_view object, std::string_view counter) {
    return L"\\" + utf8ToWide(object) + L"(*)\\" + utf8ToWide(counter);
}

Result<TokenFacts> SystemCapabilityEnvironment::tokenFacts() { return queryTokenFacts(); }

ProbeOutcome SystemCapabilityEnvironment::probePdhCounter(std::string_view object, std::string_view counter) {
    ProbeOutcome out;
    const std::string label = std::string(object) + " / " + std::string(counter);
    PDH_HQUERY query = nullptr;
    PDH_STATUS st = PdhOpenQueryW(nullptr, 0, &query);
    if (st != ERROR_SUCCESS) {
        out.status = MetricStatus::Invalid;
        out.reason = "PdhOpenQuery failed (0x" + std::to_string(static_cast<unsigned long>(st)) + ")";
        return out;
    }
    struct QueryCloser {
        PDH_HQUERY q;
        ~QueryCloser() { PdhCloseQuery(q); }
    } closer{query};

    PDH_HCOUNTER handle = nullptr;
    const std::wstring path = pdhWildcardPath(object, counter);
    // English counter names work in any display language; the instance part stays a wildcard, never a hand-built name.
    st = PdhAddEnglishCounterW(query, path.c_str(), 0, &handle);
    if (st == static_cast<PDH_STATUS>(PDH_CSTATUS_NO_OBJECT) || st == static_cast<PDH_STATUS>(PDH_CSTATUS_NO_COUNTER)) {
        out.status = MetricStatus::Unsupported;
        out.reason = "the Windows counter '" + label + "' does not exist on this system";
        return out;
    }
    if (st == static_cast<PDH_STATUS>(PDH_ACCESS_DENIED)) {
        out.status = MetricStatus::Denied;
        out.reason = "Windows denied this process access to the counter '" + label + "'";
        return out;
    }
    if (st != ERROR_SUCCESS) {
        out.status = MetricStatus::Invalid;
        char buf[16];
        std::snprintf(buf, sizeof(buf), "%08lX", static_cast<unsigned long>(st));
        out.reason = "PdhAddEnglishCounter failed for '" + label + "' (0x" + buf + ")";
        return out;
    }
    st = PdhCollectQueryData(query);
    if (st != ERROR_SUCCESS && st != static_cast<PDH_STATUS>(PDH_NO_DATA)) {
        out.status = st == static_cast<PDH_STATUS>(PDH_ACCESS_DENIED) ? MetricStatus::Denied : MetricStatus::Invalid;
        out.reason = "PdhCollectQueryData failed for '" + label + "'";
        return out;
    }
    DWORD bytes = 0;
    DWORD items = 0;
    st = PdhGetRawCounterArrayW(handle, &bytes, &items, nullptr);
    if (st != static_cast<PDH_STATUS>(PDH_MORE_DATA) && st != ERROR_SUCCESS) {
        out.status = st == static_cast<PDH_STATUS>(PDH_ACCESS_DENIED) ? MetricStatus::Denied : MetricStatus::Invalid;
        out.reason = "the counter '" + label + "' exists but could not be read";
        return out;
    }
    if (items == 0) {
        out.status = MetricStatus::NotCollected;
        out.reason = "the counter '" + label + "' exists but has no instances right now";
        return out;
    }
    out.status = MetricStatus::Ok;
    out.reason = "the counter '" + label + "' is readable (" + std::to_string(items) + " instances)";
    return out;
}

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

fs::path discoverLockFile(const EnvironmentConfig& cfg) {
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

}  // namespace

ProbeOutcome SystemCapabilityEnvironment::probePresentMonBinary() {
    ProbeOutcome out;
    const fs::path lockPath = discoverLockFile(config_);
    if (lockPath.empty() || !fileExists(lockPath)) {
        out.status = MetricStatus::Unsupported;
        out.reason = "presentmon.lock.json was not found, so the PresentMon binary cannot be verified";
        return out;
    }
    std::string expectedHash;
    std::string asset;
    try {
        std::ifstream in(lockPath, std::ios::binary);
        const nlohmann::json lock = nlohmann::json::parse(in);
        expectedHash = lock.at("sha256").get<std::string>();
        asset = lock.at("asset").get<std::string>();
    } catch (const std::exception& e) {
        out.status = MetricStatus::Invalid;
        out.reason = std::string("presentmon.lock.json could not be read: ") + e.what();
        return out;
    }
    const fs::path binary = !config_.presentMonPath.empty() ? config_.presentMonPath : lockPath.parent_path() / asset;
    if (!fileExists(binary)) {
        out.status = MetricStatus::Unsupported;
        out.reason = "the PresentMon binary '" + wideToUtf8(binary.filename().wstring()) + "' was not found at the expected location";
        return out;
    }
    auto hash = sha256FileHex(binary.wstring());
    if (!hash) {
        out.status = MetricStatus::Invalid;
        out.reason = "the PresentMon binary could not be hashed: " + hash.error().userMessage;
        return out;
    }
    if (hash.value() != expectedHash) {
        out.status = MetricStatus::Invalid;
        out.reason = "the PresentMon binary's SHA-256 does not match the pinned value in presentmon.lock.json; it will not be used";
        return out;
    }
    auto sig = verifyEmbeddedSignature(binary.wstring());
    if (!sig || !sig.value().trusted || !signerMatches(sig.value().signer, "Intel")) {
        out.status = MetricStatus::Invalid;
        out.reason = "the PresentMon binary matches the pinned hash but its Authenticode signature is not a valid Intel signature (" +
                     (sig ? sig.value().detail : sig.error().userMessage) + ")";
        return out;
    }
    out.status = MetricStatus::Ok;
    out.reason = "PresentMon binary present, SHA-256 matches presentmon.lock.json, signed by '" + sig.value().signer + "' (not executed)";
    return out;
}

ProbeOutcome SystemCapabilityEnvironment::probeGhidra() {
    ProbeOutcome out;
    fs::path root = config_.ghidraPath;
    std::string origin = "the configured path";
    if (root.empty()) {
        wchar_t buf[MAX_PATH * 2];
        const DWORD n = GetEnvironmentVariableW(L"GHIDRA_INSTALL_DIR", buf, static_cast<DWORD>(std::size(buf)));
        if (n > 0 && n < std::size(buf)) {
            root = fs::path(std::wstring(buf, n));
            origin = "GHIDRA_INSTALL_DIR";
        }
    }
    if (root.empty()) {
        // The copy that comes with Ludoris; in a source checkout, external\ghidra above the program.
        fs::path dir = executableDirectory();
        if (!dir.empty() && fileExists(dir / "collectors" / "Ghidra" / "ghidra.lock.json")) root = dir / "collectors" / "Ghidra";
        for (int i = 0; root.empty() && i < 8 && !dir.empty(); ++i) {
            if (fileExists(dir / "external" / "ghidra" / "ghidra.lock.json")) root = dir / "external" / "ghidra";
            const fs::path parent = dir.parent_path();
            if (parent == dir) break;
            dir = parent;
        }
        if (!root.empty()) origin = "the copy that comes with Ludoris";
    }
    if (root.empty()) {
        out.status = MetricStatus::Unsupported;
        out.reason = "no Ghidra was found (none came with this copy, GHIDRA_INSTALL_DIR is not set and no path was chosen)";
        return out;
    }
    const fs::path launcher = root / "support" / "analyzeHeadless.bat";
    if (!fileExists(launcher)) {
        out.status = MetricStatus::Unsupported;
        out.reason = "support\\analyzeHeadless.bat was not found under " + origin;
        return out;
    }
    out.status = MetricStatus::Ok;
    out.reason = "Ghidra headless launcher found under " + origin + "; Ghidra and Java versions are verified only when a deep inspection runs (nothing was executed)";
    return out;
}

}  // namespace ludoris::inventory
