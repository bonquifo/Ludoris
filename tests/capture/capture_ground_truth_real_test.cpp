// Real end-to-end regression test (capture_real label): CaptureService with the system deps captures the self-owned
// ludoris-test-renderer.exe through PresentMon and the stored frames are compared with the renderer's own ground-truth CSV
// (QPC ticks taken right before and after each Present call). Nothing but the renderer is ever launched; the renderer is
// owned by a kill-on-close job object. All data goes to a temp data root, never to %LOCALAPPDATA%.
//
// Skips with a message when the token cannot start the real trace (same probe the PresentMon rights tests use) or when no
// NVIDIA adapter is mapped to NVML.
#include "../../src/capture/capture_service.h"
#include "../../src/capture/default_deps.h"
#include "../../src/capture/presentmon/etw_control.h"
#include "../../src/capture/presentmon/presentmon_probe.h"
#include "../../src/platform/file_identity.h"
#include "../../src/platform/text.h"
#include "../renderer/tests/renderer_process.h"
#include "../support/temp_dir.h"
#include "presentmon/presentmon_test_support.h"

#include <gtest/gtest.h>

#include <tlhelp32.h>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cwctype>
#include <fstream>
#include <iostream>
#include <map>
#include <set>
#include <sstream>

namespace {

using namespace ludoris;
using namespace ludoris::capture;
using namespace ludoris::storage;

constexpr double kMatchToleranceMs = 0.5;     // every stored present must start within this of a ground-truth present
constexpr double kStallToleranceMs = 2.0;     // an injected stall's stored duration versus ground truth
constexpr double kMedianTolerance = 0.005;    // 0.5 %
constexpr double kFpsTolerance = 0.01;        // 1 %

struct TruthFrame {
    std::int64_t frame = 0;
    std::int64_t before = 0;
    std::int64_t after = 0;
    double cpuWorkMs = 0;
    std::string phase;
    std::string marker;
};

struct StoredFrame {
    std::int64_t qpc = 0;
    double ms = 0;
};

std::vector<std::string> splitCommas(const std::string& line) {
    std::vector<std::string> cells;
    std::size_t start = 0;
    for (;;) {
        const auto comma = line.find(',', start);
        if (comma == std::string::npos) {
            cells.push_back(line.substr(start));
            break;
        }
        cells.push_back(line.substr(start, comma - start));
        start = comma + 1;
    }
    return cells;
}

bool parseInt64(const std::string& s, std::int64_t& out) {
    const auto r = std::from_chars(s.data(), s.data() + s.size(), out);
    return r.ec == std::errc{} && r.ptr == s.data() + s.size();
}

// Reads the renderer's ground-truth CSV (frame,qpc_before_present,qpc_after_present,cpu_work_ms,phase,marker). Returns false and
// fills `error` on any malformed line, so a broken file can never be mistaken for an empty one.
bool readTruthCsv(const std::filesystem::path& path, std::vector<TruthFrame>& out, std::string& error) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        error = "cannot open " + pathToUtf8(path);
        return false;
    }
    std::string line;
    if (!std::getline(in, line)) {
        error = "empty file";
        return false;
    }
    while (!line.empty() && (line.back() == '\r' || line.back() == '\n')) line.pop_back();
    if (line != "frame,qpc_before_present,qpc_after_present,cpu_work_ms,phase,marker") {
        error = "unexpected header: " + line;
        return false;
    }
    std::size_t lineNo = 1;
    while (std::getline(in, line)) {
        ++lineNo;
        while (!line.empty() && (line.back() == '\r' || line.back() == '\n')) line.pop_back();
        if (line.empty()) continue;
        const auto cells = splitCommas(line);
        TruthFrame f;
        if (cells.size() != 6 || !parseInt64(cells[0], f.frame) || !parseInt64(cells[1], f.before) || !parseInt64(cells[2], f.after)) {
            error = "malformed line " + std::to_string(lineNo) + ": " + line;
            return false;
        }
        f.cpuWorkMs = std::strtod(cells[3].c_str(), nullptr);
        f.phase = cells[4];
        f.marker = cells[5];
        out.push_back(std::move(f));
    }
    return true;
}

// The hitch length in ms announced by a ground-truth marker ("hitch:<ms>"), or 0 when the frame has none.
double hitchMsOf(const std::string& marker) {
    std::size_t pos = 0;
    while (pos < marker.size()) {
        auto end = marker.find(';', pos);
        if (end == std::string::npos) end = marker.size();
        const std::string part = marker.substr(pos, end - pos);
        if (part.rfind("hitch:", 0) == 0) return std::strtod(part.c_str() + 6, nullptr);
        pos = end + 1;
    }
    return 0;
}

double medianOf(std::vector<double> v) {
    if (v.empty()) return 0;
    std::sort(v.begin(), v.end());
    const std::size_t n = v.size();
    return n % 2 ? v[n / 2] : 0.5 * (v[n / 2 - 1] + v[n / 2]);
}

double ticksToMs(std::int64_t ticks, std::int64_t freq) { return static_cast<double>(ticks) * 1000.0 / static_cast<double>(freq); }

// Frames of one stream domain of a session, in stored order (by seq).
std::vector<StoredFrame> storedFrames(Connection& db, const SessionId& id, const char* domain, int* streamCount = nullptr) {
    std::vector<StoredFrame> out;
    if (streamCount) {
        auto st = db.prepare("SELECT COUNT(*) FROM session_streams WHERE session_id = ? AND domain = ?;");
        if (st) {
            st.value().bind(1, id.toString()).bind(2, std::string(domain));
            auto step = st.value().step();
            if (step && step.value()) *streamCount = static_cast<int>(st.value().i64(0));
        }
    }
    auto st = db.prepare("SELECT f.qpc_ticks, f.duration_ms FROM frame_intervals f JOIN session_streams s ON s.sid = f.stream_sid "
                         "WHERE s.session_id = ? AND s.domain = ? ORDER BY f.stream_sid, f.seq;");
    if (!st) {
        ADD_FAILURE() << "frame query failed: " << st.error().technicalDetail;
        return out;
    }
    st.value().bind(1, id.toString()).bind(2, std::string(domain));
    for (;;) {
        auto step = st.value().step();
        if (!step || !step.value()) break;
        StoredFrame f;
        f.qpc = st.value().isNull(0) ? 0 : st.value().i64(0);
        f.ms = st.value().f64(1);
        out.push_back(f);
    }
    return out;
}

// Running (not merely lingering) PresentMon processes started by this test process.
std::vector<DWORD> ownedPresentMonProcesses() {
    std::vector<DWORD> found;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return found;
    PROCESSENTRY32W e{};
    e.dwSize = sizeof(e);
    for (BOOL ok = Process32FirstW(snap, &e); ok; ok = Process32NextW(snap, &e)) {
        if (e.th32ParentProcessID != GetCurrentProcessId()) continue;
        std::wstring name = e.szExeFile;
        std::transform(name.begin(), name.end(), name.begin(), [](wchar_t c) { return static_cast<wchar_t>(std::towlower(c)); });
        if (name.rfind(L"presentmon", 0) != 0) continue;
        HANDLE h = OpenProcess(SYNCHRONIZE, FALSE, e.th32ProcessID);
        if (!h) continue;
        if (WaitForSingleObject(h, 0) == WAIT_TIMEOUT) found.push_back(e.th32ProcessID);
        CloseHandle(h);
    }
    CloseHandle(snap);
    return found;
}

}  // namespace

TEST(CaptureGroundTruthRealTest, StoredFramesMatchTheRenderersOwnGroundTruth) {
    const auto environment = ludoris::capture::testing::pinnedPresentMonConfig();
    ASSERT_FALSE(environment.presentMonPath.empty()) << "the pinned PresentMon binary was not found";
    ASSERT_TRUE(presentmon::verifyPresentMonBinary(environment).ok());
    const auto probe = presentmon::probePresentMon(environment);
    if (!probe.canStartSession) GTEST_SKIP() << "frames.presentmon is " << toString(probe.status) << ": " << probe.canStartReason;

    auto hardware = std::make_shared<inventory::HardwareService>(inventory::HardwareService::makeSystemProviders(environment));
    auto adapters = hardware->listAdapters();
    ASSERT_TRUE(adapters.ok()) << adapters.error().technicalDetail;
    std::optional<GpuInfo> nvidia;
    for (const auto& g : adapters.value())
        if (g.isNvidia && !g.isSoftware && g.nvmlIndex.has_value()) {
            nvidia = g;
            break;
        }
    if (!nvidia) GTEST_SKIP() << "no NVIDIA adapter mapped to NVML on this machine";

    const auto rendererExe = ::ludoris::testing::rendererExePath();
    ASSERT_TRUE(std::filesystem::exists(rendererExe)) << "build the ludoris-test-renderer target first: " << pathToUtf8(rendererExe);

    ::ludoris::testing::TempDir dir("gtruth");
    const auto truthCsv = dir.path() / L"ground-truth.csv";
    auto opened = Store::open(dir.path() / "data");
    ASSERT_TRUE(opened.ok()) << opened.error().technicalDetail;
    std::unique_ptr<Store> store = std::move(opened).value();

    // Register the renderer as the "game" (its program file identity is what the capture verifies on attach).
    GameId game;
    {
        GameRow r;
        r.profile.id = game = newId<GameTag>();
        r.profile.displayName = "Ground truth renderer";
        r.profile.selectedPath = pathToUtf8(rendererExe);
        auto identity = queryFileIdentity(rendererExe);
        ASSERT_TRUE(identity.ok());
        r.profile.selectedFileId = identity.value().idString();
        r.profile.rememberPath = true;
        r.profile.availability = Availability::Available;
        r.profile.createdUtc = r.profile.updatedUtc = UtcMicros(1);
        r.pathIdentity = sha256Hex(r.profile.id.toString()).value();
        auto g = store->lock();
        ASSERT_TRUE(games::insert(g.db(), r).ok());
    }

    // The renderer is capped at 60 fps and injects three stalls at absolute times after its start; the capture window (about 12 s
    // after arming) is not known in advance, so the assertions use every stall that lies fully inside the stored window.
    ::ludoris::testing::RendererProcess renderer;   // kill-on-close job: the renderer can never outlive this test
    std::string startError;
    ASSERT_TRUE(renderer.start({"--duration-s", "60", "--cap-fps", "60", "--gpu-load", "20000", "--adapter-vendor", "nvidia", "--hitch",
                                "8:100,12:250,16:400", "--ground-truth", pathToUtf8(truthCsv)},
                               &startError))
        << startError;
    const auto startup = renderer.waitStartupJson();
    ASSERT_TRUE(startup.has_value()) << "the renderer printed no startup line; stderr: " << renderer.stderrText();
    const std::int64_t freq = ::ludoris::testing::qpcFreqTicks();
    ASSERT_GT(freq, 0);
    ASSERT_EQ((*startup)["qpcFrequency"].get<std::int64_t>(), freq);
    const std::int64_t rendererStartQpc = (*startup)["startQpc"].get<std::int64_t>();

    SystemDepsOptions depsOptions;
    depsOptions.environment = environment;
    depsOptions.detailedTraceProviders = false;
    CaptureService svc(makeSystemCaptureDeps(*store, hardware, depsOptions));

    CaptureRequest request;
    request.gameId = game;
    request.adapterId = nvidia->adapterKey;
    request.attachPid = renderer.pid();
    request.armTimeoutSeconds = 30;
    request.recordLimitSeconds = 12;
    request.scopes.hardwareCounters = false;   // only the frame provider is under test
    request.retainRaw = true;                  // PresentMon's own rows, kept beside the build when this test fails
    const auto armStart = std::chrono::steady_clock::now();
    auto armed = svc.arm(request);
    ASSERT_TRUE(armed.ok()) << armed.error().userMessage << " | " << armed.error().technicalDetail;
    const SessionId sessionId = armed.value();
    auto waited = svc.wait();
    const double captureSeconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - armStart).count();
    ASSERT_TRUE(waited.ok()) << waited.error().userMessage << " | " << waited.error().technicalDetail;
    const CaptureOutcome outcome = std::move(waited).value();

    // Close the renderer the polite way so that it flushes its ground-truth file; the job object is the backstop.
    ASSERT_TRUE(renderer.postToWindow(WM_CLOSE, 0)) << "the renderer window was not found";
    const auto exited = renderer.waitExit(std::chrono::seconds(15));
    ASSERT_TRUE(exited.has_value()) << "the renderer did not exit after WM_CLOSE; the job object kills it";
    EXPECT_EQ(*exited, 0u);

    // ---- (1) the session itself ----
    ASSERT_EQ(outcome.state, CaptureState::Completed) << (outcome.error ? outcome.error->technicalDetail : std::string());
    EXPECT_EQ(outcome.stopReason, StopReason::RecordLimit);
    EXPECT_EQ(outcome.completeness, "complete");
    ASSERT_TRUE(outcome.finalize.has_value());
    EXPECT_TRUE(outcome.finalize->stagingRemoved);
    EXPECT_EQ(outcome.finalize->completeness, "complete");

    std::vector<TruthFrame> truth;
    std::string truthError;
    ASSERT_TRUE(readTruthCsv(truthCsv, truth, truthError)) << truthError;
    ASSERT_GT(truth.size(), 600u) << "the renderer logged too few frames for a 12 s capture at 60 fps";
    for (std::size_t i = 1; i < truth.size(); ++i) ASSERT_GT(truth[i].before, truth[i - 1].before) << "ground truth is not strictly increasing at row " << i;

    std::vector<StoredFrame> present, appFrame, displayed;
    int presentStreams = 0;
    std::set<std::string> kinds;
    std::int64_t presentsShown = 0, presentsDropped = 0;
    nlohmann::json stopEvent;
    {
        auto g = store->lock();
        auto row = sessions::get(g.db(), sessionId);
        ASSERT_TRUE(row.ok());
        EXPECT_EQ(row.value().state, CaptureState::Completed);
        EXPECT_EQ(row.value().completeness, "complete");
        present = storedFrames(g.db(), sessionId, "app_present", &presentStreams);
        appFrame = storedFrames(g.db(), sessionId, "app_frame");
        displayed = storedFrames(g.db(), sessionId, "displayed");
        {
            auto outcomes = g.db().prepare("SELECT SUM(f.display_result = 'displayed'), SUM(f.display_result = 'dropped') FROM frame_intervals f "
                                           "JOIN session_streams s ON s.sid = f.stream_sid WHERE s.session_id = ? AND s.domain = 'app_present';");
            ASSERT_TRUE(outcomes.ok());
            outcomes.value().bind(1, sessionId.toString());
            auto step = outcomes.value().step();
            ASSERT_TRUE(step.ok() && step.value());
            presentsShown = outcomes.value().i64(0);
            presentsDropped = outcomes.value().i64(1);
        }

        auto st = g.db().prepare("SELECT kind, value_json FROM events WHERE session_id = ? AND kind = 'provider_stopped' ORDER BY start_ns;");
        ASSERT_TRUE(st.ok());
        st.value().bind(1, sessionId.toString());
        for (;;) {
            auto step = st.value().step();
            if (!step || !step.value()) break;
            auto j = nlohmann::json::parse(st.value().text(1), nullptr, false);
            if (j.is_object() && j.contains("shutdown_latency_ms")) stopEvent = j;
        }
    }
    ASSERT_EQ(presentStreams, 1) << "one swap chain is expected";
    ASSERT_GT(present.size(), 500u);
    for (const auto& f : present) ASSERT_GT(f.qpc, 0) << "a stored present has no QPC time";

    // ---- (2) frame count inside the stored window ----
    std::sort(present.begin(), present.end(), [](const StoredFrame& a, const StoredFrame& b) { return a.qpc < b.qpc; });
    const std::int64_t tolTicks = static_cast<std::int64_t>(kMatchToleranceMs * static_cast<double>(freq) / 1000.0);
    const std::int64_t firstQpc = present.front().qpc, lastQpc = present.back().qpc;
    std::size_t lo = truth.size(), hi = 0;   // truth indices inside [first, last] (widened by the match tolerance for the clock jitter)
    for (std::size_t i = 0; i < truth.size(); ++i) {
        if (truth[i].before >= firstQpc - tolTicks && truth[i].before <= lastQpc + tolTicks) {
            lo = std::min(lo, i);
            hi = std::max(hi, i);
        }
    }
    ASSERT_LE(lo, hi) << "no ground-truth frame lies inside the stored window";
    const std::int64_t truthInWindow = static_cast<std::int64_t>(hi - lo + 1);
    EXPECT_NEAR(static_cast<double>(present.size()), static_cast<double>(truthInWindow), 2.0)
        << "stored app_present frames versus ground-truth frames inside the stored window";

    // ---- (3) every stored present matches a ground-truth present ----
    std::vector<std::size_t> matched(present.size(), truth.size());
    std::vector<double> diffsUs;
    std::set<std::size_t> used;
    double worstMs = 0;
    for (std::size_t k = 0; k < present.size(); ++k) {
        const auto it = std::lower_bound(truth.begin(), truth.end(), present[k].qpc, [](const TruthFrame& t, std::int64_t q) { return t.before < q; });
        std::size_t best = truth.size();
        std::int64_t bestDiff = 0;
        for (auto cand : {it == truth.begin() ? truth.end() : it - 1, it}) {
            if (cand == truth.end()) continue;
            const std::int64_t d = std::llabs(cand->before - present[k].qpc);
            if (best == truth.size() || d < bestDiff) {
                best = static_cast<std::size_t>(cand - truth.begin());
                bestDiff = d;
            }
        }
        ASSERT_LT(best, truth.size());
        const double diffMs = ticksToMs(bestDiff, freq);
        worstMs = std::max(worstMs, diffMs);
        diffsUs.push_back(diffMs * 1000.0);
        EXPECT_LE(diffMs, kMatchToleranceMs) << "stored present " << k << " (qpc " << present[k].qpc << ") has no ground-truth present within "
                                              << kMatchToleranceMs << " ms; nearest is " << diffMs << " ms away";
        EXPECT_TRUE(used.insert(best).second) << "two stored presents matched ground-truth frame " << truth[best].frame;
        matched[k] = best;
    }

    // ---- (4) median frame time and average FPS ----
    // Stored interval k (k >= 1) ends at stored present k; the ground-truth interval of the same frame ends at the same present
    // and starts at the previous ground-truth present. The first stored frame's interval began before the capture started.
    std::vector<double> storedMs, truthMs;
    double storedSum = 0, truthSum = 0;
    for (std::size_t k = 1; k < present.size(); ++k) {
        if (matched[k] >= truth.size() || matched[k] == 0) continue;
        storedMs.push_back(present[k].ms);
        truthMs.push_back(ticksToMs(truth[matched[k]].before - truth[matched[k] - 1].before, freq));
        storedSum += storedMs.back();
        truthSum += truthMs.back();
    }
    ASSERT_GT(storedMs.size(), 500u);
    const double storedMedian = medianOf(storedMs), truthMedian = medianOf(truthMs);
    const double storedFps = 1000.0 * static_cast<double>(storedMs.size()) / storedSum;
    const double truthFps = 1000.0 * static_cast<double>(truthMs.size()) / truthSum;
    EXPECT_NEAR(storedMedian, truthMedian, truthMedian * kMedianTolerance) << "median frame time (ms), stored vs ground truth";
    EXPECT_NEAR(storedFps, truthFps, truthFps * kFpsTolerance) << "average FPS, stored vs ground truth";
    EXPECT_NEAR(truthMedian, 1000.0 / 60.0, 1.0) << "the renderer should run at its 60 fps cap";

    // ---- (5) injected stalls ----
    int stallsChecked = 0;
    for (std::size_t k = 1; k < present.size(); ++k) {
        const std::size_t t = matched[k];
        if (t >= truth.size() || t == 0) continue;
        const double hitch = hitchMsOf(truth[t].marker);
        if (hitch <= 0) continue;
        const double truthInterval = ticksToMs(truth[t].before - truth[t - 1].before, freq);
        EXPECT_GE(truthInterval, hitch - 1.0) << "the ground-truth interval must contain the injected hitch";
        EXPECT_NEAR(present[k].ms, truthInterval, kStallToleranceMs) << "stored duration of the " << hitch << " ms stall (ground truth " << truthInterval << " ms)";
        std::cout << "[  STALL  ] injected " << hitch << " ms: stored " << present[k].ms << " ms, ground truth " << truthInterval << " ms\n";
        ++stallsChecked;
    }
    EXPECT_GE(stallsChecked, 1) << "no injected stall fell inside the stored window";

    // ---- (6) other frame domains ----
    EXPECT_EQ(appFrame.size(), present.size()) << "app_frame count versus app_present count";
    // The displayed domain holds what reached the screen. Windows does not show every present of a window that is covered or
    // on a display that is off, so the invariant is against the presents reported as shown, not against all presents.
    EXPECT_NEAR(static_cast<double>(displayed.size()), static_cast<double>(presentsShown), 5.0) << "displayed rows versus presents reported as shown";
    EXPECT_NEAR(static_cast<double>(presentsShown + presentsDropped), static_cast<double>(present.size()), 5.0) << "every present has a display outcome";
    std::cout << "[  RESULT ] presents shown " << presentsShown << ", not shown " << presentsDropped << " of " << present.size() << "\n";

    // ---- (7) the stop ----
    ASSERT_TRUE(stopEvent.is_object()) << "no provider_stopped event with a shutdown latency was stored";
    EXPECT_EQ(stopEvent.value("kind", std::string()), "graceful");
    ASSERT_TRUE(stopEvent["shutdown_latency_ms"].is_number());
    EXPECT_LT(stopEvent["shutdown_latency_ms"].get<double>(), 2000.0);

    // ---- (8) nothing left behind ----
    const auto leftSessions = presentmon::listEtwSessions("Ludoris-PM-");
    ASSERT_TRUE(leftSessions.ok());
    EXPECT_TRUE(leftSessions.value().empty()) << "a Ludoris-PM ETW session is still running: " << (leftSessions.value().empty() ? "" : leftSessions.value().front());
    EXPECT_TRUE(ownedPresentMonProcesses().empty()) << "a PresentMon process started by this test is still running";
    EXPECT_FALSE(std::filesystem::exists(store->root().dir(Dir::SessionsStaging) / sessionId.toString())) << "the staging directory was not removed";

    std::sort(diffsUs.begin(), diffsUs.end());
    std::cout << "[  RESULT ] capture wall time " << captureSeconds << " s; stored app_present=" << present.size() << " app_frame=" << appFrame.size()
              << " displayed=" << displayed.size() << "; ground truth in window=" << truthInWindow << " of " << truth.size() << "\n"
              << "[  RESULT ] present-start match: median " << medianOf(diffsUs) << " us, worst " << worstMs * 1000.0 << " us\n"
              << "[  RESULT ] median frame time stored " << storedMedian << " ms vs truth " << truthMedian << " ms; fps stored " << storedFps
              << " vs truth " << truthFps << "; stalls checked " << stallsChecked << "; window " << ticksToMs(firstQpc - rendererStartQpc, freq) / 1000.0
              << " s .. " << ticksToMs(lastQpc - rendererStartQpc, freq) / 1000.0 << " s after renderer start\n"
              << "[  RESULT ] provider_stopped: " << stopEvent.dump() << "\n";

    if (::testing::Test::HasFailure()) {   // the temporary folder goes away with the test, so the evidence is copied out
        const auto kept = std::filesystem::current_path() / ("ground-truth-failure-" + sessionId.toString());
        std::error_code ignored;
        std::filesystem::create_directories(kept, ignored);
        std::filesystem::copy(truthCsv, kept, ignored);
        std::filesystem::copy(store->root().dir(Dir::SessionsCommitted) / sessionId.toString(), kept,
                              std::filesystem::copy_options::recursive, ignored);
        std::cout << "[  RESULT ] raw PresentMon rows and ground truth kept in " << pathToUtf8(kept) << "\n";
    }
}
