#include "default_deps.h"

#include "../inspection/engine/engine_log.h"
#include "../platform/text.h"
#include "etw/detailed_trace_provider.h"
#include "observers/environment_observer.h"
#include "presentmon/presentmon_provider.h"
#include "sensors/sensor_sampler.h"

namespace ludoris::capture {

Result<GpuInfo> chooseCaptureAdapter(inventory::HardwareService& hardware, const std::optional<std::string>& explicitKey,
                                     const std::optional<std::string>& preferredKey) {
    if (explicitKey && !explicitKey->empty()) return hardware.resolveAdapterByKey(*explicitKey);
    if (preferredKey && !preferredKey->empty()) {
        auto r = hardware.resolveAdapterByKey(*preferredKey);
        if (r) return r;
    }
    LUDORIS_TRY(all, hardware.listAdapters());
    std::vector<GpuInfo> nvidia;
    for (const auto& g : all.value()) if (g.isNvidia) nvidia.push_back(g);
    if (nvidia.empty())
        return makeError(ErrorCode::NotFound, Subsystem::Capture, "No NVIDIA graphics adapter was found.", {}, false,
                         "Ludoris profiles NVIDIA graphics cards.");
    if (nvidia.size() > 1)
        return makeError(ErrorCode::Ambiguous, Subsystem::Capture, "More than one NVIDIA adapter is present.", {}, false,
                         "Choose one with `hardware choose` or pass --adapter.");
    return nvidia.front();
}

CaptureDeps makeSystemCaptureDeps(storage::Store& store, std::shared_ptr<inventory::HardwareService> hardware, const SystemDepsOptions& options) {
    CaptureDeps d;
    d.store = &store;
    d.makeFrameProvider = [&store, env = options.environment](const CaptureRequest&) -> Result<std::unique_ptr<ICaptureProvider>> {
        presentmon::PresentMonProviderOptions o;
        o.environment = env;
        o.store = &store;
        return std::unique_ptr<ICaptureProvider>(new presentmon::PresentMonProvider(std::move(o)));
    };
    d.settingsSnapshot = options.settingsSnapshot;
    d.engineLog = [](const std::filesystem::path& program, std::int64_t from, std::int64_t to) {
        namespace engine = inspection::engine;
        return engine::readEngineLog(engine::readEngineFacts(program), engine::userLogFolders(), from, to);
    };
    d.makeAuxProviders = [hardware, detailed = options.detailedTraceProviders, snapshot = options.settingsSnapshot](const CaptureRequest& req) {
        std::vector<std::unique_ptr<ICaptureProvider>> out;
        if (detailed && req.scopes.detailedTrace) {
            etw::DetailedTraceOptions o;
            o.disclosureAccepted = req.scopes.acceptedSystemTraceDisclosure;
            out.push_back(std::make_unique<etw::DetailedTraceProvider>(o));
        }
        if (req.scopes.hardwareCounters) {
            SensorSamplerOptions sampler;
            sampler.sampleThreads = req.scopes.threadSampling;
            sampler.threadSkipReason = req.threadSkipReason;
            out.push_back(std::make_unique<SensorSampler>(makeSystemSensorSources(*hardware), sampler));
        }
        EnvironmentOptions environment;
        environment.display = makeSystemDisplaySource();
        environment.shaderCache = makeSystemShaderCacheSource();
        environment.snapshot = snapshot;
        out.push_back(std::make_unique<EnvironmentObserver>(std::move(environment)));
        return out;
    };
    d.probeCapabilities = [hardware] {
        std::map<std::string, CapabilityInfo> out;
        const auto registry = hardware->probeCapabilities();
        for (const auto& c : registry.all()) out[c.id] = CapabilityInfo{c.status, c.reason, c.remediation};
        return out;
    };
    d.resolveAdapter = [hardware](const std::string& key) { return hardware->resolveAdapterByKey(key); };
    d.takeSnapshot = [hardware](const std::string& adapterKey, const std::optional<std::string>& gamePath) -> Result<HardwareSnapshot> {
        inventory::SnapshotOptions o;
        if (!adapterKey.empty()) o.selectedAdapterKey = adapterKey;
        if (gamePath) o.gameExecutablePath = pathFromUtf8(*gamePath);
        return hardware->snapshot(o);
    };
    return d;
}

}  // namespace ludoris::capture
