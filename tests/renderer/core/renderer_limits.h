#pragma once
// Hard limits of the test renderer. Every user-supplied number is clamped into these ranges (with a note on stderr).
#include <cstddef>
#include <cstdint>

namespace ludoris::renderer::limits {

inline constexpr int kMinWindow = 64;
inline constexpr int kMaxWidth = 7680;
inline constexpr int kMaxHeight = 4320;
inline constexpr int kDefaultWidth = 1280;
inline constexpr int kDefaultHeight = 720;
inline constexpr int kMinRenderTarget = 16;      // smallest offscreen side after --render-scale
inline constexpr double kMinRenderScale = 0.25;
inline constexpr double kMaxRenderScale = 2.0;
inline constexpr double kMaxCapFps = 1000.0;     // 0 = uncapped
inline constexpr double kMinDurationS = 0.5;
inline constexpr double kMaxDurationS = 1800.0;
inline constexpr double kDefaultDurationS = 10.0;
inline constexpr std::int64_t kMaxGpuLoad = 1'000'000;  // ALU-loop iterations per pixel
inline constexpr double kMaxPixelIterationsPerDraw = 4.0e10;  // one load draw is split so no single draw runs long (TDR safety)
inline constexpr double kMaxCpuWorkMs = 1000.0;
inline constexpr int kMaxWorkerThreads = 64;
inline constexpr double kWorkerTickMs = 20.0;    // a worker burns worker_load_ms out of every tick (so load = ms/20)
inline constexpr double kMaxHitchMs = 2000.0;
inline constexpr double kMaxEventTimeS = 1800.0;
inline constexpr std::size_t kMaxHitches = 128;
inline constexpr std::size_t kMaxBursts = 64;
inline constexpr std::uint32_t kMaxBurstMb = 512;        // also the fixture size cap
inline constexpr double kMaxChurnMbPerSec = 2048.0;
inline constexpr double kMaxRetainMbPerMin = 4096.0;
inline constexpr double kMaxRetainCapMb = 1024.0;        // 1 GiB
inline constexpr double kMaxArenaReserveMb = 4096.0;     // address space only; committed memory stays under kMaxRetainCapMb
inline constexpr double kMaxArenaCommitMbPerSec = 1024.0;
inline constexpr std::int64_t kMaxRuntimeShaders = 512;
inline constexpr std::size_t kMaxPhases = 64;
inline constexpr double kMinPhaseDurationS = 0.1;
inline constexpr std::size_t kMaxNameLength = 32;
inline constexpr std::size_t kMaxScenarioBytes = 256 * 1024;

}  // namespace ludoris::renderer::limits
