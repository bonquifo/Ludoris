#include "../../src/capture/capture_spool.h"
#include "../../src/capture/spool_format.h"
#include "../support/temp_dir.h"

#include <gtest/gtest.h>

#include <fstream>

using namespace ludoris;
using namespace ludoris::capture;
using ludoris::testing::TempDir;

namespace {

FrameSample frame(std::uint64_t seq, std::int64_t elapsedNs, double ms, FrameDomain d = FrameDomain::AppFrame) {
    FrameSample f;
    f.process.pid = 42;
    f.process.creationFiletime = 1234;
    f.swapchainKey = "0xABC";
    f.providerSequence = seq;
    f.elapsed = ElapsedNs{elapsedNs};
    f.qpcTicks = elapsedNs / 100;
    f.domain = d;
    f.duration = Milliseconds{ms};
    f.frameType = FrameType::Application;
    f.displayOutcome = DisplayOutcome::Displayed;
    return f;
}

SensorSample sensor(std::int64_t s, std::int64_t e, std::optional<double> v, MetricStatus st, const std::string& metric = "cpu.process") {
    SensorSample x;
    x.intervalStart = ElapsedNs{s};
    x.intervalEnd = ElapsedNs{e};
    x.source = "win32";
    x.scope = MetricScope::Process;
    x.metricId = metric;
    x.entityId = "42";
    x.unit = "percent";
    x.value = v;
    x.status = st;
    return x;
}

std::string readAll(const std::filesystem::path& p) {
    std::ifstream in(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}
void writeAll(const std::filesystem::path& p, const std::string& s) {
    std::ofstream out(p, std::ios::binary | std::ios::trunc);
    out.write(s.data(), static_cast<std::streamsize>(s.size()));
}

}  // namespace

TEST(Crc32, MatchesTheStandardCheckValue) {
    EXPECT_EQ(spool::crc32("123456789", 9), 0xCBF43926u);
}

TEST(SpoolCodec, FrameRoundTripKeepsMissingValuesMissing) {
    FrameSample f = frame(7, 1'000'000, 16.667);
    f.cpuBusyMs = 3.5;
    f.gpuWaitMs = 0.0;      // a real zero stays a real zero
    const auto body = spool::encodeFrame(9, f);
    auto d = spool::decodeFrame(body);
    ASSERT_TRUE(d);
    EXPECT_EQ(d.value().stream, 9u);
    EXPECT_EQ(d.value().providerSequence, 7u);
    EXPECT_DOUBLE_EQ(d.value().durationMs, 16.667);
    ASSERT_TRUE(d.value().cpuBusyMs);
    EXPECT_FALSE(d.value().cpuWaitMs);
    EXPECT_FALSE(d.value().gpuBusyMs);
    ASSERT_TRUE(d.value().gpuWaitMs);
    EXPECT_DOUBLE_EQ(*d.value().gpuWaitMs, 0.0);
    // Any truncation is detected.
    for (std::size_t n = 0; n < body.size(); ++n) EXPECT_FALSE(spool::decodeFrame(std::string_view(body).substr(0, n))) << n;
}

TEST(SpoolCodec, SensorValueOnlyForOkStatus) {
    auto ok = spool::decodeSensor(spool::encodeSensor(1, sensor(0, 10, 55.5, MetricStatus::Ok)));
    ASSERT_TRUE(ok);
    EXPECT_DOUBLE_EQ(*ok.value().value, 55.5);
    // A value supplied with a non-ok status is dropped rather than stored.
    auto denied = spool::decodeSensor(spool::encodeSensor(1, sensor(0, 10, 99.0, MetricStatus::Denied)));
    ASSERT_TRUE(denied);
    EXPECT_FALSE(denied.value().value);
    EXPECT_EQ(denied.value().status, MetricStatus::Denied);
}

TEST(SpoolFile, WritesAndReadsBackManyBlocks) {
    TempDir dir("spool");
    auto w = spool::BlockWriter::create(dir.path() / "a.spool", spool::FileKind::Frames);
    ASSERT_TRUE(w);
    const std::string body(1000, 'x');
    for (int i = 0; i < 500; ++i) ASSERT_TRUE(w.value().append(spool::tag::kData, body));
    ASSERT_TRUE(w.value().flush(true));
    int n = 0;
    auto info = spool::scan(dir.path() / "a.spool", spool::FileKind::Frames, [&](std::uint8_t t, std::string_view b) {
        EXPECT_EQ(t, spool::tag::kData);
        EXPECT_EQ(b.size(), 1000u);
        ++n;
    });
    ASSERT_TRUE(info);
    EXPECT_EQ(n, 500);
    EXPECT_GT(info.value().blocks, 7);   // 500 KB over 64 KiB blocks
    EXPECT_FALSE(info.value().tornTail);
    EXPECT_EQ(info.value().validBytes, info.value().fileSize);
}

TEST(SpoolFile, TornTailAndCorruptionKeepTheIntactPrefix) {
    TempDir dir("spool");
    const auto path = dir.path() / "a.spool";
    {
        auto w = spool::BlockWriter::create(path, spool::FileKind::Sensors);
        ASSERT_TRUE(w);
        const std::string body(20000, 'y');
        for (int i = 0; i < 12; ++i) ASSERT_TRUE(w.value().append(spool::tag::kData, body.substr(0, 6000)));
        ASSERT_TRUE(w.value().flush(true));
    }
    auto count = [&](const std::filesystem::path& p) {
        int n = 0;
        auto info = spool::scan(p, spool::FileKind::Sensors, [&](std::uint8_t, std::string_view) { ++n; });
        return std::make_pair(n, info);
    };
    const auto clean = count(path);
    ASSERT_TRUE(clean.second);
    ASSERT_EQ(clean.first, 12);
    const std::string bytes = readAll(path);

    // Truncated in the middle of the last block.
    writeAll(dir.path() / "t.spool", bytes.substr(0, bytes.size() - 100));
    auto t = count(dir.path() / "t.spool");
    ASSERT_TRUE(t.second);
    EXPECT_TRUE(t.second.value().tornTail);
    EXPECT_EQ(t.second.value().tornReason, "truncated");
    EXPECT_LT(t.first, 12);
    EXPECT_GT(t.first, 0);

    // A flipped byte in the second block's payload.
    std::string flipped = bytes;
    flipped[spool::kFileHeaderSize + spool::kBlockSize + 200] ^= 0x40;
    writeAll(dir.path() / "c.spool", flipped);
    auto c = count(dir.path() / "c.spool");
    ASSERT_TRUE(c.second);
    EXPECT_TRUE(c.second.value().tornTail);
    EXPECT_EQ(c.second.value().tornReason, "bad_crc");
    EXPECT_GT(c.first, 0);
    EXPECT_LT(c.first, 12);

    // Wrong kind is refused; garbage header is refused.
    EXPECT_FALSE(spool::scan(path, spool::FileKind::Frames, [](std::uint8_t, std::string_view) {}));
    writeAll(dir.path() / "g.spool", "not a spool file at all");
    EXPECT_FALSE(spool::scan(dir.path() / "g.spool", spool::FileKind::Frames, [](std::uint8_t, std::string_view) {}));
}

TEST(CaptureSpoolTest, SpoolsFramesSensorsAndEventsAndWritesManifest) {
    TempDir dir("spool");
    const SessionId id = newId<SessionTag>();
    auto sp = CaptureSpool::create(dir.path(), id, {}, nullptr);
    ASSERT_TRUE(sp) << sp.error().userMessage;
    for (int i = 0; i < 1000; ++i) sp.value()->onFrame(frame(i, i * 16'000'000LL, 16.0));
    for (int i = 0; i < 1000; ++i) sp.value()->onFrame(frame(i, i * 16'000'000LL, 16.0, FrameDomain::Displayed));
    for (int i = 0; i < 10; ++i) sp.value()->onSensor(sensor(i * 1'000'000'000LL, (i + 1) * 1'000'000'000LL, i * 1.0, MetricStatus::Ok));
    sp.value()->onSensor(sensor(0, 1, std::nullopt, MetricStatus::Unsupported, "gpu.power"));
    sp.value()->onEvent({"note", ElapsedNs{5}, {{"a", 1}}});
    ASSERT_TRUE(sp.value()->close());
    const auto c = sp.value()->counters();
    EXPECT_EQ(c.framesAccepted, 2000);
    EXPECT_EQ(c.frames(), 1000);   // each frame has one sample in each of its series
    EXPECT_EQ(c.framesWritten, 2000);
    EXPECT_EQ(c.sensorsWritten, 11);
    EXPECT_EQ(c.eventsWritten, 1);
    EXPECT_FALSE(c.limitReached);

    std::int64_t streams = 0, frames = 0;
    auto info = spool::scan(dir.path() / kFramesSpoolName, spool::FileKind::Frames, [&](std::uint8_t t, std::string_view) {
        (t == spool::tag::kDefinition ? streams : frames)++;
    });
    ASSERT_TRUE(info);
    EXPECT_EQ(streams, 2);   // app_frame + displayed
    EXPECT_EQ(frames, 2000);
    auto m = nlohmann::json::parse(readAll(dir.path() / kManifestName));
    EXPECT_EQ(m["state"], "stopped");
    EXPECT_EQ(m["counters"]["framesWritten"], 2000);
    EXPECT_EQ(m["incomplete"], false);
}

TEST(CaptureSpoolTest, QueueOverflowIsCountedAndReportedNeverSilent) {
    TempDir dir("spool");
    SpoolOptions o;
    o.frameQueueCapacity = 16;
    auto sp = CaptureSpool::create(dir.path(), newId<SessionTag>(), o, nullptr);
    ASSERT_TRUE(sp);
    // Producer is far faster than a 16 slot queue can be drained.
    for (int i = 0; i < 5000; ++i) sp.value()->onFrame(frame(i, i * 1000LL, 1.0));
    ASSERT_TRUE(sp.value()->close());
    const auto c = sp.value()->counters();
    EXPECT_GT(c.framesQueueDropped, 0);
    EXPECT_EQ(c.framesAccepted + c.framesQueueDropped, 5000);
    EXPECT_EQ(c.frames(), 5000);
    EXPECT_EQ(c.framesDropped(), c.framesQueueDropped);
    EXPECT_EQ(c.framesWritten, c.framesAccepted);
    auto m = nlohmann::json::parse(readAll(dir.path() / kManifestName));
    EXPECT_EQ(m["incomplete"], true);
    // A queue_overflow event is in the events spool.
    bool seen = false;
    ASSERT_TRUE(spool::scan(dir.path() / kEventsSpoolName, spool::FileKind::Events, [&](std::uint8_t, std::string_view b) {
        auto e = spool::decodeEvent(b);
        if (e && e.value().kind == "queue_overflow") {
            seen = true;
            EXPECT_GT(e.value().detail["framesDropped"].get<std::int64_t>(), 0);
        }
    }));
    EXPECT_TRUE(seen);
}

TEST(CaptureSpoolTest, ByteLimitStopsWritingAndRaisesStorageLimitOnce) {
    TempDir dir("spool");
    SpoolOptions o;
    o.maxBytes = 64 * 1024;
    std::atomic<int> faults{0};
    std::atomic<int> kind{-1};
    auto sp = CaptureSpool::create(dir.path(), newId<SessionTag>(), o, [&](SpoolFault k, const Error&) { ++faults; kind = static_cast<int>(k); });
    ASSERT_TRUE(sp);
    for (int round = 0; round < 40; ++round) {
        for (int i = 0; i < 1000; ++i) sp.value()->onFrame(frame(round * 1000 + i, i * 1000LL, 2.0));
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    ASSERT_TRUE(sp.value()->close());
    EXPECT_EQ(faults.load(), 1);
    EXPECT_EQ(kind.load(), static_cast<int>(SpoolFault::StorageLimit));
    const auto c = sp.value()->counters();
    EXPECT_TRUE(c.limitReached);
    EXPECT_LE(std::filesystem::file_size(dir.path() / kFramesSpoolName), 64u * 1024u + 16u);
    EXPECT_GT(c.recordsRefusedAfterLimit, 0);
    // What was written is intact.
    auto info = spool::scan(dir.path() / kFramesSpoolName, spool::FileKind::Frames, [](std::uint8_t, std::string_view) {});
    ASSERT_TRUE(info);
    EXPECT_FALSE(info.value().tornTail);
}
