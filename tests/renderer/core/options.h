#pragma once
// Command line and scenario model of ludoris-test-renderer. Pure logic: no Win32, no D3D.
#include "domain/result.h"
#include "renderer_limits.h"
#include "spec_parse.h"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace ludoris::renderer {

inline constexpr const char* kScenarioSchema = "ludoris.renderer_scenario/1.0";

enum class VendorFilter { Any, Nvidia, Amd };

struct AdapterSelector {
    std::optional<std::uint64_t> luid;
    std::optional<int> index;
    VendorFilter vendor = VendorFilter::Any;
};

// Everything that can change from one scenario phase to the next.
struct WorkloadParams {
    std::int64_t gpuLoad = 0;     // ALU loop iterations per pixel in the load pass (0 = no load pass)
    double cpuWorkMs = 0;         // busy work on the main thread per frame
    int workerThreads = 0;
    double workerLoadMs = 0;      // per worker, out of every limits::kWorkerTickMs
    double capFps = 0;            // 0 = uncapped
    int presentInterval = 0;      // 0 or 1
    double renderScale = 1.0;
    AllocSpec alloc;
    bool operator==(const WorkloadParams&) const = default;
};

struct Phase {
    std::string name;
    double startS = 0;
    double endS = 0;
    WorkloadParams params;
};

struct RunPlan {
    double durationS = limits::kDefaultDurationS;
    std::vector<Phase> phases;    // contiguous, sorted, never empty after parsing
    std::vector<Hitch> hitches;   // absolute times, sorted
    std::vector<IoBurst> bursts;  // absolute times, sorted

    const Phase& phaseAt(double tS) const;
    std::size_t phaseIndexAt(double tS) const;
    std::uint32_t fixtureMb() const;  // largest burst, 0 if none
};

enum class Mode { Run, ListAdapters, PrintAdapterOnly, Help };

struct RendererOptions {
    Mode mode = Mode::Run;
    AdapterSelector adapter;
    int width = 1280;
    int height = 720;
    bool borderless = false;  // a title-less window covering the primary monitor, as many games use; sets width and height
    std::uint64_t seed = 1;
    std::filesystem::path ioDir;
    std::filesystem::path groundTruth;
    bool threadNames = false;                // name the threads (ludoris-main, ludoris-worker-<n>, ...)
    bool wakeChain = false;                  // the main thread wakes a worker every frame
    std::optional<double> loadDllAtS;        // load ludoris-test-plugin.dll at this time
    std::optional<RuntimeShaders> runtimeShaders;
    RunPlan plan;
    Notes notes;  // clamping messages, printed to stderr
};

// `args` excludes argv[0]. Unknown options, missing values and malformed values are InvalidArgument errors.
Result<RendererOptions> parseCommandLine(const std::vector<std::string>& args);

// Parses a ludoris.renderer_scenario/1.0 document (inline JSON text). `base` supplies the defaults a phase may override.
struct Scenario {
    struct PhaseSpec {
        std::string name;
        double durationS = 0;
        std::optional<std::int64_t> gpuLoad;
        std::optional<double> cpuWorkMs;
        std::optional<int> workerThreads;
        std::optional<double> workerLoadMs;
        std::optional<double> capFps;
        std::optional<int> presentInterval;
        std::optional<double> renderScale;
        std::optional<AllocSpec> alloc;
        std::vector<Hitch> hitches;    // relative to the phase start
        std::vector<IoBurst> bursts;   // relative to the phase start
    };
    std::vector<PhaseSpec> phases;
};
Result<Scenario> parseScenarioJson(std::string_view json, Notes& notes);

std::string usageText();

}  // namespace ludoris::renderer
