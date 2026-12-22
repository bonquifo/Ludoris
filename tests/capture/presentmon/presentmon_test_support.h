#pragma once
// Test-only helpers for the PresentMon adapter tests: a recording sink, builders for SYNTHETIC CSV fixtures that follow the
// documented PresentMon 2.6.1 header (nothing here is a measurement), helper-process lookup and the pinned PresentMon path.
#include "../../../src/capture/capture_events.h"
#include "../../../src/capture/presentmon/field_map.h"
#include "../../../src/capture/session_clock.h"
#include "../../../src/inventory/system_capability_environment.h"
#include "../../../src/platform/text.h"

#include <windows.h>

#include <filesystem>
#include <map>
#include <mutex>
#include <string>
#include <vector>

namespace ludoris::capture::testing {

class RecordingSink final : public ICaptureSink {
public:
    void onFrame(FrameSample&& f) override {
        std::lock_guard<std::mutex> lock(mutex_);
        frames_.push_back(std::move(f));
    }
    void onSensor(SensorSample&&) override {}
    void onEvent(CaptureEvent&& e) override {
        std::lock_guard<std::mutex> lock(mutex_);
        events_.push_back(std::move(e));
    }
    std::vector<FrameSample> frames() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return frames_;
    }
    std::vector<FrameSample> frames(FrameDomain d) const {
        std::vector<FrameSample> out;
        for (auto& f : frames())
            if (f.domain == d) out.push_back(f);
        return out;
    }
    std::vector<CaptureEvent> events() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return events_;
    }
    std::size_t eventCount(const std::string& kind) const {
        std::size_t n = 0;
        for (auto& e : events())
            if (e.kind == kind) ++n;
        return n;
    }

private:
    mutable std::mutex mutex_;
    std::vector<FrameSample> frames_;
    std::vector<CaptureEvent> events_;
};

// 10 MHz QPC (1 tick = 100 ns), origin 0: elapsed ns = ticks * 100.
inline SessionClock testClock() {
    ClockMetadata m;
    m.qpcFrequency = 10'000'000;
    m.originQpcTicks = 0;
    return SessionClock::fromMetadata(m);
}

inline std::string joinCsv(const std::vector<std::string>& cells) {
    std::string out;
    for (std::size_t i = 0; i < cells.size(); ++i) {
        if (i) out += ",";
        out += cells[i];
    }
    return out;
}

inline std::string defaultHeaderLine() { return joinCsv(presentmon::defaultHeaderColumns()) + "\r\n"; }

// One row of the default 2.6.1 layout. Every column has a plausible synthetic default; `overrides` replaces by column name.
inline std::string defaultRow(const std::map<std::string, std::string>& overrides) {
    static const std::map<std::string, std::string> defaults = {
        {"Application", "synthetic.exe"}, {"ProcessID", "4242"}, {"SwapChainAddress", "0x000001F2A3B4C5D0"},
        {"PresentRuntime", "DXGI"}, {"SyncInterval", "0"}, {"PresentFlags", "0"}, {"VidPnSourceId", "0"}, {"LayerIndex", "0"},
        {"AllowsTearing", "1"}, {"PresentMode", "Hardware: Independent Flip"}, {"TimeInQPC", "1000000"},
        {"MsBetweenSimulationStart", "NA"}, {"MsBetweenPresents", "8.3333"}, {"MsBetweenDisplayChange", "8.3333"},
        {"MsInPresentAPI", "0.2000"}, {"MsRenderPresentLatency", "1.5000"}, {"MsUntilDisplayed", "3.2000"},
        {"CPUStartQPC", "999000"}, {"MsBetweenAppStart", "8.3333"}, {"MsCPUBusy", "3.1000"}, {"MsCPUWait", "0.5000"},
        {"MsGPULatency", "1.0000"}, {"MsGPUTime", "5.5000"}, {"MsGPUBusy", "5.0000"}, {"MsGPUWait", "0.2000"},
        {"MsAnimationError", "NA"}, {"AnimationTime", "NA"}, {"MsFlipDelay", "NA"}, {"PresentId", "1"}};
    std::vector<std::string> cells;
    for (const auto& name : presentmon::defaultHeaderColumns()) {
        const auto o = overrides.find(name);
        cells.push_back(o != overrides.end() ? o->second : defaults.at(name));
    }
    return joinCsv(cells) + "\r\n";
}

inline std::filesystem::path systemCmdExe() {
    wchar_t dir[MAX_PATH];
    const UINT n = GetSystemDirectoryW(dir, MAX_PATH);
    return std::filesystem::path(std::wstring(dir, n)) / L"cmd.exe";
}

// The pinned PresentMon binary from the repository checkout (found by walking up from the test executable).
inline std::filesystem::path pinnedPresentMonBinary() {
    wchar_t buf[MAX_PATH * 2];
    const DWORD n = GetModuleFileNameW(nullptr, buf, static_cast<DWORD>(std::size(buf)));
    std::filesystem::path dir = std::filesystem::path(std::wstring(buf, n)).parent_path();
    for (int i = 0; i < 10 && !dir.empty(); ++i) {
        const auto lock = dir / "third_party" / "presentmon" / "presentmon.lock.json";
        std::error_code ec;
        if (std::filesystem::is_regular_file(lock, ec)) return dir / "third_party" / "presentmon" / "PresentMon-2.6.1-x64.exe";
        if (dir.parent_path() == dir) break;
        dir = dir.parent_path();
    }
    return {};
}

inline inventory::EnvironmentConfig pinnedPresentMonConfig() {
    inventory::EnvironmentConfig c;
    c.presentMonPath = pinnedPresentMonBinary();
    if (!c.presentMonPath.empty()) c.presentMonLockPath = c.presentMonPath.parent_path() / "presentmon.lock.json";
    return c;
}

}  // namespace ludoris::capture::testing
