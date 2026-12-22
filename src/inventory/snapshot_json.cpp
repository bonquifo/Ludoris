#include "snapshot_json.h"

namespace ludoris::inventory {

nlohmann::json gpuToJson(const GpuInfo& gpu) {
    nlohmann::json j = gpu;
    j.erase("nvmlUuid");
    return j;
}

nlohmann::json snapshotToJson(const HardwareSnapshot& s) {
    nlohmann::json j = s;
    for (auto& gpu : j["gpus"]) gpu.erase("nvmlUuid");
    if (s.memory.countersStatus != MetricStatus::Ok) {
        for (const char* k : {"totalPhysical", "availablePhysical", "commitTotal", "commitLimit"}) j["memory"][k] = nullptr;
    }
    for (size_t i = 0; i < s.storage.size(); ++i) {
        if (s.storage[i].volumeSpaceStatus != MetricStatus::Ok) {
            j["storage"][i]["volumeTotalBytes"] = nullptr;
            j["storage"][i]["volumeFreeBytes"] = nullptr;
        }
    }
    return j;
}

}  // namespace ludoris::inventory
