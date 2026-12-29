#include "detail_collector.h"

#include "../../platform/text.h"

#include <algorithm>
#include <cmath>
#include <cwctype>

namespace ludoris::capture::etw {

namespace {

constexpr std::uint32_t kMemCommit = 0x1000, kMemReserve = 0x2000, kMemDecommit = 0x4000, kMemRelease = 0x8000;
constexpr std::uint32_t kNoIntermediateBuffering = 0x8;            // create option
constexpr std::uint64_t kKernelSpace = 0xFFFF000000000000ull;

enum Cat { kShaderCache, kGame, kTemp, kUserData, kSystem, kOther, kUnknown };
constexpr const char* kCategoryNames[] = {"shader_cache", "game", "temp", "user_data", "system", "other", "unknown"};

bool startsWith(const std::wstring& s, const wchar_t* p) { return s.rfind(p, 0) == 0; }
bool contains(const std::wstring& s, const wchar_t* p) { return s.find(p) != std::wstring::npos; }

// Lower case, one kind of separator, without the volume, so a device path and a drive path compare equal.
std::wstring normalize(const std::wstring& path) {
    std::wstring p = path;
    for (auto& c : p) c = c == L'/' ? L'\\' : static_cast<wchar_t>(std::towlower(c));
    if (startsWith(p, L"\\??\\") || startsWith(p, L"\\\\?\\")) p.erase(0, 4);
    if (startsWith(p, L"\\device\\")) {
        const auto next = p.find(L'\\', 8);
        p.erase(0, next == std::wstring::npos ? p.size() : next);
    } else if (p.size() >= 2 && p[1] == L':') {
        p.erase(0, 2);
    }
    return p;
}

std::wstring parentOf(const std::wstring& p) {
    const auto slash = p.find_last_of(L'\\');
    return slash == std::wstring::npos ? std::wstring() : p.substr(0, slash);
}

std::wstring baseName(const std::wstring& p) {
    const auto slash = p.find_last_of(L'\\');
    return slash == std::wstring::npos ? p : p.substr(slash + 1);
}

bool under(const std::wstring& path, const std::wstring& folder) {
    return !folder.empty() && path.size() > folder.size() && path.compare(0, folder.size(), folder) == 0 && path[folder.size()] == L'\\';
}

double share(std::uint64_t part, std::uint64_t whole) {
    return whole == 0 ? 0.0 : std::round(static_cast<double>(part) / static_cast<double>(whole) * 10000.0) / 10000.0;
}
double rounded(double v) { return std::round(v * 100.0) / 100.0; }

template <class K>
std::vector<std::pair<K, std::uint64_t>> largest(const std::map<K, std::uint64_t>& m, std::size_t count) {
    std::vector<std::pair<K, std::uint64_t>> v(m.begin(), m.end());
    std::stable_sort(v.begin(), v.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
    if (v.size() > count) v.resize(count);
    return v;
}

}  // namespace

DetailCollector::DetailCollector(DetailConfig config, const ModuleRoles& roles) : cfg_(std::move(config)), roles_(roles) {
    cfg_.binNs = std::max<std::int64_t>(cfg_.binNs, 1'000'000);
    exePath_ = normalize(cfg_.gameExecutable);
    if (exePath_.empty()) return;
    if (const auto steam = exePath_.find(L"\\steamapps\\common\\"); steam != std::wstring::npos) {
        const auto end = exePath_.find(L'\\', steam + 18);
        gameFolder_ = exePath_.substr(0, end);
    } else if (const auto bin = exePath_.find(L"\\binaries\\"); bin != std::wstring::npos) {
        gameFolder_ = exePath_.substr(0, bin);
        engineFolder_ = parentOf(gameFolder_) + L"\\engine";
    } else {
        gameFolder_ = parentOf(exePath_);
    }
}

void DetailCollector::seedThreads(const std::vector<std::uint32_t>& tids) {
    for (const auto tid : tids)
        if (!liveThreads_.count(tid)) addThread(tid);
}

std::size_t DetailCollector::addThread(std::uint32_t tid) {
    if (threads_.size() >= cfg_.maxThreads) return kNone;
    Thread t;
    t.tid = tid;
    threads_.push_back(std::move(t));
    liveThreads_[tid] = threads_.size() - 1;
    return threads_.size() - 1;
}

DetailCollector::Thread* DetailCollector::thread(std::uint32_t tid) {
    const auto it = liveThreads_.find(tid);
    return it == liveThreads_.end() ? nullptr : &threads_[it->second];
}

int DetailCollector::groupOf(std::uint32_t cpu) const {
    return cpu < cfg_.cpuGroups.size() ? std::max(0, cfg_.cpuGroups[cpu]) : 0;
}

void DetailCollector::charge(std::size_t index, std::uint32_t cpu, std::int64_t ns) {
    if (ns <= 0) return;
    auto& t = threads_[index];
    const auto g = static_cast<std::size_t>(std::min(groupOf(cpu), 63));
    if (t.groupNs.size() <= g) t.groupNs.resize(g + 1, 0);
    t.groupNs[g] += ns;
}

const DetailCollector::Range* DetailCollector::rangeOf(std::uint64_t address) const {
    auto it = ranges_.upper_bound(address);
    if (it == ranges_.begin()) return nullptr;
    --it;
    return address < it->second.end ? &it->second : nullptr;
}

void DetailCollector::ingest(const EtwEvent& e) {
    if (finished_) return;
    switch (e.kind) {
    case EtwEventKind::ThreadStart: {
        if (e.pid != cfg_.targetPid) return;
        std::size_t index = kNone;
        if (const auto it = liveThreads_.find(e.tid); it != liveThreads_.end()) index = it->second;
        else index = addThread(e.tid);
        if (index == kNone) return;
        if (e.address != 0) threads_[index].startAddress = e.address;
        if (!e.name.empty()) threads_[index].name = sanitizeName(e.name, 32);
        return;
    }
    case EtwEventKind::ThreadName:
        if (e.pid == cfg_.targetPid)
            if (Thread* t = thread(e.tid); t && !e.name.empty()) t->name = sanitizeName(e.name, 32);
        return;
    case EtwEventKind::ThreadEnd: {
        const auto it = liveThreads_.find(e.tid);
        if (it == liveThreads_.end()) return;
        for (auto r = running_.begin(); r != running_.end();) {
            if (r->second.first == it->second) {
                charge(it->second, r->first, e.timestampNs - r->second.second);
                r = running_.erase(r);
            } else {
                ++r;
            }
        }
        liveThreads_.erase(it);                        // the id may be given to another thread
        return;
    }
    case EtwEventKind::ImageLoad:
    case EtwEventKind::ImageUnload: onImage(e); return;
    case EtwEventKind::CpuSample: onSample(e); return;
    case EtwEventKind::ContextSwitch: onSwitch(e); return;
    case EtwEventKind::ReadyThread: {
        if (!cfg_.scheduler) return;
        const auto woken = liveThreads_.find(e.tid);
        if (woken == liveThreads_.end()) return;
        ++wakes_;
        const auto waker = liveThreads_.find(e.tid2);
        if (waker == liveThreads_.end() || waker->second == woken->second) return;
        const std::pair<std::size_t, std::size_t> key{waker->second, woken->second};
        if (const auto p = wakePairs_.find(key); p != wakePairs_.end()) ++p->second;
        else if (wakePairs_.size() < cfg_.maxWakePairs) wakePairs_.emplace(key, 1);
        return;
    }
    case EtwEventKind::VirtualAlloc: onAlloc(e); return;
    case EtwEventKind::FileCreate:
    case EtwEventKind::FileIo: onFile(e); return;
    default: return;
    }
}

void DetailCollector::onImage(const EtwEvent& e) {
    if (!cfg_.images || e.origin != cfg_.imageOrigin || e.pid != cfg_.targetPid || e.address == 0) return;
    if (e.kind == EtwEventKind::ImageUnload) {
        const auto it = ranges_.find(e.address);
        if (it == ranges_.end()) return;
        if (unloaded_.size() < cfg_.maxModules) unloaded_.emplace_back(it->first, it->second);
        ranges_.erase(it);
        return;
    }
    const std::wstring path = normalize(e.name);
    const std::wstring base = baseName(path);
    if (base.empty()) return;
    const std::string name = sanitizeName(base, 96);
    std::size_t index = kNone;
    if (const auto it = moduleByName_.find(name); it != moduleByName_.end()) {
        index = it->second;
    } else {
        if (modules_.size() >= cfg_.maxModules) return;
        Module m;
        m.name = name;
        m.inGameFolder = under(path, gameFolder_) || under(path, engineFolder_);
        const bool own = !exePath_.empty() && path == exePath_;
        // A Unity IL2CPP game's own code is in GameAssembly.dll; the program beside it only starts it.
        const bool compiled = name == "gameassembly.dll" && m.inGameFolder;
        m.role = own || compiled ? "game" : roles_.classify(name, m.inGameFolder, startsWith(path, L"\\windows\\"));
        m.atSeconds = static_cast<double>(e.timestampNs) / 1e9;
        m.atStart = e.timestampNs < cfg_.originNs + 1'000'000'000;
        modules_.push_back(std::move(m));
        index = modules_.size() - 1;
        moduleByName_.emplace(name, index);
        if (own) gameModule_ = index;
        if (own && codeModule_ == kNone) codeModule_ = index;
        if (compiled) {
            codeModule_ = index;
            gameRvas_.clear();
        }
    }
    const std::uint64_t end = e.address + std::max<std::uint64_t>(e.bytes, 1);
    for (auto it = ranges_.lower_bound(e.address); it != ranges_.end() && it->first < end;) it = ranges_.erase(it);
    if (ranges_.size() < cfg_.maxModules) ranges_[e.address] = Range{end, index};
}

void DetailCollector::onSample(const EtwEvent& e) {
    if (!cfg_.sampling || !thread(e.tid) || e.address == 0) return;
    ++samples_;
    if (e.address >= kKernelSpace) {
        ++kernelSamples_;
        return;
    }
    if (const Range* r = rangeOf(e.address)) {
        ++moduleSamples_[r->module];
        if (r->module == codeModule_) {
            auto it = ranges_.upper_bound(e.address);
            --it;
            const auto rva = static_cast<std::uint32_t>(e.address - it->first);
            if (const auto g = gameRvas_.find(rva); g != gameRvas_.end()) ++g->second;
            else if (gameRvas_.size() < cfg_.maxSampleAddresses) gameRvas_.emplace(rva, 1);
        }
        return;
    }
    if (const auto u = unresolved_.find(e.address); u != unresolved_.end()) ++u->second;
    else if (unresolved_.size() < cfg_.maxSampleAddresses) unresolved_.emplace(e.address, 1);
    else ++unresolvedOverflow_;
}

void DetailCollector::onSwitch(const EtwEvent& e) {
    if (!cfg_.scheduler) return;
    if (const auto r = running_.find(e.cpu); r != running_.end()) {
        charge(r->second.first, e.cpu, e.timestampNs - r->second.second);
        running_.erase(r);
    }
    const auto next = liveThreads_.find(e.tid);
    if (next == liveThreads_.end()) return;
    running_[e.cpu] = {next->second, e.timestampNs};
    auto& t = threads_[next->second];
    const int g = groupOf(e.cpu);
    if (t.lastGroup >= 0 && t.lastGroup != g) ++t.moves;
    t.lastGroup = g;
}

DetailCollector::Bin* DetailCollector::binAt(std::int64_t ts) {
    if (ts < 0 || ts < horizon_) return nullptr;
    return &bins_[ts / cfg_.binNs];
}

void DetailCollector::onAlloc(const EtwEvent& e) {
    if (!cfg_.allocations || e.pid != cfg_.targetPid) return;
    Bin* bin = binAt(e.timestampNs);
    if (bin) ++bin->ops;
    if (allocThreads_.size() < 4096) allocThreads_.insert(e.tid);
    if (e.flags & kMemReserve) {
        ++reserveOps_;
        reservedBytes_ += e.bytes;
        if (bin) bin->reserve += e.bytes;
    }
    if (e.flags & kMemCommit) {
        ++commitOps_;
        committedBytes_ += e.bytes;
        if (bin) bin->commit += e.bytes;
    }
    if (e.flags & (kMemRelease | kMemDecommit)) {
        ++releaseOps_;
        if (bin) bin->release += e.bytes;
    }
    if (e.flags & (kMemReserve | kMemCommit)) {
        int bucket = 0;
        while (bucket + 1 < kSizeBuckets && (4096ull << bucket) < e.bytes) ++bucket;
        ++sizes_[bucket];
    }
}

void DetailCollector::onFile(const EtwEvent& e) {
    if (!cfg_.files || e.origin != cfg_.fileOrigin || e.pid != cfg_.targetPid) return;
    if (e.kind == EtwEventKind::FileCreate) {
        if (e.fileObject == 0) return;
        const std::wstring p = normalize(e.name);
        FileInfo info;
        if (p.empty()) info.category = kUnknown;
        else if (contains(p, L"\\nvidia\\dxcache\\") || contains(p, L"\\nvidia\\glcache\\") || contains(p, L"\\nvidia corporation\\nv_cache\\") ||
                 contains(p, L"\\d3dscache\\") || contains(p, L"\\steamapps\\shadercache\\") || contains(p, L"\\amd\\dxcache\\"))
            info.category = kShaderCache;
        else if (under(p, gameFolder_) || under(p, engineFolder_)) info.category = kGame;
        else if (contains(p, L"\\appdata\\local\\temp\\") || startsWith(p, L"\\windows\\temp\\")) info.category = kTemp;
        else if (startsWith(p, L"\\users\\") && (contains(p, L"\\documents\\") || contains(p, L"\\saved games\\") || contains(p, L"\\appdata\\")))
            info.category = kUserData;
        else if (startsWith(p, L"\\windows\\")) info.category = kSystem;
        else info.category = kOther;
        info.unbuffered = (e.options & kNoIntermediateBuffering) != 0;
        if (!fileObjects_.count(e.fileObject)) {
            fileOrder_.push_back(e.fileObject);
            if (fileOrder_.size() > cfg_.maxFileObjects) {
                fileObjects_.erase(fileOrder_.front());
                fileOrder_.pop_front();
            }
        }
        fileObjects_[e.fileObject] = info;
        return;
    }
    const auto it = fileObjects_.find(e.fileObject);
    const FileInfo info = it == fileObjects_.end() ? FileInfo{kUnknown, false} : it->second;
    Category& c = categories_[info.category];
    if (e.write) {
        c.writeBytes += e.bytes;
        if (info.category == kShaderCache)
            if (Bin* bin = binAt(e.timestampNs)) bin->cacheWrite += e.bytes;
    } else {
        c.readBytes += e.bytes;
        ++c.reads;
    }
    if (info.unbuffered) unbufferedBytes_ += e.bytes;
}

void DetailCollector::emitBins(std::int64_t beforeIndex, std::vector<EtwRow>& out) {
    const std::string entity = "pid:" + std::to_string(cfg_.targetPid);
    while (!bins_.empty() && bins_.begin()->first < beforeIndex) {
        const auto [index, bin] = *bins_.begin();
        bins_.erase(bins_.begin());
        const auto row = [&](const char* id, const char* unit, std::uint64_t value) {
            if (value == 0 || rows_ >= cfg_.maxRows) return;
            ++rows_;
            out.push_back(EtwRow{index * cfg_.binNs, (index + 1) * cfg_.binNs, EtwRowScope::Process, id, entity, unit,
                                 static_cast<double>(value)});
        };
        row(metric::kProcessAllocReserveBytes, "bytes", bin.reserve);
        row(metric::kProcessAllocCommitBytes, "bytes", bin.commit);
        row(metric::kProcessAllocReleaseBytes, "bytes", bin.release);
        row(metric::kProcessAllocOps, "count", bin.ops);
        row(metric::kProcessShaderCacheWriteBytes, "bytes", bin.cacheWrite);
    }
}

std::vector<EtwRow> DetailCollector::drain(std::int64_t watermarkNs) {
    std::vector<EtwRow> out;
    if (finished_ || watermarkNs <= cfg_.reorderSlackNs) return out;
    const std::int64_t index = (watermarkNs - cfg_.reorderSlackNs) / cfg_.binNs;
    emitBins(index, out);
    horizon_ = std::max(horizon_, index * cfg_.binNs);
    return out;
}

std::vector<EtwRow> DetailCollector::finish(std::int64_t endNs) {
    std::vector<EtwRow> out;
    if (finished_) return out;
    finished_ = true;
    for (const auto& [cpu, run] : running_) charge(run.first, cpu, endNs - run.second);
    running_.clear();
    emitBins(INT64_MAX, out);
    return out;
}

DetailFacts DetailCollector::facts(std::int64_t endNs, const FunctionRangesSource& functions) const {
    DetailFacts out;
    const double seconds = static_cast<double>(endNs - cfg_.originNs) / 1e9;

    // Libraries.
    std::uint64_t unrecognized = 0;
    for (const auto& m : modules_) unrecognized += m.role == "other" ? 1 : 0;
    // The game's own image was loaded before the trace began, so seeing it means the loaded libraries were listed.
    const bool complete = gameModule_ != kNone;
    nlohmann::json summary = {{"status", !cfg_.images ? "unavailable" : complete ? "ok" : "partial"},
                              {"loaded", modules_.size()},
                              {"unrecognized", unrecognized}};
    if (!cfg_.images) summary["reason"] = cfg_.imagesNote;
    else if (!complete) summary["reason"] = "the libraries already loaded were not listed; only later loads were seen";
    out.emplace_back("modules_summary", std::move(summary));
    // What Windows itself brings in says little; keep the rest first when there are too many.
    std::vector<const Module*> listed;
    for (const auto& m : modules_)
        if (m.role != "windows") listed.push_back(&m);
    for (const auto& m : modules_)
        if (m.role == "windows") listed.push_back(&m);
    if (listed.size() > 400) listed.resize(400);
    for (const Module* m : listed)
        out.emplace_back("module", nlohmann::json{{"name", m->name},
                                                  {"role", m->role},
                                                  {"at_s", rounded(m->atSeconds)},
                                                  {"in_game_folder", m->inGameFolder},
                                                  {"at_start", m->atStart}});

    const auto moduleAt = [&](std::uint64_t address) -> std::size_t {
        if (const Range* r = rangeOf(address)) return r->module;
        for (auto it = unloaded_.rbegin(); it != unloaded_.rend(); ++it)
            if (address >= it->first && address < it->second.end) return it->second.module;
        return kNone;
    };

    // CPU samples.
    if (cfg_.sampling && samples_ > 0) {
        std::map<std::size_t, std::uint64_t> byModule(moduleSamples_.begin(), moduleSamples_.end());
        std::uint64_t unresolved = unresolvedOverflow_;
        for (const auto& [address, count] : unresolved_) {
            const std::size_t m = moduleAt(address);
            if (m == kNone) unresolved += count;
            else byModule[m] += count;
        }
        std::map<std::string, std::uint64_t> byRole;
        for (const auto& [m, count] : byModule) byRole[modules_[m].role] += count;
        if (kernelSamples_ > 0) byRole["kernel"] += kernelSamples_;
        if (unresolved > 0) byRole["unresolved"] += unresolved;
        nlohmann::json roles = nlohmann::json::array(), list = nlohmann::json::array(), top = nlohmann::json::array();
        for (const auto& [role, count] : largest(byRole, 16)) roles.push_back({{"role", role}, {"share", share(count, samples_)}});
        for (const auto& [m, count] : largest(byModule, 16))
            list.push_back({{"name", modules_[m].name.substr(0, 64)}, {"role", modules_[m].role}, {"share", share(count, samples_)}});
        if (!gameRvas_.empty() && functions) {
            auto ranges = functions();
            std::sort(ranges.begin(), ranges.end(), [](const auto& a, const auto& b) { return a.begin < b.begin; });
            std::map<std::uint32_t, std::uint64_t> byFunction;
            for (const auto& [rva, count] : gameRvas_) {
                auto it = std::upper_bound(ranges.begin(), ranges.end(), rva, [](std::uint32_t v, const auto& r) { return v < r.begin; });
                if (it == ranges.begin()) continue;
                --it;
                if (rva < it->end) byFunction[it->function] += count;
            }
            for (const auto& [rva, count] : largest(byFunction, 10)) top.push_back({{"rva", rva}, {"share", share(count, samples_)}});
        }
        const std::uint64_t inGame = byRole.count("game") ? byRole.at("game") : 0;
        out.emplace_back("cpu_samples", nlohmann::json{{"total", samples_},
                                                       {"roles", std::move(roles)},
                                                       {"modules", std::move(list)},
                                                       {"functions", std::move(top)},
                                                       {"functions_in", codeModuleName()},
                                                       {"game_share", share(inGame, samples_)}});
    }

    // Memory.
    if (cfg_.allocations && seconds > 0) {
        std::uint64_t sized = 0;
        for (const auto n : sizes_) sized += n;
        nlohmann::json sizes = nlohmann::json::array();
        for (int i = 0; i < kSizeBuckets; ++i)
            if (sizes_[i] > 0) sizes.push_back({{"up_to_bytes", 4096ull << i}, {"share", share(sizes_[i], sized)}});
        out.emplace_back("alloc", nlohmann::json{{"duration_s", rounded(seconds)},
                                                 {"reserve_per_s", rounded(static_cast<double>(reserveOps_) / seconds)},
                                                 {"commit_per_s", rounded(static_cast<double>(commitOps_) / seconds)},
                                                 {"release_per_s", rounded(static_cast<double>(releaseOps_) / seconds)},
                                                 {"reserved_bytes", reservedBytes_},
                                                 {"committed_bytes", committedBytes_},
                                                 {"sizes", std::move(sizes)},
                                                 {"distinct_threads", allocThreads_.size()}});
    }

    // Threads.
    const auto nameOf = [&](std::size_t i) {
        return threads_[i].name.empty() ? "thread " + std::to_string(threads_[i].tid) : threads_[i].name;
    };
    if (cfg_.scheduler && wakes_ > 0 && seconds > 0) {
        std::map<std::pair<std::size_t, std::size_t>, std::uint64_t> all(wakePairs_.begin(), wakePairs_.end());
        nlohmann::json pairs = nlohmann::json::array();
        for (const auto& [key, count] : largest(all, 16))
            pairs.push_back({{"from", nameOf(key.first)},
                             {"to", nameOf(key.second)},
                             {"from_tid", threads_[key.first].tid},
                             {"to_tid", threads_[key.second].tid},
                             {"per_s", rounded(static_cast<double>(count) / seconds)},
                             {"share", share(count, wakes_)}});
        out.emplace_back("wake_pairs", nlohmann::json{{"total_wakes", wakes_}, {"pairs", std::move(pairs)}});
    }
    if (cfg_.scheduler) {
        std::map<std::size_t, std::uint64_t> busy;
        for (std::size_t i = 0; i < threads_.size(); ++i) {
            std::uint64_t ns = 0;
            for (const auto g : threads_[i].groupNs) ns += static_cast<std::uint64_t>(g);
            if (ns > 0) busy[i] = ns;
        }
        nlohmann::json list = nlohmann::json::array();
        for (const auto& [i, ns] : largest(busy, 20)) {
            const Thread& t = threads_[i];
            const auto main = std::max_element(t.groupNs.begin(), t.groupNs.end()) - t.groupNs.begin();
            const std::size_t m = t.startAddress ? moduleAt(t.startAddress) : kNone;
            nlohmann::json e = {{"tid", t.tid}, {"group", main}, {"moves", t.moves}, {"cpu_ms", std::round(static_cast<double>(ns) / 1e6)}};
            if (!t.name.empty()) e["name"] = t.name;
            if (m != kNone) e["module"] = modules_[m].name.substr(0, 48);
            list.push_back(std::move(e));
        }
        if (!list.empty()) {
            int groups = 0;
            for (const int g : cfg_.cpuGroups) groups = std::max(groups, g + 1);
            out.emplace_back("etw_threads", nlohmann::json{{"core_groups", std::max(groups, 1)}, {"threads", std::move(list)}});
        }
    }

    // Files.
    if (cfg_.files) {
        nlohmann::json list = nlohmann::json::array();
        std::uint64_t total = 0;
        for (int i = 0; i < kCategories; ++i) {
            const Category& c = categories_[i];
            total += c.readBytes + c.writeBytes;
            if (c.readBytes || c.writeBytes)
                list.push_back({{"category", kCategoryNames[i]}, {"read_bytes", c.readBytes}, {"write_bytes", c.writeBytes}, {"reads", c.reads}});
        }
        if (total > 0) out.emplace_back("file_io", nlohmann::json{{"categories", std::move(list)}, {"unbuffered_share", share(unbufferedBytes_, total)}});
    }

    out.emplace_back("gpu_paging", nlohmann::json{{"status", "unsupported"},
                                                  {"reason", "the graphics kernel's paging events have not been probed on this PC"}});
    return out;
}

}  // namespace ludoris::capture::etw
