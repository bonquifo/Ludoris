#pragma once
// B3.7: bounded queues and the writer thread that spool captured data to the session's staging directory. The sink
// side never blocks and never throws; overflow is counted and reported as a queue_overflow event, never silent.
#include "capture_events.h"
#include "spool_format.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>
#include <unordered_map>

namespace ludoris::capture {

inline constexpr const char* kFramesSpoolName = "frames.spool";
inline constexpr const char* kSensorsSpoolName = "sensors.spool";
inline constexpr const char* kEventsSpoolName = "events.spool";
inline constexpr const char* kManifestName = "manifest.json";
inline constexpr const char* kRawCsvName = "presentmon.raw.csv";

struct SpoolOptions {
    std::int64_t maxBytes = 2048LL * 1024 * 1024;
    std::size_t frameQueueCapacity = 65536;
    std::size_t sensorQueueCapacity = 4096;
    std::size_t eventQueueCapacity = 4096;
    std::chrono::milliseconds flushInterval{1000};
};

struct SpoolCounters {
    std::int64_t framesAccepted = 0;       // queued by the sink
    std::int64_t framesQueueDropped = 0;   // refused because the queue was full (never silent)
    std::int64_t framesWritten = 0;
    // The counts above are timing samples. One game frame gives a sample to each series (app_frame, app_present,
    // displayed), so frame counts come from the fullest series. Indexed by FrameDomain.
    std::array<std::int64_t, 4> samplesBySeries{};   // accepted and dropped
    std::array<std::int64_t, 4> droppedBySeries{};
    std::int64_t frames() const { return *std::max_element(samplesBySeries.begin(), samplesBySeries.end()); }
    std::int64_t framesDropped() const { return *std::max_element(droppedBySeries.begin(), droppedBySeries.end()); }
    std::int64_t sensorsAccepted = 0;
    std::int64_t sensorsQueueDropped = 0;
    std::int64_t sensorsWritten = 0;
    std::int64_t eventsAccepted = 0;
    std::int64_t eventsQueueDropped = 0;
    std::int64_t eventsWritten = 0;
    std::int64_t recordsRefusedAfterLimit = 0;
    std::int64_t bytes = 0;                // bytes in the spool files (including pending blocks)
    bool limitReached = false;
    bool writeFailed = false;
};

enum class SpoolFault { StorageLimit, DiskFull, WriteFailed };

template <class T>
class BoundedQueue {
public:
    explicit BoundedQueue(std::size_t capacity) : capacity_(capacity) {}
    bool push(T&& v) {
        std::lock_guard lock(m_);
        if (q_.size() >= capacity_) return false;
        q_.push_back(std::move(v));
        return true;
    }
    std::size_t drain(std::vector<T>& out, std::size_t max) {
        std::lock_guard lock(m_);
        std::size_t n = 0;
        while (!q_.empty() && n < max) { out.push_back(std::move(q_.front())); q_.pop_front(); ++n; }
        return n;
    }
    std::size_t size() const { std::lock_guard lock(m_); return q_.size(); }
    std::size_t capacity() const { return capacity_; }
private:
    mutable std::mutex m_;
    std::deque<T> q_;
    std::size_t capacity_;
};

class CaptureSpool final : public ICaptureSink {
public:
    using FaultFn = std::function<void(SpoolFault, const Error&)>;

    // `dir` must exist and be owned by the caller. Creates the spool files and the manifest and starts the writer thread.
    static Result<std::unique_ptr<CaptureSpool>> create(const std::filesystem::path& dir, const SessionId& session,
                                                        const SpoolOptions& options, FaultFn onFault);
    ~CaptureSpool() override;
    CaptureSpool(const CaptureSpool&) = delete;
    CaptureSpool& operator=(const CaptureSpool&) = delete;

    void onFrame(FrameSample&& frame) override;
    void onSensor(SensorSample&& sample) override;
    void onEvent(CaptureEvent&& event) override;

    // Merged into every manifest write (provider stderr tail, stop reason, ...). Thread-safe.
    void setManifestExtra(const nlohmann::json& extra);
    // Stops accepting data, writes everything queued, syncs the files and writes the manifest with state "stopped".
    // Idempotent. The first write error (if any) is returned; the files stay valid up to the failure.
    Status close();
    SpoolCounters counters() const;
    const std::filesystem::path& directory() const { return dir_; }

private:
    CaptureSpool(std::filesystem::path dir, SessionId session, SpoolOptions options, FaultFn onFault);
    void run();
    void drainOnce();
    void writeFrame(const FrameSample& f);
    void writeSensor(const SensorSample& s);
    void writeEvent(const CaptureEvent& e);
    bool admit(std::int64_t recordBytes, spool::BlockWriter& w);
    void fault(SpoolFault kind, const Error& error);
    void flushAll(bool sync);
    void writeManifest(const char* state);
    std::int64_t totalBytes() const;

    std::filesystem::path dir_;
    SessionId session_;
    SpoolOptions options_;
    FaultFn onFault_;

    BoundedQueue<FrameSample> frames_;
    BoundedQueue<SensorSample> sensors_;
    BoundedQueue<CaptureEvent> events_;

    // Writer-thread state.
    std::unique_ptr<spool::BlockWriter> framesFile_, sensorsFile_, eventsFile_;
    std::unordered_map<std::string, std::uint32_t> streamIndex_;
    std::unordered_map<std::string, std::uint32_t> channelIndex_;
    std::int64_t lastElapsedNs_ = 0;
    std::int64_t reportedFrameDrops_ = 0, reportedSensorDrops_ = 0, reportedEventDrops_ = 0;
    bool limitReported_ = false;

    mutable std::mutex m_;                 // guards counters_, extra_, first error
    std::condition_variable cv_;
    SpoolCounters counters_;
    nlohmann::json extra_ = nlohmann::json::object();
    std::optional<Error> firstError_;
    bool stopping_ = false;
    bool closed_ = false;
    std::thread thread_;
};

}  // namespace ludoris::capture
