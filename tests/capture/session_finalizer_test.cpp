#include "../../src/capture/capture_spool.h"
#include "../../src/capture/session_finalizer.h"
#include "../../src/platform/qpc.h"
#include "../support/temp_dir.h"

#include <gtest/gtest.h>

#include <fstream>

using namespace ludoris;
using namespace ludoris::capture;
using namespace ludoris::storage;
using ludoris::testing::TempDir;

namespace {

struct Env {
    TempDir dir{"fin"};
    std::unique_ptr<Store> store;
    GameId game;
    Env() {
        auto s = Store::open(dir.path() / "data");
        EXPECT_TRUE(s.ok());
        store = std::move(s).value();
        GameRow r;
        r.profile.id = game = newId<GameTag>();
        r.profile.displayName = "G";
        r.profile.availability = Availability::PathNotSaved;
        r.profile.createdUtc = r.profile.updatedUtc = UtcMicros(1);
        r.pathIdentity = sha256Hex(r.profile.id.toString()).value();
        auto g = store->lock();
        EXPECT_TRUE(games::insert(g.db(), r).ok());
    }
    SessionId addSession(CaptureState st, std::optional<std::int64_t> pid = std::nullopt, std::optional<std::int64_t> created = std::nullopt) {
        SessionRow s;
        s.id = newId<SessionTag>();
        s.gameId = game;
        s.state = st;
        s.ownerPid = pid;
        s.ownerCreationFiletime = created;
        s.createdUtc = s.updatedUtc = UtcMicros(10);
        auto g = store->lock();
        EXPECT_TRUE(sessions::insert(g.db(), s).ok());
        return s.id;
    }
    std::filesystem::path staging(const SessionId& id) {
        auto p = store->root().dir(Dir::SessionsStaging) / id.toString();
        std::filesystem::create_directories(p);
        return p;
    }
    // Spools a small session into the staging dir and closes it.
    void spoolSession(const SessionId& id, int frames, int sensorSeconds) {
        auto sp = CaptureSpool::create(staging(id), id, {}, nullptr);
        ASSERT_TRUE(sp);
        for (int i = 0; i < frames; ++i) {
            FrameSample f;
            f.session = id;
            f.process.pid = 77;
            f.process.creationFiletime = 99;
            f.swapchainKey = "0x1";
            f.providerSequence = static_cast<std::uint64_t>(i);
            f.elapsed = ElapsedNs{i * 16'666'667LL};
            f.qpcTicks = i;
            f.duration = Milliseconds{16.667};
            f.domain = FrameDomain::AppFrame;
            f.frameType = FrameType::Application;
            f.displayOutcome = DisplayOutcome::Displayed;
            if (i % 2 == 0) f.cpuBusyMs = 4.0;
            sp.value()->onFrame(std::move(f));
        }
        for (int i = 0; i < sensorSeconds; ++i) {
            SensorSample s;
            s.session = id;
            s.intervalStart = ElapsedNs{i * 1'000'000'000LL};
            s.intervalEnd = ElapsedNs{(i + 1) * 1'000'000'000LL};
            s.source = "win32";
            s.scope = MetricScope::Process;
            s.metricId = "cpu.process";
            s.entityId = "77";
            s.unit = "cores";
            s.status = i == 1 ? MetricStatus::Denied : MetricStatus::Ok;
            if (i != 1) s.value = 1.5;
            sp.value()->onSensor(std::move(s));
        }
        sp.value()->onEvent({"marker", ElapsedNs{42}, {{"k", "v"}}});
        ASSERT_TRUE(sp.value()->close());
    }
    SessionRow row(const SessionId& id) {
        auto g = store->lock();
        return sessions::get(g.db(), id).value();
    }
};

FinalizeSpec specFor(const SessionId& id) {
    FinalizeSpec s;
    s.session = id;
    s.endUtc = UtcMicros{utcNowMicros()};
    s.stopReason = StopReason::UserStop;
    s.framesReceived = 100;
    s.framesLost = 0;
    s.activeDurationNs = 5'000'000'000;
    s.clock = {{"qpcFrequency", 10'000'000}};
    return s;
}

std::int64_t scalar(Env& e, const std::string& sql) {
    auto g = e.store->lock();
    return g.db().scalarInt(sql).value();
}

}  // namespace

TEST(Finalizer, CommitsEverythingInOneTransactionAndRemovesStaging) {
    Env env;
    const auto id = env.addSession(CaptureState::Finalizing);
    env.spoolSession(id, 100, 3);
    auto r = finalizeSession(*env.store, specFor(id));
    ASSERT_TRUE(r) << r.error().userMessage << " " << r.error().technicalDetail;
    EXPECT_EQ(r.value().frames, 100);
    EXPECT_EQ(r.value().streams, 1);
    EXPECT_EQ(r.value().sensorSamples, 3);
    EXPECT_EQ(r.value().events, 1);
    EXPECT_TRUE(r.value().stagingRemoved);
    EXPECT_FALSE(std::filesystem::exists(env.store->root().dir(Dir::SessionsStaging) / id.toString()));
    const auto row = env.row(id);
    EXPECT_EQ(row.state, CaptureState::Completed);
    EXPECT_EQ(row.completeness, "complete");
    EXPECT_EQ(row.stopReason, StopReason::UserStop);
    EXPECT_EQ(row.framesReceived, 100);
    EXPECT_EQ(scalar(env, "SELECT COUNT(*) FROM frame_intervals"), 100);
    // Missing values stayed missing: half the frames have no CPU busy time and none is stored as 0.
    EXPECT_EQ(scalar(env, "SELECT COUNT(*) FROM frame_intervals WHERE cpu_busy_ms IS NULL"), 50);
    EXPECT_EQ(scalar(env, "SELECT COUNT(*) FROM frame_intervals WHERE cpu_busy_ms = 0"), 0);
    EXPECT_EQ(scalar(env, "SELECT COUNT(*) FROM sensor_samples WHERE status = 'denied' AND value IS NULL"), 1);
    EXPECT_EQ(scalar(env, "SELECT MAX(seq) FROM frame_intervals"), 99);
}

TEST(Finalizer, TornSpoolTailDowngradesCompletenessToPartial) {
    Env env;
    const auto id = env.addSession(CaptureState::Finalizing);
    env.spoolSession(id, 4000, 2);
    const auto f = env.staging(id) / kFramesSpoolName;
    const auto size = std::filesystem::file_size(f);
    std::filesystem::resize_file(f, size - 50);
    auto r = finalizeSession(*env.store, specFor(id));
    ASSERT_TRUE(r);
    EXPECT_TRUE(r.value().framesTornTail);
    EXPECT_EQ(r.value().completeness, "partial");
    EXPECT_LT(r.value().frames, 4000);
    EXPECT_GT(r.value().frames, 0);
    EXPECT_EQ(env.row(id).completeness, "partial");
}

TEST(Finalizer, FailureRollsBackAndKeepsTheStagingDirectory) {
    Env env;
    const auto id = env.addSession(CaptureState::Finalizing);
    env.spoolSession(id, 50, 2);
    // Corrupt a record inside an intact block: CRC is recomputed by hand so only the decode fails.
    const auto f = env.staging(id) / kFramesSpoolName;
    {
        std::ifstream in(f, std::ios::binary);
        std::string bytes((std::istreambuf_iterator<char>(in)), {});
        in.close();
        const std::size_t payload = spool::kFileHeaderSize + spool::kBlockHeaderSize;
        bytes[payload + 3 + 16] = static_cast<char>(99);   // stream definition: domain byte out of range (framing stays valid)
        std::uint32_t len = 0;
        std::memcpy(&len, bytes.data() + spool::kFileHeaderSize + 4, 4);
        const std::uint32_t crc = spool::crc32(bytes.data() + payload, len);
        std::memcpy(bytes.data() + spool::kFileHeaderSize + 8, &crc, 4);
        std::ofstream out(f, std::ios::binary | std::ios::trunc);
        out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    }
    auto r = finalizeSession(*env.store, specFor(id));
    EXPECT_FALSE(r);
    EXPECT_EQ(scalar(env, "SELECT COUNT(*) FROM frame_intervals"), 0);
    EXPECT_EQ(env.row(id).state, CaptureState::Finalizing);
    EXPECT_TRUE(std::filesystem::exists(env.staging(id)));
}

TEST(Recovery, PendingWithStagingBecomesInterruptedNeverCompleted) {
    Env env;
    const auto id = env.addSession(CaptureState::Recording);
    env.spoolSession(id, 30, 1);
    auto rep = reconcileStaging(*env.store);
    ASSERT_TRUE(rep);
    ASSERT_EQ(rep.value().markedInterrupted.size(), 1u);
    EXPECT_EQ(env.row(id).state, CaptureState::Interrupted);
    EXPECT_TRUE(std::filesystem::exists(env.staging(id)));    // kept for `sessions recover`
    EXPECT_EQ(scalar(env, "SELECT COUNT(*) FROM frame_intervals"), 0);

    auto rec = recoverInterruptedSession(*env.store, id);
    ASSERT_TRUE(rec) << rec.error().userMessage;
    EXPECT_EQ(rec.value().frames, 30);
    const auto row = env.row(id);
    EXPECT_EQ(row.state, CaptureState::Interrupted);          // the label stays honest
    EXPECT_EQ(row.completeness, "partial");
    EXPECT_FALSE(std::filesystem::exists(env.store->root().dir(Dir::SessionsStaging) / id.toString()));
    // A second recovery has nothing to do.
    EXPECT_FALSE(recoverInterruptedSession(*env.store, id));
}

TEST(Recovery, CommittedSessionWithLeftoverStagingIsDeleted) {
    Env env;
    const auto id = env.addSession(CaptureState::Completed);
    env.spoolSession(id, 5, 1);
    auto rep = reconcileStaging(*env.store);
    ASSERT_TRUE(rep);
    ASSERT_EQ(rep.value().stagingRemovedCommitted.size(), 1u);
    EXPECT_FALSE(std::filesystem::exists(env.store->root().dir(Dir::SessionsStaging) / id.toString()));
}

TEST(Recovery, OrphanDirectoriesAreDeletedAndOnlyOwnedOnes) {
    Env env;
    const auto orphan = env.store->root().dir(Dir::SessionsStaging) / newUuid().toString();
    std::filesystem::create_directories(orphan);
    std::ofstream(orphan / "x.bin") << "junk";
    const auto odd = env.store->root().dir(Dir::SessionsStaging) / "not-a-session";
    std::filesystem::create_directories(odd);
    auto rep = reconcileStaging(*env.store);
    ASSERT_TRUE(rep);
    EXPECT_EQ(rep.value().orphansRemoved.size(), 2u);
    EXPECT_FALSE(std::filesystem::exists(orphan));
    EXPECT_FALSE(std::filesystem::exists(odd));
    EXPECT_TRUE(std::filesystem::exists(env.store->root().dir(Dir::SessionsStaging)));
}

TEST(Recovery, FinalizedButUndeletedInterruptedSessionIsTidiedNotRefinalized) {
    Env env;
    const auto id = env.addSession(CaptureState::Finalizing);
    env.spoolSession(id, 10, 1);
    ASSERT_TRUE(finalizeSession(*env.store, specFor(id)));
    // Simulate a crash after commit but before the delete: put a staging dir back and mark interrupted.
    {
        auto g = env.store->lock();
        ASSERT_TRUE(sessions::setState(g.db(), id, CaptureState::Interrupted, StopReason::Forced, std::nullopt, UtcMicros{1}).ok());
    }
    std::filesystem::create_directories(env.staging(id));
    auto rep = reconcileStaging(*env.store);
    ASSERT_TRUE(rep);
    EXPECT_EQ(rep.value().stagingRemovedCommitted.size(), 1u);
    EXPECT_EQ(scalar(env, "SELECT COUNT(*) FROM frame_intervals"), 10);
}

TEST(Recovery, PendingSessionOwnedByALiveProcessIsLeftAlone) {
    Env env;
    FILETIME c, e, k, u;
    ASSERT_TRUE(GetProcessTimes(GetCurrentProcess(), &c, &e, &k, &u));
    const std::int64_t created = (static_cast<std::int64_t>(c.dwHighDateTime) << 32) | c.dwLowDateTime;
    const auto id = env.addSession(CaptureState::Recording, GetCurrentProcessId(), created);
    env.spoolSession(id, 3, 1);
    auto rep = reconcileStaging(*env.store);
    ASSERT_TRUE(rep);
    EXPECT_EQ(rep.value().skippedLive.size(), 1u);
    EXPECT_EQ(env.row(id).state, CaptureState::Recording);
    EXPECT_TRUE(std::filesystem::exists(env.staging(id)));
}

TEST(Recovery, PendingRowWithoutStagingIsMarkedInterrupted) {
    Env env;
    const auto id = env.addSession(CaptureState::Armed);
    auto rep = reconcileStaging(*env.store);
    ASSERT_TRUE(rep);
    EXPECT_EQ(rep.value().pendingWithoutStaging.size(), 1u);
    EXPECT_EQ(env.row(id).state, CaptureState::Interrupted);
}

TEST(Discard, RemovesOnlyThisSessionsStagingAndMarksTheRow) {
    Env env;
    const auto a = env.addSession(CaptureState::Recording);
    const auto b = env.addSession(CaptureState::Recording);
    env.spoolSession(a, 5, 1);
    env.spoolSession(b, 5, 1);
    ASSERT_TRUE(discardSession(*env.store, a, CaptureState::Discarded, StopReason::UserDiscard));
    EXPECT_EQ(env.row(a).state, CaptureState::Discarded);
    EXPECT_FALSE(std::filesystem::exists(env.store->root().dir(Dir::SessionsStaging) / a.toString()));
    EXPECT_TRUE(std::filesystem::exists(env.store->root().dir(Dir::SessionsStaging) / b.toString()));
}
