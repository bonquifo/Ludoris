#include "deep_export.h"

#include "../platform/uuid_gen.h"

#include <set>

namespace ludoris::inspection {

const std::vector<WatchedApi>& watchedApis() {
    static const std::vector<WatchedApi> v = {
        {"allocator", "HeapAlloc", EvidenceArea::MemoryApi},
        {"allocator", "HeapReAlloc", EvidenceArea::MemoryApi},
        {"allocator", "HeapFree", EvidenceArea::MemoryApi},
        {"allocator", "VirtualAlloc", EvidenceArea::MemoryApi},
        {"allocator", "VirtualFree", EvidenceArea::MemoryApi},
        {"allocator", "NtAllocateVirtualMemory", EvidenceArea::MemoryApi},
        {"allocator", "malloc", EvidenceArea::MemoryApi},
        {"allocator", "free", EvidenceArea::MemoryApi},
        {"graphics", "D3D12CreateDevice", EvidenceArea::GraphicsApi},
        {"graphics", "D3D11CreateDevice", EvidenceArea::GraphicsApi},
        {"graphics", "D3D11CreateDeviceAndSwapChain", EvidenceArea::GraphicsApi},
        {"graphics", "CreateDXGIFactory", EvidenceArea::GraphicsApi},
        {"graphics", "CreateDXGIFactory1", EvidenceArea::GraphicsApi},
        {"graphics", "CreateDXGIFactory2", EvidenceArea::GraphicsApi},
        {"graphics", "vkCreateInstance", EvidenceArea::GraphicsApi},
        {"graphics", "wglCreateContext", EvidenceArea::GraphicsApi},
        {"file_io", "CreateFileW", EvidenceArea::FileIoApi},
        {"file_io", "CreateFileA", EvidenceArea::FileIoApi},
        {"file_io", "CreateFile2", EvidenceArea::FileIoApi},
        {"file_io", "ReadFile", EvidenceArea::FileIoApi},
        {"file_io", "ReadFileEx", EvidenceArea::FileIoApi},
        {"file_io", "WriteFile", EvidenceArea::FileIoApi},
        {"file_io", "NtReadFile", EvidenceArea::FileIoApi},
        {"file_io", "CreateFileMappingW", EvidenceArea::FileIoApi},
        {"file_io", "MapViewOfFile", EvidenceArea::FileIoApi},
        {"thread", "CreateThread", EvidenceArea::ThreadApi},
        {"thread", "_beginthreadex", EvidenceArea::ThreadApi},
        {"thread", "SetThreadAffinityMask", EvidenceArea::ThreadApi},
        {"thread", "SetThreadPriority", EvidenceArea::ThreadApi},
        {"thread", "SetThreadIdealProcessor", EvidenceArea::ThreadApi},
        {"sync", "WaitForSingleObject", EvidenceArea::SyncApi},
        {"sync", "WaitForMultipleObjects", EvidenceArea::SyncApi},
        {"sync", "EnterCriticalSection", EvidenceArea::SyncApi},
        {"sync", "AcquireSRWLockExclusive", EvidenceArea::SyncApi},
        {"sync", "SleepConditionVariableSRW", EvidenceArea::SyncApi},
        {"sync", "WaitOnAddress", EvidenceArea::SyncApi},
    };
    return v;
}

std::string watchFileContents() {
    std::string out;
    for (const auto& w : watchedApis()) {
        out += w.category;
        out += '\t';
        out += w.name;
        out += '\n';
    }
    return out;
}

namespace {

Error mismatch(const std::string& why) {
    return makeError(ErrorCode::SchemaMismatch, Subsystem::Inspection, "The deep analysis output did not match the expected format and was discarded.", why);
}

bool isUint(const nlohmann::json& j, const char* key, std::uint64_t maxValue) {
    return j.contains(key) && j[key].is_number_unsigned() && j[key].get<std::uint64_t>() <= maxValue;
}

}  // namespace

Result<DeepOutcome> evidenceFromDeepExport(const nlohmann::json& doc, const std::string& sha256, const DeepExportLimits& limits) {
    if (!doc.is_object() || doc.value("schema", "") != "ludoris.deep_export/1.0") return mismatch("unknown schema");
    if (!doc.contains("ghidraVersion") || !doc["ghidraVersion"].is_string() || doc["ghidraVersion"].get<std::string>().size() > 64) return mismatch("ghidraVersion");
    if (!doc.contains("analyzed") || !doc["analyzed"].is_boolean()) return mismatch("analyzed");
    if (!isUint(doc, "imageBase", ~0ull) || !isUint(doc, "functionCount", 100'000'000)) return mismatch("imageBase/functionCount");
    if (!doc.contains("sections") || !doc["sections"].is_array() || doc["sections"].size() > limits.maxSections) return mismatch("sections");
    if (!doc.contains("apis") || !doc["apis"].is_array() || doc["apis"].size() > limits.maxApis) return mismatch("apis");

    DeepOutcome out;
    nlohmann::json sections = nlohmann::json::array();
    for (const auto& s : doc["sections"]) {
        if (!s.is_object() || !s.contains("name") || !s["name"].is_string() || s["name"].get<std::string>().size() > 64 ||
            !isUint(s, "rva", 0xFFFFFFFFull) || !isUint(s, "size", 0x7FFFFFFFFFFFull) || !s.contains("executable") || !s["executable"].is_boolean())
            return mismatch("a section entry is malformed: " + s.dump().substr(0, 200));
        sections.push_back({{"name", s["name"]}, {"rva", s["rva"]}, {"size", s["size"]}, {"executable", s["executable"]}});
    }

    std::set<std::string> seen;
    for (const auto& a : doc["apis"]) {
        if (!a.is_object() || !a.contains("category") || !a["category"].is_string() || !a.contains("name") || !a["name"].is_string())
            return mismatch("an api entry is malformed");
        const std::string cat = a["category"].get<std::string>();
        const std::string name = a["name"].get<std::string>();
        const WatchedApi* known = nullptr;
        for (const auto& w : watchedApis())
            if (cat == w.category && name == w.name) known = &w;
        if (!known) return mismatch("api '" + name + "' is not on the watch list");
        if (!seen.insert(cat + "/" + name).second) return mismatch("api '" + name + "' appears twice");
        if (!isUint(a, "functionCount", 100'000'000) || !isUint(a, "xrefCount", 1'000'000'000)) return mismatch("api counts");
        if (!a.contains("functions") || !a["functions"].is_array() || a["functions"].size() > limits.maxFunctionsPerApi) return mismatch("api functions");
        std::string topNames;
        std::optional<std::uint32_t> topRva;
        int idx = 0;
        for (const auto& f : a["functions"]) {
            if (!f.is_object() || !isUint(f, "entryRva", 0xFFFFFFFFull) || !isUint(f, "xrefCount", 1'000'000'000) || !f.contains("name") ||
                !(f["name"].is_null() || (f["name"].is_string() && f["name"].get<std::string>().size() <= 256)))
                return mismatch("a function entry is malformed");
            if (idx == 0) topRva = f["entryRva"].get<std::uint32_t>();
            if (idx < 3 && f["name"].is_string()) topNames += (topNames.empty() ? "" : ", ") + f["name"].get<std::string>();
            ++idx;
        }
        const auto fnCount = a["functionCount"].get<std::uint64_t>();
        const auto xrefs = a["xrefCount"].get<std::uint64_t>();
        InspectionEvidence e;
        e.id = newId<EvidenceTag>();
        e.area = known->area;
        e.source = "ghidra";
        e.moduleName = name;
        e.rva = topRva;
        e.peField = topRva ? std::optional<std::string>("most-referencing function entry") : std::nullopt;
        e.strength = EvidenceStrength::Weak;
        e.observed = std::to_string(fnCount) + " function(s) reference " + name + " (" + std::to_string(xrefs) + " reference(s))" +
                     (topNames.empty() ? "" : "; named: " + topNames);
        e.status = MetricStatus::Ok;
        e.ruleId = std::string("deep.api_refs.") + cat;
        e.ruleVersion = "1.0.0";
        e.conclusion = "Code in this build calls " + name + "; this does not show how often, or whether that code path matters while playing.";
        e.explanation = "Reference counts from an offline analysis of build " + sha256.substr(0, 12) + " (call sites, not runtime calls).";
        out.evidence.push_back(std::move(e));
    }
    out.analysisIncomplete = !doc["analyzed"].get<bool>();
    out.details = {{"tool", "ghidra"},
                   {"ghidraVersion", doc["ghidraVersion"]},
                   {"functionCount", doc["functionCount"]},
                   {"sections", std::move(sections)},
                   {"exportSchema", "ludoris.deep_export/1.0"}};
    return out;
}

}  // namespace ludoris::inspection
