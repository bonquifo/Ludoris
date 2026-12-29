#pragma once
// Parsers for the renderer's small option grammars. Out-of-range numbers are clamped (a note is appended);
// malformed text is an InvalidArgument error. No Win32 or D3D here.
#include "domain/result.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace ludoris::renderer {

struct Hitch {
    double tS = 0;  // seconds since the start of the run
    double ms = 0;  // busy-spin duration
    bool operator==(const Hitch&) const = default;
};

struct IoBurst {
    double tS = 0;
    std::uint32_t mb = 0;  // MiB read with unbuffered I/O
    bool operator==(const IoBurst&) const = default;
};

struct AllocSpec {
    enum class Kind { None, Churn, Retain, Arena };
    Kind kind = Kind::None;
    double mbPerSec = 0;  // churn: allocate+touch+free rate
    double mbPerMin = 0;  // retain: growth rate
    double capMb = 0;     // retain: stop growing here
    double reserveMb = 0;       // arena: reserved once, up front
    double commitMbPerSec = 0;  // arena: committed and touched in steps
    bool operator==(const AllocSpec&) const = default;
};

// Pixel shaders compiled while running, so the driver has something new to store.
struct RuntimeShaders {
    int count = 0;
    double atS = 0;
    bool operator==(const RuntimeShaders&) const = default;
};

using Notes = std::vector<std::string>;

// Strict number parsing: the whole string must be a finite number.
Result<double> parseDouble(std::string_view text, std::string_view what);
Result<std::int64_t> parseInt(std::string_view text, std::string_view what);
Result<std::uint64_t> parseUnsigned(std::string_view text, std::string_view what);
Result<std::uint64_t> parseHex64(std::string_view text, std::string_view what);

double clampNoted(double value, double lo, double hi, std::string_view what, Notes& notes);
std::int64_t clampNotedInt(std::int64_t value, std::int64_t lo, std::int64_t hi, std::string_view what, Notes& notes);

// "<t_s>:<ms>,<t_s>:<ms>"  (sorted by time; at most limits::kMaxHitches kept)
Result<std::vector<Hitch>> parseHitchList(std::string_view text, Notes& notes);
// "<t_s>:<MB>,..."         (sorted by time; at most limits::kMaxBursts kept)
Result<std::vector<IoBurst>> parseBurstList(std::string_view text, Notes& notes);
// "churn:<MBps>" | "retain:<MB_per_min>:<cap_MB>" | "arena:<reserve_MB>:<commit_MB_per_s>" | "none"
Result<AllocSpec> parseAllocSpec(std::string_view text, Notes& notes);
// "<n>@<t_s>"
Result<RuntimeShaders> parseRuntimeShaders(std::string_view text, Notes& notes);

// Builders used by both the CLI and the scenario JSON (value already numeric).
Hitch makeHitch(double tS, double ms, Notes& notes);
IoBurst makeBurst(double tS, double mb, Notes& notes);

// Loop iterations of one load draw so that no single draw exceeds the pixel-iteration budget.
std::int64_t gpuLoadChunk(std::int64_t pixels);

}  // namespace ludoris::renderer
