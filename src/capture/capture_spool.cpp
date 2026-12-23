#include "capture_spool.h"

#include "../platform/text.h"

#include <windows.h>

#include <algorithm>
#include <fstream>

namespace ludoris::capture {

namespace {
Result<std::unique_ptr<spool::BlockWriter>> makeWriter(const std::filesystem::path& path, spool::FileKind kind) {
    auto w = spool::BlockWriter::create(path, kind);
    if (!w) return w.error();
    return std::make_unique<spool::BlockWriter>(std::move(w.value()));
}
}  // namespace

CaptureSpool::CaptureSpool(std::filesystem::path dir, SessionId session, SpoolOptions options, FaultFn onFault)
    : dir_(std::move(dir)), session_(session), options_(options), onFault_(std::move(onFault)),
      frames_(options.frameQueueCapacity), sensors_(options.sensorQueueCapacity), events_(options.eventQueueCapacity) {}

Result<std::unique_ptr<CaptureSpool>> CaptureSpool::create(const std::filesystem::path& dir, const SessionId& session,
                                                           const SpoolOptions& options, FaultFn onFault) {
    std::unique_ptr<CaptureSpool> s(new CaptureSpool(dir, session, options, std::move(onFault)));
    auto f = makeWriter(dir / kFramesSpoolName, spool::FileKind::Frames);
    if (!f) return f.error();
    auto n = makeWriter(dir / kSensorsSpoolName, spool::FileKind::Sensors);
    if (!n) return n.error();
    auto e = makeWriter(dir / kEventsSpoolName, spool::FileKind::Events);
    if (!e) return e.error();
    s->framesFile_ = std::move(f.value());
    s->sensorsFile_ = std::move(n.value());
    s->eventsFile_ = std::move(e.value());
    s->writeManifest("active");
    s->thread_ = std::thread([p = s.get()] { p->run(); });
    return s;
}

CaptureSpool::~CaptureSpool() { (void)close(); }

void CaptureSpool::onFrame(FrameSample&& frame) {
    const auto series = static_cast<std::size_t>(frame.domain);
    const bool ok = frames_.push(std::move(frame));
    std::lock_guard lock(m_);
    if (ok) ++counters_.framesAccepted; else ++counters_.framesQueueDropped;
    ++counters_.samplesBySeries.at(series);
    if (!ok) ++counters_.droppedBySeries.at(series);
}
void CaptureSpool::onSensor(SensorSample&& sample) {
    const bool ok = sensors_.push(std::move(sample));
    std::lock_guard lock(m_);
    if (ok) ++counters_.sensorsAccepted; else ++counters_.sensorsQueueDropped;
}
void CaptureSpool::onEvent(CaptureEvent&& event) {
    const bool ok = events_.push(std::move(event));
    std::lock_guard lock(m_);
    if (ok) ++counters_.eventsAccepted; else ++counters_.eventsQueueDropped;
}

void CaptureSpool::setManifestExtra(const nlohmann::json& extra) {
    std::lock_guard lock(m_);
    extra_ = extra;
}

SpoolCounters CaptureSpool::counters() const {
    SpoolCounters c;
    {
        std::lock_guard lock(m_);
        c = counters_;
    }
    return c;
}

std::int64_t CaptureSpool::totalBytes() const {
    return framesFile_->size() + sensorsFile_->size() + eventsFile_->size();
}

void CaptureSpool::fault(SpoolFault kind, const Error& error) {
    bool first = false;
    {
        std::lock_guard lock(m_);
        if (kind == SpoolFault::StorageLimit) {
            first = !counters_.limitReached;
            counters_.limitReached = true;
        } else {
            first = !counters_.writeFailed;
            counters_.writeFailed = true;
            if (!firstError_) firstError_ = error;
        }
    }
    if (first && onFault_) onFault_(kind, error);
}

// True when the record may be written. The cap counts every byte the spool would hold, headers and pending blocks included.
bool CaptureSpool::admit(std::int64_t recordBytes, spool::BlockWriter&) {
    {
        std::lock_guard lock(m_);
        if (counters_.writeFailed) { ++counters_.recordsRefusedAfterLimit; return false; }
        if (counters_.limitReached) { ++counters_.recordsRefusedAfterLimit; return false; }
    }
    if (totalBytes() + recordBytes + static_cast<std::int64_t>(spool::kBlockHeaderSize) > options_.maxBytes) {
        fault(SpoolFault::StorageLimit,
              makeError(ErrorCode::LimitExceeded, Subsystem::Capture, "The capture reached its storage limit.",
                        "spool_max_bytes " + std::to_string(options_.maxBytes)));
        std::lock_guard lock(m_);
        ++counters_.recordsRefusedAfterLimit;
        return false;
    }
    return true;
}

void CaptureSpool::writeFrame(const FrameSample& f) {
    lastElapsedNs_ = std::max(lastElapsedNs_, f.elapsed.value);
    spool::StreamKey key{f.process.pid, f.process.creationFiletime, f.swapchainKey, f.domain};
    const std::string text = spool::streamKeyText(key);
    auto it = streamIndex_.find(text);
    if (it == streamIndex_.end()) {
        const auto index = static_cast<std::uint32_t>(streamIndex_.size());
        const std::string def = spool::encodeStreamDefinition(index, key);
        if (!admit(static_cast<std::int64_t>(def.size()) + 3, *framesFile_)) return;
        if (auto s = framesFile_->append(spool::tag::kDefinition, def); !s) {
            fault(s.error().code == ErrorCode::DiskFull ? SpoolFault::DiskFull : SpoolFault::WriteFailed, s.error());
            return;
        }
        it = streamIndex_.emplace(text, index).first;
    }
    const std::string body = spool::encodeFrame(it->second, f);
    if (!admit(static_cast<std::int64_t>(body.size()) + 3, *framesFile_)) return;
    if (auto s = framesFile_->append(spool::tag::kData, body); !s) {
        fault(s.error().code == ErrorCode::DiskFull ? SpoolFault::DiskFull : SpoolFault::WriteFailed, s.error());
        return;
    }
    std::lock_guard lock(m_);
    ++counters_.framesWritten;
}

void CaptureSpool::writeSensor(const SensorSample& s) {
    lastElapsedNs_ = std::max(lastElapsedNs_, s.intervalEnd.value);
    spool::ChannelKey key{s.scope, s.entityId, s.metricId, s.unit, s.source};
    const std::string text = spool::channelKeyText(key);
    auto it = channelIndex_.find(text);
    if (it == channelIndex_.end()) {
        const auto index = static_cast<std::uint32_t>(channelIndex_.size());
        const std::string def = spool::encodeChannelDefinition(index, key);
        if (!admit(static_cast<std::int64_t>(def.size()) + 3, *sensorsFile_)) return;
        if (auto r = sensorsFile_->append(spool::tag::kDefinition, def); !r) {
            fault(r.error().code == ErrorCode::DiskFull ? SpoolFault::DiskFull : SpoolFault::WriteFailed, r.error());
            return;
        }
        it = channelIndex_.emplace(text, index).first;
    }
    const std::string body = spool::encodeSensor(it->second, s);
    if (!admit(static_cast<std::int64_t>(body.size()) + 3, *sensorsFile_)) return;
    if (auto r = sensorsFile_->append(spool::tag::kData, body); !r) {
        fault(r.error().code == ErrorCode::DiskFull ? SpoolFault::DiskFull : SpoolFault::WriteFailed, r.error());
        return;
    }
    std::lock_guard lock(m_);
    ++counters_.sensorsWritten;
}

void CaptureSpool::writeEvent(const CaptureEvent& e) {
    const std::string body = spool::encodeEvent(e.at.value, e.kind, e.detail);
    // Events are tiny and diagnose a stop, so they may use the headroom after the cap (never beyond a hard 1 MiB).
    if (totalBytes() > options_.maxBytes + 1024 * 1024) return;
    {
        std::lock_guard lock(m_);
        if (counters_.writeFailed) return;
    }
    if (auto r = eventsFile_->append(spool::tag::kData, body); !r) {
        fault(r.error().code == ErrorCode::DiskFull ? SpoolFault::DiskFull : SpoolFault::WriteFailed, r.error());
        return;
    }
    std::lock_guard lock(m_);
    ++counters_.eventsWritten;
}

void CaptureSpool::drainOnce() {
    std::vector<FrameSample> f;
    while (frames_.drain(f, 4096)) {
        for (auto& x : f) writeFrame(x);
        f.clear();
    }
    std::vector<SensorSample> s;
    while (sensors_.drain(s, 1024)) {
        for (auto& x : s) writeSensor(x);
        s.clear();
    }
    std::vector<CaptureEvent> e;
    while (events_.drain(e, 1024)) {
        for (auto& x : e) writeEvent(x);
        e.clear();
    }
    // Report overflow once per flush with the number lost since the last report.
    SpoolCounters c;
    {
        std::lock_guard lock(m_);
        c = counters_;
    }
    if (c.framesQueueDropped != reportedFrameDrops_ || c.sensorsQueueDropped != reportedSensorDrops_ || c.eventsQueueDropped != reportedEventDrops_) {
        CaptureEvent ev{"queue_overflow", ElapsedNs{lastElapsedNs_},
                        {{"framesDropped", c.framesQueueDropped - reportedFrameDrops_},
                         {"sensorsDropped", c.sensorsQueueDropped - reportedSensorDrops_},
                         {"eventsDropped", c.eventsQueueDropped - reportedEventDrops_}}};
        reportedFrameDrops_ = c.framesQueueDropped;
        reportedSensorDrops_ = c.sensorsQueueDropped;
        reportedEventDrops_ = c.eventsQueueDropped;
        writeEvent(ev);
    }
    if (c.limitReached && !limitReported_) {
        limitReported_ = true;
        writeEvent(CaptureEvent{"storage_limit", ElapsedNs{lastElapsedNs_}, {{"maxBytes", options_.maxBytes}}});
    }
}

void CaptureSpool::flushAll(bool sync) {
    for (auto* w : {framesFile_.get(), sensorsFile_.get(), eventsFile_.get()}) {
        if (auto s = w->flush(sync); !s) fault(s.error().code == ErrorCode::DiskFull ? SpoolFault::DiskFull : SpoolFault::WriteFailed, s.error());
    }
    {
        std::lock_guard lock(m_);
        counters_.bytes = totalBytes();
    }
}

void CaptureSpool::writeManifest(const char* state) {
    nlohmann::json m;
    SpoolCounters c;
    nlohmann::json extra;
    {
        std::lock_guard lock(m_);
        c = counters_;
        extra = extra_;
    }
    m["schema"] = "ludoris.spool_manifest/1";
    m["sessionId"] = session_.toString();
    m["state"] = state;
    m["limits"] = {{"maxBytes", options_.maxBytes}, {"frameQueue", options_.frameQueueCapacity},
                   {"sensorQueue", options_.sensorQueueCapacity}};
    m["counters"] = {{"framesAccepted", c.framesAccepted},       {"framesQueueDropped", c.framesQueueDropped},
                     {"framesWritten", c.framesWritten},         {"sensorsAccepted", c.sensorsAccepted},
                     {"frames", c.frames()},                     {"framesDropped", c.framesDropped()},
                     {"sensorsQueueDropped", c.sensorsQueueDropped}, {"sensorsWritten", c.sensorsWritten},
                     {"eventsAccepted", c.eventsAccepted},       {"eventsQueueDropped", c.eventsQueueDropped},
                     {"eventsWritten", c.eventsWritten},         {"recordsRefusedAfterLimit", c.recordsRefusedAfterLimit},
                     {"bytes", c.bytes}};
    m["incomplete"] = c.limitReached || c.writeFailed || c.framesQueueDropped > 0 || c.sensorsQueueDropped > 0;
    m["storageLimitReached"] = c.limitReached;
    m["writeFailed"] = c.writeFailed;
    m["extra"] = extra;
    const auto tmp = dir_ / L"manifest.json.tmp";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out) return;
        out << m.dump(2);
        if (!out) return;
    }
    // The manifest is advisory (the CRC-checked spool is authoritative), so a failed replace is not a capture failure.
    MoveFileExW(tmp.c_str(), (dir_ / kManifestName).c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
}

void CaptureSpool::run() {
    auto lastFlush = std::chrono::steady_clock::now();
    for (;;) {
        {
            std::unique_lock lock(m_);
            cv_.wait_for(lock, std::chrono::milliseconds(100), [&] { return stopping_; });
            if (stopping_) return;
        }
        drainOnce();
        const auto now = std::chrono::steady_clock::now();
        if (now - lastFlush >= options_.flushInterval) {
            flushAll(true);
            writeManifest("active");
            lastFlush = now;
        }
    }
}

Status CaptureSpool::close() {
    {
        std::lock_guard lock(m_);
        if (closed_) return firstError_ ? Status(*firstError_) : Ok();
        closed_ = true;
        stopping_ = true;
    }
    cv_.notify_all();
    if (thread_.joinable()) thread_.join();
    drainOnce();
    flushAll(true);
    writeManifest("stopped");
    std::lock_guard lock(m_);
    return firstError_ ? Status(*firstError_) : Ok();
}

}  // namespace ludoris::capture
