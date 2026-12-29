#include "spec_parse.h"

#include "renderer_limits.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>

namespace ludoris::renderer {

namespace {

Error invalid(std::string message, std::string detail = {}) {
    return makeError(ErrorCode::InvalidArgument, Subsystem::Cli, std::move(message), std::move(detail));
}

std::string_view trim(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t')) s.remove_suffix(1);
    return s;
}

std::vector<std::string_view> split(std::string_view s, char sep) {
    std::vector<std::string_view> out;
    std::size_t start = 0;
    while (true) {
        const std::size_t pos = s.find(sep, start);
        if (pos == std::string_view::npos) {
            out.push_back(s.substr(start));
            break;
        }
        out.push_back(s.substr(start, pos - start));
        start = pos + 1;
    }
    return out;
}

std::string fmt(double v) {
    char buf[48];
    std::snprintf(buf, sizeof buf, "%g", v);
    return buf;
}

}  // namespace

Result<double> parseDouble(std::string_view text, std::string_view what) {
    text = trim(text);
    double v = 0;
    const auto [ptr, ec] = std::from_chars(text.data(), text.data() + text.size(), v);
    if (text.empty() || ec != std::errc{} || ptr != text.data() + text.size() || !std::isfinite(v))
        return invalid("invalid number for " + std::string(what), std::string(text));
    return v;
}

Result<std::int64_t> parseInt(std::string_view text, std::string_view what) {
    text = trim(text);
    std::int64_t v = 0;
    const auto [ptr, ec] = std::from_chars(text.data(), text.data() + text.size(), v);
    if (text.empty() || ec != std::errc{} || ptr != text.data() + text.size())
        return invalid("invalid integer for " + std::string(what), std::string(text));
    return v;
}

Result<std::uint64_t> parseUnsigned(std::string_view text, std::string_view what) {
    text = trim(text);
    std::uint64_t v = 0;
    const auto [ptr, ec] = std::from_chars(text.data(), text.data() + text.size(), v);
    if (text.empty() || ec != std::errc{} || ptr != text.data() + text.size())
        return invalid("invalid unsigned integer for " + std::string(what), std::string(text));
    return v;
}

Result<std::uint64_t> parseHex64(std::string_view text, std::string_view what) {
    text = trim(text);
    if (text.size() > 2 && text[0] == '0' && (text[1] == 'x' || text[1] == 'X')) text.remove_prefix(2);
    std::uint64_t v = 0;
    const auto [ptr, ec] = std::from_chars(text.data(), text.data() + text.size(), v, 16);
    if (text.empty() || ec != std::errc{} || ptr != text.data() + text.size())
        return invalid("invalid hex value for " + std::string(what), std::string(text));
    return v;
}

double clampNoted(double value, double lo, double hi, std::string_view what, Notes& notes) {
    const double c = std::clamp(value, lo, hi);
    if (c != value)
        notes.push_back(std::string(what) + " " + fmt(value) + " clamped to " + fmt(c) + " (allowed " + fmt(lo) + ".." + fmt(hi) + ")");
    return c;
}

std::int64_t clampNotedInt(std::int64_t value, std::int64_t lo, std::int64_t hi, std::string_view what, Notes& notes) {
    const std::int64_t c = std::clamp(value, lo, hi);
    if (c != value)
        notes.push_back(std::string(what) + " " + std::to_string(value) + " clamped to " + std::to_string(c) + " (allowed " +
                        std::to_string(lo) + ".." + std::to_string(hi) + ")");
    return c;
}

Hitch makeHitch(double tS, double ms, Notes& notes) {
    return Hitch{clampNoted(tS, 0.0, limits::kMaxEventTimeS, "hitch time", notes),
                 clampNoted(ms, 1.0, limits::kMaxHitchMs, "hitch duration (ms)", notes)};
}

IoBurst makeBurst(double tS, double mb, Notes& notes) {
    const double c = clampNoted(mb, 1.0, static_cast<double>(limits::kMaxBurstMb), "io burst size (MB)", notes);
    return IoBurst{clampNoted(tS, 0.0, limits::kMaxEventTimeS, "io burst time", notes), static_cast<std::uint32_t>(std::llround(c))};
}

Result<std::vector<Hitch>> parseHitchList(std::string_view text, Notes& notes) {
    std::vector<Hitch> out;
    if (trim(text).empty()) return invalid("--hitch needs \"<t_s>:<ms>,...\"");
    for (const auto item : split(text, ',')) {
        const auto parts = split(trim(item), ':');
        if (parts.size() != 2) return invalid("bad hitch entry (expected <t_s>:<ms>)", std::string(item));
        LUDORIS_TRY(t, parseDouble(parts[0], "hitch time"));
        LUDORIS_TRY(ms, parseDouble(parts[1], "hitch duration"));
        out.push_back(makeHitch(t.value(), ms.value(), notes));
    }
    std::stable_sort(out.begin(), out.end(), [](const Hitch& a, const Hitch& b) { return a.tS < b.tS; });
    if (out.size() > limits::kMaxHitches) {
        notes.push_back("hitch list truncated to " + std::to_string(limits::kMaxHitches) + " entries");
        out.resize(limits::kMaxHitches);
    }
    return out;
}

Result<std::vector<IoBurst>> parseBurstList(std::string_view text, Notes& notes) {
    std::vector<IoBurst> out;
    if (trim(text).empty()) return invalid("--io-burst needs \"<t_s>:<MB>,...\"");
    for (const auto item : split(text, ',')) {
        const auto parts = split(trim(item), ':');
        if (parts.size() != 2) return invalid("bad io-burst entry (expected <t_s>:<MB>)", std::string(item));
        LUDORIS_TRY(t, parseDouble(parts[0], "io burst time"));
        LUDORIS_TRY(mb, parseDouble(parts[1], "io burst size"));
        out.push_back(makeBurst(t.value(), mb.value(), notes));
    }
    std::stable_sort(out.begin(), out.end(), [](const IoBurst& a, const IoBurst& b) { return a.tS < b.tS; });
    if (out.size() > limits::kMaxBursts) {
        notes.push_back("io-burst list truncated to " + std::to_string(limits::kMaxBursts) + " entries");
        out.resize(limits::kMaxBursts);
    }
    return out;
}

Result<AllocSpec> parseAllocSpec(std::string_view text, Notes& notes) {
    const auto parts = split(trim(text), ':');
    AllocSpec spec;
    if (parts.size() == 1 && parts[0] == "none") return spec;
    if (parts[0] == "churn" && parts.size() == 2) {
        LUDORIS_TRY(rate, parseDouble(parts[1], "alloc churn MBps"));
        spec.kind = AllocSpec::Kind::Churn;
        spec.mbPerSec = clampNoted(rate.value(), 1.0, limits::kMaxChurnMbPerSec, "alloc churn (MB/s)", notes);
        return spec;
    }
    if (parts[0] == "retain" && parts.size() == 3) {
        LUDORIS_TRY(rate, parseDouble(parts[1], "alloc retain MB_per_min"));
        LUDORIS_TRY(cap, parseDouble(parts[2], "alloc retain cap_MB"));
        spec.kind = AllocSpec::Kind::Retain;
        spec.mbPerMin = clampNoted(rate.value(), 1.0, limits::kMaxRetainMbPerMin, "alloc retain (MB/min)", notes);
        spec.capMb = clampNoted(cap.value(), 1.0, limits::kMaxRetainCapMb, "alloc retain cap (MB)", notes);
        return spec;
    }
    if (parts[0] == "arena" && parts.size() == 3) {
        LUDORIS_TRY(reserve, parseDouble(parts[1], "alloc arena reserve_MB"));
        LUDORIS_TRY(rate, parseDouble(parts[2], "alloc arena commit_MB_per_s"));
        spec.kind = AllocSpec::Kind::Arena;
        spec.reserveMb = clampNoted(reserve.value(), 1.0, limits::kMaxArenaReserveMb, "alloc arena reserve (MB)", notes);
        spec.commitMbPerSec = clampNoted(rate.value(), 1.0, limits::kMaxArenaCommitMbPerSec, "alloc arena commit (MB/s)", notes);
        return spec;
    }
    return invalid("bad --alloc value (expected churn:<MBps>, retain:<MB_per_min>:<cap_MB>, arena:<reserve_MB>:<commit_MB_per_s> or none)",
                   std::string(text));
}

Result<RuntimeShaders> parseRuntimeShaders(std::string_view text, Notes& notes) {
    const auto parts = split(trim(text), '@');
    if (parts.size() != 2) return invalid("bad --runtime-shaders value (expected <n>@<t_s>)", std::string(text));
    LUDORIS_TRY(count, parseInt(parts[0], "runtime shader count"));
    LUDORIS_TRY(at, parseDouble(parts[1], "runtime shader time"));
    return RuntimeShaders{static_cast<int>(clampNotedInt(count.value(), 1, limits::kMaxRuntimeShaders, "runtime shader count", notes)),
                          clampNoted(at.value(), 0.0, limits::kMaxEventTimeS, "runtime shader time", notes)};
}

std::int64_t gpuLoadChunk(std::int64_t pixels) {
    if (pixels < 1) pixels = 1;
    const auto chunk = static_cast<std::int64_t>(limits::kMaxPixelIterationsPerDraw / static_cast<double>(pixels));
    return std::clamp<std::int64_t>(chunk, 1, limits::kMaxGpuLoad);
}

}  // namespace ludoris::renderer
