#pragma once
// B3.7: the on-disk spool format. A spool file is an append-only sequence of CRC32-protected blocks (each at most 64 KiB)
// holding length-prefixed records. A torn or corrupted tail (power loss, killed process) is detected by the CRC and the
// block sequence number; everything before it stays readable.
//
//   file   := header block*
//   header := "LDSPOOL1" kind:u32 version:u32                          (16 bytes)
//   block  := magic:u32 payloadLen:u32 crc32(payload):u32 index:u32 payload   (index counts from 0)
//   record := tag:u8 length:u16 bytes[length]                          (never spans blocks)
#include "../domain/dto/capture.h"
#include "../domain/result.h"
#include "../platform/win_handle.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace ludoris::capture::spool {

inline constexpr std::size_t kBlockSize = 64 * 1024;
inline constexpr std::size_t kBlockHeaderSize = 16;
inline constexpr std::size_t kBlockPayloadMax = kBlockSize - kBlockHeaderSize;
inline constexpr std::size_t kFileHeaderSize = 16;
inline constexpr std::size_t kRecordMax = 8 * 1024;       // one record, tag and length included, is far below a block
inline constexpr std::uint32_t kVersion = 1;

enum class FileKind : std::uint32_t { Frames = 1, Sensors = 2, Events = 3 };

std::uint32_t crc32(const void* data, std::size_t size, std::uint32_t seed = 0);

// ---- record codecs (little-endian, fixed layout) ----
namespace tag {
inline constexpr std::uint8_t kDefinition = 1;   // stream (frames) / channel (sensors) definition
inline constexpr std::uint8_t kData = 2;         // a frame / a sensor sample / an event
}

struct StreamKey {
    std::uint32_t pid = 0;
    std::int64_t creationFiletime = 0;
    std::string swapchainKey;
    FrameDomain domain = FrameDomain::AppFrame;
    bool operator==(const StreamKey&) const = default;
};
std::string streamKeyText(const StreamKey& k);        // canonical map key

struct DecodedFrame {
    std::uint32_t stream = 0;
    std::uint64_t providerSequence = 0;
    std::int64_t elapsedNs = 0;
    std::int64_t qpcTicks = 0;
    double durationMs = 0;
    FrameType frameType = FrameType::Unknown;
    DisplayOutcome outcome = DisplayOutcome::Unknown;
    std::optional<double> cpuBusyMs, cpuWaitMs, gpuBusyMs, gpuWaitMs;
    std::optional<double> inPresentApiMs, untilDisplayedMs, gpuLatencyMs, gpuTimeMs, animationErrorMs;
    std::optional<double> pcLatencyMs;
    std::optional<bool> hybridPresent;
    std::optional<PresentInfo> presentation;
};
struct ChannelKey {
    MetricScope scope = MetricScope::System;
    std::string entityId, metric, unit, source;
    bool operator==(const ChannelKey&) const = default;
};
std::string channelKeyText(const ChannelKey& k);
struct DecodedSensor {
    std::uint32_t channel = 0;
    std::int64_t startNs = 0;
    std::int64_t endNs = 0;
    MetricStatus status = MetricStatus::NotCollected;
    std::optional<double> value;
    std::string reason;
};
struct DecodedEvent {
    std::int64_t atNs = 0;
    std::string kind;
    nlohmann::json detail = nlohmann::json::object();
};

std::string encodeStreamDefinition(std::uint32_t index, const StreamKey& key);
std::string encodeFrame(std::uint32_t stream, const FrameSample& f);
std::string encodeChannelDefinition(std::uint32_t index, const ChannelKey& key);
std::string encodeSensor(std::uint32_t channel, const SensorSample& s);
std::string encodeEvent(std::int64_t atNs, std::string_view kind, const nlohmann::json& detail);

Result<std::pair<std::uint32_t, StreamKey>> decodeStreamDefinition(std::string_view body);
Result<DecodedFrame> decodeFrame(std::string_view body);
Result<std::pair<std::uint32_t, ChannelKey>> decodeChannelDefinition(std::string_view body);
Result<DecodedSensor> decodeSensor(std::string_view body);
Result<DecodedEvent> decodeEvent(std::string_view body);

// ---- block writer ----
class BlockWriter {
public:
    static Result<BlockWriter> create(const std::filesystem::path& file, FileKind kind);
    BlockWriter(BlockWriter&&) noexcept = default;
    BlockWriter& operator=(BlockWriter&&) noexcept = default;

    // Adds a record (tag + body). Writes a full block to the file when the pending one cannot take it.
    Status append(std::uint8_t recordTag, std::string_view body);
    // Writes the pending partial block and (optionally) flushes OS buffers to the disk.
    Status flush(bool sync);
    // Bytes in the file plus the pending block (what the file will hold after flush()).
    std::int64_t size() const { return written_ + static_cast<std::int64_t>(pending_.empty() ? 0 : kBlockHeaderSize + pending_.size()); }
    std::int64_t writtenBytes() const { return written_; }

private:
    BlockWriter() = default;
    Status writeBlock();
    UniqueHandle file_;
    std::string pending_;
    std::int64_t written_ = 0;
    std::uint32_t nextIndex_ = 0;
};

// ---- block reader ----
struct ScanInfo {
    std::int64_t fileSize = 0;
    std::int64_t validBytes = 0;       // header + all intact blocks
    std::int64_t blocks = 0;
    std::int64_t records = 0;
    bool tornTail = false;             // bytes after validBytes (incomplete or corrupted block)
    std::string tornReason;            // truncated | bad_magic | bad_crc | bad_index | bad_length
};

using RecordFn = std::function<void(std::uint8_t recordTag, std::string_view body)>;
// Reads a spool file. Errors only when the file cannot be opened or its header is invalid; a damaged tail is reported
// in ScanInfo, and every record of every intact block is passed to `fn` in order.
Result<ScanInfo> scan(const std::filesystem::path& file, FileKind expected, const RecordFn& fn);

}  // namespace ludoris::capture::spool
