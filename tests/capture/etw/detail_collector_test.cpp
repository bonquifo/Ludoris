// What the detailed trace learns besides timing, replayed from hand-built events. Everything here is synthetic.
#include "../../../src/capture/etw/detail_collector.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <string>

namespace ludoris::capture::etw {
namespace {

constexpr std::uint32_t kPid = 100;
constexpr std::int64_t kSecond = 1'000'000'000;

DetailConfig config() {
    DetailConfig c;
    c.targetPid = kPid;
    c.gameExecutable = L"D:\\Games\\Sample\\sample.exe";
    c.cpuGroups = {0, 0, 1, 1};
    c.imageOrigin = c.fileOrigin = EtwOrigin::Kernel;
    c.images = c.allocations = c.files = c.scheduler = c.sampling = true;
    return c;
}

EtwEvent event(EtwEventKind kind, std::int64_t ns, std::uint32_t pid = kPid, std::uint32_t tid = 0) {
    EtwEvent e;
    e.kind = kind;
    e.origin = EtwOrigin::Kernel;
    e.timestampNs = ns;
    e.pid = pid;
    e.tid = tid;
    return e;
}
EtwEvent image(std::uint64_t base, std::uint64_t size, const wchar_t* path, std::int64_t ns = 0, std::uint32_t pid = kPid) {
    auto e = event(EtwEventKind::ImageLoad, ns, pid);
    e.address = base;
    e.bytes = size;
    e.name = path;
    return e;
}

std::vector<nlohmann::json> factsOf(const DetailFacts& facts, const std::string& kind) {
    std::vector<nlohmann::json> out;
    for (const auto& [k, v] : facts)
        if (k == kind) out.push_back(v);
    return out;
}

TEST(DetailCollector, LibrariesAreNamedAndGivenARoleWithoutTheirPaths) {
    DetailCollector c(config());
    c.ingest(image(0x10000000, 0x1000, L"\\Device\\HarddiskVolume3\\Games\\Sample\\sample.exe"));
    c.ingest(image(0x20000000, 0x1000, L"\\Device\\HarddiskVolume3\\Windows\\System32\\d3d11.dll"));
    c.ingest(image(0x30000000, 0x1000, L"\\Device\\HarddiskVolume3\\Program Files\\Vendor\\GameOverlayRenderer64.dll", 3 * kSecond));
    c.ingest(image(0x40000000, 0x1000, L"\\Device\\HarddiskVolume3\\Games\\Sample\\private.dll"));
    c.ingest(image(0x50000000, 0x1000, L"\\Device\\HarddiskVolume3\\Other\\another.dll", 0, 999));    // another process
    c.finish(10 * kSecond);
    const auto facts = c.facts(10 * kSecond, {});

    const auto summary = factsOf(facts, "modules_summary").at(0);
    EXPECT_EQ(summary["status"], "ok");
    EXPECT_EQ(summary["loaded"], 4);
    std::map<std::string, std::string> roles;
    for (const auto& m : factsOf(facts, "module")) {
        roles[m["name"]] = m["role"];
        EXPECT_EQ(m.dump().find("Games"), std::string::npos) << "no path is kept";
    }
    EXPECT_EQ(roles["sample.exe"], "game");
    EXPECT_EQ(roles["d3d11.dll"], "graphics_runtime");
    EXPECT_EQ(roles["gameoverlayrenderer64.dll"], "overlay");
    EXPECT_EQ(roles["private.dll"], "game_library");
    EXPECT_EQ(roles.count("another.dll"), 0u);
}

TEST(DetailCollector, WithoutTheGamesOwnImageTheListIsPartial) {
    DetailCollector c(config());
    c.ingest(image(0x20000000, 0x1000, L"C:\\Windows\\System32\\dxgi.dll", 2 * kSecond));
    c.finish(3 * kSecond);
    EXPECT_EQ(factsOf(c.facts(3 * kSecond, {}), "modules_summary").at(0)["status"], "partial");
}

TEST(DetailCollector, SamplesGoToTheLibraryHoldingTheAddressAlsoAfterAReload) {
    DetailCollector c(config());
    c.seedThreads({7});
    c.ingest(image(0x10000000, 0x10000, L"D:\\Games\\Sample\\sample.exe"));
    c.ingest(image(0x20000000, 0x1000, L"D:\\Games\\Sample\\a.dll"));
    auto unload = event(EtwEventKind::ImageUnload, kSecond);
    unload.address = 0x20000000;
    c.ingest(unload);
    c.ingest(image(0x60000000, 0x1000, L"D:\\Games\\Sample\\a.dll", 2 * kSecond));      // the same library, elsewhere
    const auto sample = [&](std::uint64_t address, std::uint32_t tid) {
        auto e = event(EtwEventKind::CpuSample, 3 * kSecond, 0, tid);
        e.address = address;
        c.ingest(e);
    };
    sample(0x10000100, 7);
    sample(0x10000200, 7);
    sample(0x60000010, 7);
    sample(0xFFFFF80000000000ull, 7);
    sample(0x123, 7);
    sample(0x10000100, 8);                                                               // not the game's thread
    c.finish(4 * kSecond);
    const auto facts = c.facts(4 * kSecond, [] {
        return std::vector<inspection::PeFunctionRange>{{0x100, 0x180, 0x100}, {0x200, 0x280, 0x200}};
    });
    const auto samples = factsOf(facts, "cpu_samples").at(0);
    EXPECT_EQ(samples["total"], 5);
    EXPECT_EQ(samples["game_share"], 0.4);
    std::map<std::string, double> roles;
    for (const auto& r : samples["roles"]) roles[r["role"]] = r["share"];
    EXPECT_EQ(roles["game"], 0.4);
    EXPECT_EQ(roles["kernel"], 0.2);
    EXPECT_EQ(roles["unresolved"], 0.2);
    EXPECT_EQ(samples["functions"].size(), 2u);
}

TEST(DetailCollector, MemoryRequestsAreCountedBinnedAndSized) {
    DetailCollector c(config());
    const auto alloc = [&](std::uint32_t flags, std::uint64_t bytes, std::int64_t ns, std::uint32_t pid = kPid) {
        auto e = event(EtwEventKind::VirtualAlloc, ns, pid, 7);
        e.flags = flags;
        e.bytes = bytes;
        c.ingest(e);
    };
    alloc(0x2000, 1 << 20, 5'000'000);
    alloc(0x1000, 4096, 6'000'000);
    alloc(0x8000, 1 << 20, 7'000'000);
    alloc(0x1000, 4096, 8'000'000, 999);                                                 // another process
    const auto rows = c.finish(2 * kSecond);
    const auto commit = std::find_if(rows.begin(), rows.end(), [](const EtwRow& r) { return r.metricId == metric::kProcessAllocCommitBytes; });
    ASSERT_NE(commit, rows.end());
    EXPECT_EQ(commit->value, 4096.0);
    EXPECT_EQ(commit->entityId, "pid:100");
    const auto fact = factsOf(c.facts(2 * kSecond, {}), "alloc").at(0);
    EXPECT_EQ(fact["commit_per_s"], 0.5);
    EXPECT_EQ(fact["release_per_s"], 0.5);
    EXPECT_EQ(fact["distinct_threads"], 1);
    EXPECT_EQ(fact["sizes"].size(), 2u);
}

TEST(DetailCollector, WakeUpsAndCoreGroupMovesFollowThreadsNotReusedIds) {
    DetailCollector c(config());
    auto main = event(EtwEventKind::ThreadStart, 0, kPid, 1);
    main.name = L"main";
    c.ingest(main);
    auto worker = event(EtwEventKind::ThreadStart, 0, kPid, 2);
    worker.name = L"worker";
    c.ingest(worker);
    auto ready = event(EtwEventKind::ReadyThread, 1'000'000, 0, 2);
    ready.tid2 = 1;
    c.ingest(ready);
    auto in = event(EtwEventKind::ContextSwitch, 2'000'000, 0, 2);
    in.cpu = 0;
    c.ingest(in);
    auto out = event(EtwEventKind::ContextSwitch, 4'000'000, 0, 0);
    out.cpu = 0;
    out.tid2 = 2;
    c.ingest(out);
    auto other = event(EtwEventKind::ContextSwitch, 5'000'000, 0, 2);
    other.cpu = 2;                                                                       // the other cache group
    c.ingest(other);
    c.ingest(event(EtwEventKind::ThreadEnd, 7'000'000, kPid, 2));
    c.ingest(event(EtwEventKind::ThreadStart, 8'000'000, kPid, 2));                      // the id is given out again
    c.finish(kSecond);
    const auto facts = c.facts(kSecond, {});
    const auto pairs = factsOf(facts, "wake_pairs").at(0)["pairs"];
    ASSERT_EQ(pairs.size(), 1u);
    EXPECT_EQ(pairs[0]["from"], "main");
    EXPECT_EQ(pairs[0]["to"], "worker");
    EXPECT_EQ(pairs[0]["share"], 1.0);
    const auto threads = factsOf(facts, "etw_threads").at(0);
    EXPECT_EQ(threads["core_groups"], 2);
    ASSERT_EQ(threads["threads"].size(), 1u);
    EXPECT_EQ(threads["threads"][0]["moves"], 1);
    EXPECT_EQ(threads["threads"][0]["cpu_ms"], 4.0);
}

TEST(DetailCollector, FilesAreReducedToKindsOfPlace) {
    DetailCollector c(config());
    const auto open = [&](std::uint64_t object, const wchar_t* path) {
        auto e = event(EtwEventKind::FileCreate, 1'000'000, kPid, 1);
        e.fileObject = object;
        e.name = path;
        c.ingest(e);
    };
    const auto io = [&](std::uint64_t object, bool write, std::uint64_t bytes) {
        auto e = event(EtwEventKind::FileIo, 2'000'000, kPid, 1);
        e.fileObject = object;
        e.write = write;
        e.bytes = bytes;
        c.ingest(e);
    };
    open(1, L"D:\\Games\\Sample\\data\\pack.bin");
    open(2, L"C:\\Users\\someone\\AppData\\Local\\NVIDIA\\DXCache\\x.nvph");
    io(1, false, 1000);
    io(2, true, 500);
    io(3, false, 1);                                                                     // never seen being opened
    const auto rows = c.finish(kSecond);
    EXPECT_TRUE(std::any_of(rows.begin(), rows.end(), [](const EtwRow& r) {
        return r.metricId == metric::kProcessShaderCacheWriteBytes && r.value == 500.0;
    }));
    const auto fact = factsOf(c.facts(kSecond, {}), "file_io").at(0);
    std::map<std::string, nlohmann::json> byCategory;
    for (const auto& cat : fact["categories"]) byCategory[cat["category"]] = cat;
    EXPECT_EQ(byCategory["game"]["read_bytes"], 1000);
    EXPECT_EQ(byCategory["shader_cache"]["write_bytes"], 500);
    EXPECT_EQ(byCategory["unknown"]["read_bytes"], 1);
    EXPECT_EQ(fact.dump().find("someone"), std::string::npos);
}

TEST(DetailCollector, TablesAreBoundedAndEveryFactStaysSmall) {
    auto cfg = config();
    cfg.maxModules = 600;
    cfg.maxThreads = 100;
    DetailCollector c(cfg);
    for (int i = 0; i < 2000; ++i)
        c.ingest(image(0x100000000ull + 0x10000ull * static_cast<std::uint64_t>(i), 0x1000,
                       (L"C:\\Other\\library_with_a_rather_long_name_" + std::to_wstring(i) + L".dll").c_str()));
    for (std::uint32_t t = 1; t <= 500; ++t) {
        auto e = event(EtwEventKind::ThreadStart, 0, kPid, t);
        e.name = std::wstring(200, L'n');
        c.ingest(e);
        auto s = event(EtwEventKind::ContextSwitch, t * 1000, 0, t);
        c.ingest(s);
    }
    c.finish(kSecond);
    const auto facts = c.facts(kSecond, {});
    EXPECT_LE(factsOf(facts, "module").size(), 400u);
    EXPECT_EQ(factsOf(facts, "modules_summary").at(0)["loaded"], 600);
    for (const auto& [kind, value] : facts) EXPECT_LT(value.dump().size(), 4096u) << kind;
}

}  // namespace
}  // namespace ludoris::capture::etw
