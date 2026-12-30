#include "spool_format.h"

#include <windows.h>

#include <array>
#include <cstring>

namespace ludoris::capture::spool {

namespace {

constexpr char kFileMagic[8] = {'L', 'D', 'S', 'P', 'O', 'O', 'L', '1'};
constexpr std::uint32_t kBlockMagic = 0x314B4C42;   // "BLK1"

const std::array<std::uint32_t, 256>& crcTable() {
    static const auto table = [] {
        std::array<std::uint32_t, 256> t{};
        for (std::uint32_t i = 0; i < 256; ++i) {
            std::uint32_t c = i;
            for (int k = 0; k < 8; ++k) c = (c & 1) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
            t[i] = c;
        }
        return t;
    }();
    return table;
}

template <class T>
void put(std::string& out, T v) {
    char b[sizeof(T)];
    std::memcpy(b, &v, sizeof(T));
    out.append(b, sizeof(T));
}
void putString(std::string& out, std::string_view s, std::size_t cap) {
    const std::size_t n = std::min(s.size(), cap);
    put<std::uint16_t>(out, static_cast<std::uint16_t>(n));
    out.append(s.data(), n);
}

class Reader {
public:
    explicit Reader(std::string_view s) : s_(s) {}
    template <class T>
    bool get(T& v) {
        if (s_.size() - pos_ < sizeof(T)) return bad_ = true, false;
        std::memcpy(&v, s_.data() + pos_, sizeof(T));
        pos_ += sizeof(T);
        return true;
    }
    bool getString(std::string& out) {
        std::uint16_t n = 0;
        if (!get(n) || s_.size() - pos_ < n) return bad_ = true, false;
        out.assign(s_.data() + pos_, n);
        pos_ += n;
        return true;
    }
    bool ok() const { return !bad_; }
    bool atEnd() const { return pos_ == s_.size(); }
private:
    std::string_view s_;
    std::size_t pos_ = 0;
    bool bad_ = false;
};

Error corrupt(std::string_view what) {
    return makeError(ErrorCode::IntegrityError, Subsystem::Capture, "A spool record is damaged.", std::string(what));
}

Error win32(DWORD e, std::string_view what) {
    const bool full = e == ERROR_DISK_FULL || e == ERROR_HANDLE_DISK_FULL;
    return makeError(full ? ErrorCode::DiskFull : ErrorCode::IoError, Subsystem::Capture,
                     full ? "The disk is full." : "The capture spool could not be written.",
                     std::string(what) + " (Win32 error " + std::to_string(e) + ")");
}

}  // namespace

std::uint32_t crc32(const void* data, std::size_t size, std::uint32_t seed) {
    const auto& t = crcTable();
    std::uint32_t c = ~seed;
    const auto* p = static_cast<const std::uint8_t*>(data);
    for (std::size_t i = 0; i < size; ++i) c = t[(c ^ p[i]) & 0xFF] ^ (c >> 8);
    return ~c;
}

std::string streamKeyText(const StreamKey& k) {
    return std::to_string(k.pid) + "/" + std::to_string(k.creationFiletime) + "/" + k.swapchainKey + "/" + std::string(toString(k.domain));
}
std::string channelKeyText(const ChannelKey& k) {
    return std::string(toString(k.scope)) + "/" + k.entityId + "/" + k.metric + "/" + k.unit + "/" + k.source;
}

// ---- codecs ----
std::string encodeStreamDefinition(std::uint32_t index, const StreamKey& key) {
    std::string out;
    put<std::uint32_t>(out, index);
    put<std::uint32_t>(out, key.pid);
    put<std::int64_t>(out, key.creationFiletime);
    put<std::uint8_t>(out, static_cast<std::uint8_t>(key.domain));
    putString(out, key.swapchainKey, 256);
    return out;
}

std::string encodeFrame(std::uint32_t stream, const FrameSample& f) {
    std::string out;
    put<std::uint32_t>(out, stream);
    put<std::uint64_t>(out, f.providerSequence);
    put<std::int64_t>(out, f.elapsed.value);
    put<std::int64_t>(out, f.qpcTicks);
    put<double>(out, f.duration.value);
    put<std::uint8_t>(out, static_cast<std::uint8_t>(f.frameType));
    put<std::uint8_t>(out, static_cast<std::uint8_t>(f.displayOutcome));
    std::uint8_t mask = 0;
    if (f.cpuBusyMs) mask |= 1;
    if (f.cpuWaitMs) mask |= 2;
    if (f.gpuBusyMs) mask |= 4;
    if (f.gpuWaitMs) mask |= 8;
    // Bit 16 says an extended mask byte follows the four values above; older frames never set it.
    std::uint8_t extended = 0;
    if (f.inPresentApiMs) extended |= 1;
    if (f.untilDisplayedMs) extended |= 2;
    if (f.gpuLatencyMs) extended |= 4;
    if (f.gpuTimeMs) extended |= 8;
    if (f.animationErrorMs) extended |= 16;
    if (f.presentation) extended |= 32;
    if (f.pcLatencyMs) extended |= 64;
    if (f.hybridPresent) extended |= 128;
    if (extended) mask |= 16;
    put<std::uint8_t>(out, mask);
    if (f.cpuBusyMs) put<double>(out, *f.cpuBusyMs);
    if (f.cpuWaitMs) put<double>(out, *f.cpuWaitMs);
    if (f.gpuBusyMs) put<double>(out, *f.gpuBusyMs);
    if (f.gpuWaitMs) put<double>(out, *f.gpuWaitMs);
    if (extended) {
        put<std::uint8_t>(out, extended);
        for (const auto* v : {&f.inPresentApiMs, &f.untilDisplayedMs, &f.gpuLatencyMs, &f.gpuTimeMs, &f.animationErrorMs})
            if (*v) put<float>(out, static_cast<float>(**v));
        if (f.presentation) {
            const PresentInfo& p = *f.presentation;
            put<std::uint8_t>(out, static_cast<std::uint8_t>(p.mode));
            put<std::int8_t>(out, static_cast<std::int8_t>(p.syncInterval ? *p.syncInterval : -1));
            put<std::uint8_t>(out, static_cast<std::uint8_t>(p.allowsTearing ? (*p.allowsTearing ? 1 : 0) : 2));
            put<std::uint8_t>(out, p.flags ? 1 : 0);
            if (p.flags) put<std::uint32_t>(out, *p.flags);
        }
        // Added after the present information, so older records read as before.
        if (f.pcLatencyMs) put<float>(out, static_cast<float>(*f.pcLatencyMs));
        if (f.hybridPresent) put<std::uint8_t>(out, *f.hybridPresent ? 1 : 0);
    }
    return out;
}

std::string encodeChannelDefinition(std::uint32_t index, const ChannelKey& key) {
    std::string out;
    put<std::uint32_t>(out, index);
    put<std::uint8_t>(out, static_cast<std::uint8_t>(key.scope));
    putString(out, key.entityId, 256);
    putString(out, key.metric, 128);
    putString(out, key.unit, 64);
    putString(out, key.source, 64);
    return out;
}

std::string encodeSensor(std::uint32_t channel, const SensorSample& s) {
    std::string out;
    put<std::uint32_t>(out, channel);
    put<std::int64_t>(out, s.intervalStart.value);
    put<std::int64_t>(out, s.intervalEnd.value);
    put<std::uint8_t>(out, static_cast<std::uint8_t>(s.status));
    // A value is stored only for an ok status; any other status carries no number (never 0).
    const bool hasValue = s.status == MetricStatus::Ok && s.value.has_value();
    put<std::uint8_t>(out, hasValue ? 1 : 0);
    if (hasValue) put<double>(out, *s.value);
    putString(out, s.reason, 512);
    return out;
}

std::string encodeEvent(std::int64_t atNs, std::string_view kind, const nlohmann::json& detail) {
    std::string out;
    put<std::int64_t>(out, atNs);
    putString(out, kind, 96);
    std::string dump = detail.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
    if (dump.size() > 4096) dump = nlohmann::json{{"truncated", true}}.dump();
    putString(out, dump, 4096);
    return out;
}

Result<std::pair<std::uint32_t, StreamKey>> decodeStreamDefinition(std::string_view body) {
    Reader r(body);
    std::uint32_t idx = 0;
    StreamKey k;
    std::uint8_t dom = 0;
    if (!r.get(idx) || !r.get(k.pid) || !r.get(k.creationFiletime) || !r.get(dom) || !r.getString(k.swapchainKey) || !r.atEnd() ||
        dom > static_cast<std::uint8_t>(FrameDomain::Generated))
        return corrupt("stream definition");
    k.domain = static_cast<FrameDomain>(dom);
    return std::make_pair(idx, std::move(k));
}

Result<DecodedFrame> decodeFrame(std::string_view body) {
    Reader r(body);
    DecodedFrame f;
    std::uint8_t ft = 0, oc = 0, mask = 0;
    if (!r.get(f.stream) || !r.get(f.providerSequence) || !r.get(f.elapsedNs) || !r.get(f.qpcTicks) || !r.get(f.durationMs) ||
        !r.get(ft) || !r.get(oc) || !r.get(mask) || ft > static_cast<std::uint8_t>(FrameType::Unknown) ||
        oc > static_cast<std::uint8_t>(DisplayOutcome::Unknown))
        return corrupt("frame");
    f.frameType = static_cast<FrameType>(ft);
    f.outcome = static_cast<DisplayOutcome>(oc);
    double v = 0;
    if (mask & 1) { if (!r.get(v)) return corrupt("frame"); f.cpuBusyMs = v; }
    if (mask & 2) { if (!r.get(v)) return corrupt("frame"); f.cpuWaitMs = v; }
    if (mask & 4) { if (!r.get(v)) return corrupt("frame"); f.gpuBusyMs = v; }
    if (mask & 8) { if (!r.get(v)) return corrupt("frame"); f.gpuWaitMs = v; }
    if (mask & 16) {
        std::uint8_t extended = 0;
        if (!r.get(extended)) return corrupt("frame");
        std::optional<double>* const fields[] = {&f.inPresentApiMs, &f.untilDisplayedMs, &f.gpuLatencyMs, &f.gpuTimeMs,
                                                 &f.animationErrorMs};
        for (int i = 0; i < 5; ++i) {
            if (!(extended & (1u << i))) continue;
            float x = 0;
            if (!r.get(x)) return corrupt("frame");
            *fields[i] = x;
        }
        if (extended & 32) {
            std::uint8_t mode = 0, tearing = 0, hasFlags = 0;
            std::int8_t sync = 0;
            if (!r.get(mode) || !r.get(sync) || !r.get(tearing) || !r.get(hasFlags) ||
                mode > static_cast<std::uint8_t>(PresentModeKind::Other) || tearing > 2 || hasFlags > 1)
                return corrupt("frame");
            PresentInfo p;
            p.mode = static_cast<PresentModeKind>(mode);
            if (sync >= 0) p.syncInterval = sync;
            if (tearing < 2) p.allowsTearing = tearing == 1;
            if (hasFlags) {
                std::uint32_t flags = 0;
                if (!r.get(flags)) return corrupt("frame");
                p.flags = flags;
            }
            f.presentation = p;
        }
        if (extended & 64) {
            float latency = 0;
            if (!r.get(latency)) return corrupt("frame");
            f.pcLatencyMs = latency;
        }
        if (extended & 128) {
            std::uint8_t hybrid = 0;
            if (!r.get(hybrid) || hybrid > 1) return corrupt("frame");
            f.hybridPresent = hybrid == 1;
        }
    }
    if (!r.atEnd()) return corrupt("frame");
    return f;
}

Result<std::pair<std::uint32_t, ChannelKey>> decodeChannelDefinition(std::string_view body) {
    Reader r(body);
    std::uint32_t idx = 0;
    ChannelKey k;
    std::uint8_t sc = 0;
    if (!r.get(idx) || !r.get(sc) || !r.getString(k.entityId) || !r.getString(k.metric) || !r.getString(k.unit) ||
        !r.getString(k.source) || !r.atEnd() || sc > static_cast<std::uint8_t>(MetricScope::Thread))
        return corrupt("channel definition");
    k.scope = static_cast<MetricScope>(sc);
    return std::make_pair(idx, std::move(k));
}

Result<DecodedSensor> decodeSensor(std::string_view body) {
    Reader r(body);
    DecodedSensor s;
    std::uint8_t st = 0, has = 0;
    if (!r.get(s.channel) || !r.get(s.startNs) || !r.get(s.endNs) || !r.get(st) || !r.get(has) ||
        st > static_cast<std::uint8_t>(MetricStatus::Ambiguous) || has > 1)
        return corrupt("sensor sample");
    s.status = static_cast<MetricStatus>(st);
    if (has) {
        double v = 0;
        if (!r.get(v)) return corrupt("sensor sample");
        s.value = v;
    }
    if (!r.getString(s.reason) || !r.atEnd() || (s.status == MetricStatus::Ok) != s.value.has_value() || s.endNs < s.startNs)
        return corrupt("sensor sample");
    return s;
}

Result<DecodedEvent> decodeEvent(std::string_view body) {
    Reader r(body);
    DecodedEvent e;
    std::string dump;
    if (!r.get(e.atNs) || !r.getString(e.kind) || !r.getString(dump) || !r.atEnd()) return corrupt("event");
    e.detail = nlohmann::json::parse(dump, nullptr, false);
    if (e.detail.is_discarded()) e.detail = nlohmann::json::object();
    return e;
}

// ---- writer ----
Result<BlockWriter> BlockWriter::create(const std::filesystem::path& file, FileKind kind) {
    BlockWriter w;
    w.file_.reset(CreateFileW(file.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr));
    if (!w.file_) return win32(GetLastError(), "create spool file");
    std::string header(kFileMagic, 8);
    put<std::uint32_t>(header, static_cast<std::uint32_t>(kind));
    put<std::uint32_t>(header, kVersion);
    DWORD n = 0;
    if (!WriteFile(w.file_.get(), header.data(), static_cast<DWORD>(header.size()), &n, nullptr) || n != header.size())
        return win32(GetLastError(), "write spool header");
    w.written_ = static_cast<std::int64_t>(header.size());
    w.pending_.reserve(kBlockPayloadMax);
    return w;
}

Status BlockWriter::writeBlock() {
    if (pending_.empty()) return Ok();
    std::string block;
    block.reserve(kBlockHeaderSize + pending_.size());
    put<std::uint32_t>(block, kBlockMagic);
    put<std::uint32_t>(block, static_cast<std::uint32_t>(pending_.size()));
    put<std::uint32_t>(block, crc32(pending_.data(), pending_.size()));
    put<std::uint32_t>(block, nextIndex_);
    block += pending_;
    DWORD n = 0;
    if (!WriteFile(file_.get(), block.data(), static_cast<DWORD>(block.size()), &n, nullptr) || n != block.size()) {
        const DWORD e = GetLastError();
        // A partial write leaves a torn tail the reader will discard; nothing more is appended after a failure.
        return win32(e == ERROR_SUCCESS ? ERROR_WRITE_FAULT : e, "write spool block");
    }
    written_ += static_cast<std::int64_t>(block.size());
    ++nextIndex_;
    pending_.clear();
    return Ok();
}

Status BlockWriter::append(std::uint8_t recordTag, std::string_view body) {
    const std::size_t need = 3 + body.size();
    if (need > kRecordMax) return makeError(ErrorCode::InvalidArgument, Subsystem::Capture, "A spool record is too large.", std::to_string(need));
    if (pending_.size() + need > kBlockPayloadMax) LUDORIS_CHECK(writeBlock());
    pending_.push_back(static_cast<char>(recordTag));
    put<std::uint16_t>(pending_, static_cast<std::uint16_t>(body.size()));
    pending_.append(body.data(), body.size());
    return Ok();
}

Status BlockWriter::flush(bool sync) {
    LUDORIS_CHECK(writeBlock());
    if (sync && !FlushFileBuffers(file_.get())) return win32(GetLastError(), "flush spool file");
    return Ok();
}

// ---- reader ----
Result<ScanInfo> scan(const std::filesystem::path& file, FileKind expected, const RecordFn& fn) {
    UniqueHandle h(CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr));
    if (!h) {
        const DWORD e = GetLastError();
        return makeError(e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND ? ErrorCode::NotFound : ErrorCode::IoError, Subsystem::Capture,
                         "The capture spool could not be opened.", "Win32 error " + std::to_string(e));
    }
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(h.get(), &size)) return win32(GetLastError(), "size spool file");
    ScanInfo info;
    info.fileSize = size.QuadPart;

    auto readExact = [&](void* dst, std::size_t n) {
        DWORD got = 0;
        return ReadFile(h.get(), dst, static_cast<DWORD>(n), &got, nullptr) && got == n;
    };

    char header[kFileHeaderSize];
    if (info.fileSize < static_cast<std::int64_t>(kFileHeaderSize) || !readExact(header, kFileHeaderSize) ||
        std::memcmp(header, kFileMagic, 8) != 0)
        return makeError(ErrorCode::IntegrityError, Subsystem::Capture, "The capture spool header is invalid.", "bad file magic");
    std::uint32_t kind = 0, version = 0;
    std::memcpy(&kind, header + 8, 4);
    std::memcpy(&version, header + 12, 4);
    if (kind != static_cast<std::uint32_t>(expected) || version != kVersion)
        return makeError(ErrorCode::IntegrityError, Subsystem::Capture, "The capture spool is of an unexpected kind or version.", "kind/version mismatch");
    info.validBytes = kFileHeaderSize;

    std::string payload;
    std::uint32_t expectIndex = 0;
    while (info.validBytes < info.fileSize) {
        const std::int64_t remaining = info.fileSize - info.validBytes;
        if (remaining < static_cast<std::int64_t>(kBlockHeaderSize)) { info.tornTail = true; info.tornReason = "truncated"; break; }
        char bh[kBlockHeaderSize];
        if (!readExact(bh, kBlockHeaderSize)) { info.tornTail = true; info.tornReason = "truncated"; break; }
        std::uint32_t magic = 0, len = 0, crc = 0, index = 0;
        std::memcpy(&magic, bh, 4);
        std::memcpy(&len, bh + 4, 4);
        std::memcpy(&crc, bh + 8, 4);
        std::memcpy(&index, bh + 12, 4);
        if (magic != kBlockMagic) { info.tornTail = true; info.tornReason = "bad_magic"; break; }
        if (len == 0 || len > kBlockPayloadMax) { info.tornTail = true; info.tornReason = "bad_length"; break; }
        if (remaining < static_cast<std::int64_t>(kBlockHeaderSize + len)) { info.tornTail = true; info.tornReason = "truncated"; break; }
        payload.resize(len);
        if (!readExact(payload.data(), len)) { info.tornTail = true; info.tornReason = "truncated"; break; }
        if (crc32(payload.data(), payload.size()) != crc) { info.tornTail = true; info.tornReason = "bad_crc"; break; }
        if (index != expectIndex) { info.tornTail = true; info.tornReason = "bad_index"; break; }

        // Walk the records first so a malformed block is rejected as a whole.
        std::size_t pos = 0;
        std::vector<std::pair<std::uint8_t, std::string_view>> recs;
        bool good = true;
        while (pos < payload.size()) {
            if (payload.size() - pos < 3) { good = false; break; }
            const auto t = static_cast<std::uint8_t>(payload[pos]);
            std::uint16_t n = 0;
            std::memcpy(&n, payload.data() + pos + 1, 2);
            if (payload.size() - pos - 3 < n) { good = false; break; }
            recs.emplace_back(t, std::string_view(payload.data() + pos + 3, n));
            pos += 3 + n;
        }
        if (!good) { info.tornTail = true; info.tornReason = "bad_length"; break; }
        for (auto& [t, body] : recs) fn(t, body);
        info.records += static_cast<std::int64_t>(recs.size());
        info.validBytes += static_cast<std::int64_t>(kBlockHeaderSize + len);
        ++info.blocks;
        ++expectIndex;
    }
    return info;
}

}  // namespace ludoris::capture::spool
