#include "frame_normalizer.h"

#include <algorithm>
#include <cctype>

namespace ludoris::capture::presentmon {

namespace {

constexpr std::size_t kPresentWindow = 8192;   // distinct presents remembered per stream for the display-instance collapse
constexpr std::size_t kDupWindow = 4096;       // exact-duplicate keys remembered per stream
constexpr std::uint64_t kEventEvery = 1000;    // repeated events are emitted for the first occurrence and then every Nth

std::string lowerTrim(std::string_view s) {
    std::string t = trimCell(s);
    std::transform(t.begin(), t.end(), t.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return t;
}

bool shouldEmit(std::uint64_t count) { return count == 1 || count % kEventEvery == 0; }

// A timing column used only for context: anything that is not a plausible number of milliseconds counts as not available.
constexpr double kMaxExtraMs = 60000.0;

std::optional<double> extraMs(const NumberCell& c, bool mayBeNegative = false) {
    if (c.kind != CellKind::Number) return std::nullopt;
    if (!(c.value <= kMaxExtraMs) || (mayBeNegative ? c.value < -kMaxExtraMs : c.value < 0.0)) return std::nullopt;
    return c.value;
}

PresentModeKind presentModeOf(std::string_view cell) {
    const std::string s = lowerTrim(cell);
    if (s.empty() || s == "na") return PresentModeKind::Unknown;
    if (s == "hardware: legacy flip") return PresentModeKind::HardwareLegacyFlip;
    if (s == "hardware: legacy copy to front buffer") return PresentModeKind::HardwareLegacyCopy;
    if (s == "hardware: independent flip") return PresentModeKind::HardwareIndependentFlip;
    if (s == "composed: flip") return PresentModeKind::ComposedFlip;
    if (s == "composed: copy with gpu gdi") return PresentModeKind::ComposedCopyGpuGdi;
    if (s == "composed: copy with cpu gdi") return PresentModeKind::ComposedCopyCpuGdi;
    if (s == "composed: composition atlas") return PresentModeKind::ComposedAtlas;
    if (s == "hardware composed: independent flip") return PresentModeKind::HardwareComposedIndependentFlip;
    return PresentModeKind::Other;
}

// PresentFlags is written in decimal or as 0x hex, depending on the PresentMon version.
std::optional<std::uint32_t> parseFlags(std::string_view cell) {
    std::string s = lowerTrim(cell);
    int base = 10;
    if (s.rfind("0x", 0) == 0) {
        s.erase(0, 2);
        base = 16;
    }
    if (s.empty() || s.size() > 10) return std::nullopt;
    std::uint64_t v = 0;
    for (char ch : s) {
        const int digit = ch >= '0' && ch <= '9' ? ch - '0' : (base == 16 && ch >= 'a' && ch <= 'f' ? ch - 'a' + 10 : -1);
        if (digit < 0) return std::nullopt;
        v = v * static_cast<unsigned>(base) + static_cast<unsigned>(digit);
    }
    if (v > 0xFFFFFFFFull) return std::nullopt;
    return static_cast<std::uint32_t>(v);
}

}  // namespace

void to_json(nlohmann::json& j, const IngestStats& s) {
    j = nlohmann::json{{"bytes_read", s.bytesRead},
                       {"rows_read", s.rowsRead},
                       {"parse_errors", s.parseErrors},
                       {"foreign_process_rows", s.foreignProcessRows},
                       {"duplicate_rows_dropped", s.duplicateRowsDropped},
                       {"presents_seen", s.presentsSeen},
                       {"dropped_presents", s.droppedPresents},
                       {"frames_app_frame", s.framesAppFrame},
                       {"frames_app_present", s.framesAppPresent},
                       {"frames_displayed", s.framesDisplayed},
                       {"invalid_durations", s.invalidDurations},
                       {"zero_as_missing", s.zeroAsMissing},
                       {"simulation_start_numeric", s.simulationStartNumeric},
                       {"simulation_start_nonzero", s.simulationStartNonzero},
                       {"qpc_regressions", s.qpcRegressions},
                       {"oversized_records", s.oversizedRecords},
                       {"discarded_tail_records", s.discardedTailRecords},
                       {"na_counts", s.naCounts},
                       {"layout", s.layout},
                       {"unused_columns", s.unusedColumns},
                       {"utf16_detected", s.utf16Detected}};
    j["schema_error"] = s.schemaError ? nlohmann::json(*s.schemaError) : nlohmann::json(nullptr);
}

FrameNormalizer::FrameNormalizer(NormalizerConfig config, FieldMap map, StreamRegistry& registry)
    : config_(std::move(config)), map_(std::move(map)), registry_(registry) {
    stats_.layout = std::string(layoutName(map_.layout));
    stats_.unusedColumns = map_.unknownColumns;
}

void FrameNormalizer::emitEvent(const char* kind, std::int64_t qpc, nlohmann::json detail) {
    if (!config_.sink) return;
    auto at = config_.clock.toElapsed(qpc);
    config_.sink->onEvent(CaptureEvent{kind, at ? at.value() : ElapsedNs{}, std::move(detail)});
}

void FrameNormalizer::rowError(const char* reason) {
    ++stats_.parseErrors;
    if (shouldEmit(stats_.parseErrors) && config_.sink) {
        const auto now = config_.clock.nowElapsed();
        config_.sink->onEvent(CaptureEvent{"csv_parse_error", now ? now.value() : ElapsedNs{},
                                           nlohmann::json{{"reason", reason}, {"count", stats_.parseErrors}}});
    }
}

void FrameNormalizer::onRow(const CsvStreamParser::Record& r) {
    ++stats_.rowsRead;
    if (r.size() != map_.columnCount) return rowError("column count differs from the header");

    const auto cell = [&](int column) -> std::string_view { return column == kNoColumn ? std::string_view{} : std::string_view(r[static_cast<std::size_t>(column)]); };
    const auto number = [&](int column, const char* name) -> NumberCell {
        if (column == kNoColumn) return NumberCell{};
        NumberCell c = parseNumberCell(cell(column));
        if (c.kind == CellKind::Missing) ++stats_.naCounts[name];
        return c;
    };

    const auto pidValue = parseUint64(cell(map_.processId));
    if (!pidValue || *pidValue > 0xFFFFFFFFull) return rowError("ProcessID is not a number");
    const auto pid = static_cast<std::uint32_t>(*pidValue);
    if (config_.target.pid != 0 && pid != config_.target.pid) {
        ++stats_.foreignProcessRows;
        return;
    }
    const std::string swapChain = lowerTrim(cell(map_.swapChain));
    if (swapChain.empty()) return rowError("SwapChainAddress is empty");
    const auto qpc = parseInt64(cell(map_.qpcTime));
    if (!qpc) return rowError("the QPC time column is not an integer");

    std::optional<std::uint64_t> presentId;
    if (map_.hasPresentId() && !isMissingCell(cell(map_.presentId))) {
        presentId = parseUint64(cell(map_.presentId));
        if (!presentId) return rowError("PresentId is not a number");
    }

    const NumberCell appStart = number(map_.betweenAppStart, "between_app_start");
    const NumberCell presents = number(map_.betweenPresents, "between_presents");
    const NumberCell displayChange = number(map_.betweenDisplayChange, "between_display_change");
    const NumberCell until = number(map_.untilDisplayed, "until_displayed");
    const NumberCell simulationStart = number(map_.betweenSimulationStart, "between_simulation_start");
    if (simulationStart.kind == CellKind::Number) {
        ++stats_.simulationStartNumeric;
        if (simulationStart.value != 0.0) ++stats_.simulationStartNonzero;
    }
    const NumberCell cpuBusy = number(map_.cpuBusy, "cpu_busy");
    const NumberCell cpuWait = number(map_.cpuWait, "cpu_wait");
    const NumberCell gpuBusy = number(map_.gpuBusy, "gpu_busy");
    const NumberCell gpuWait = number(map_.gpuWait, "gpu_wait");
    for (const NumberCell* c : {&appStart, &presents, &displayChange, &until, &cpuBusy, &cpuWait, &gpuBusy, &gpuWait})
        if (c->kind == CellKind::Invalid) return rowError("a duration cell is neither a number nor NA");

    // Display outcome. A dropped frame has no display time and no display change (PresentMon writes NA in both).
    const bool untilMissing = until.kind == CellKind::Missing;
    const bool changeMissing = map_.betweenDisplayChange == kNoColumn || displayChange.kind == CellKind::Missing;
    bool dropped = untilMissing && changeMissing;
    if (map_.droppedFlag != kNoColumn) {
        const NumberCell flag = parseNumberCell(cell(map_.droppedFlag));
        if (flag.kind == CellKind::Number) dropped = flag.value != 0.0;
    }
    DisplayOutcome outcome = DisplayOutcome::Unknown;
    if (dropped) {
        outcome = DisplayOutcome::Dropped;
    } else if (!untilMissing) {
        outcome = DisplayOutcome::Displayed;
    }

    const std::string streamKey = StreamRegistry::makeKey(pid, swapChain);
    auto& state = streams_[streamKey];
    if (!state) state = std::make_unique<StreamState>(config_.qpcToleranceTicks);

    // Exact duplicates: same present, same display time (and source/layer). They carry no information, drop and count.
    if (presentId) {
        StreamState::DupKey key{*presentId, *qpc, until.kind == CellKind::Number, until.kind == CellKind::Number ? until.value : 0.0,
                                trimCell(cell(map_.vidPnSourceId)), trimCell(cell(map_.layerIndex))};
        if (state->dups.count(key)) {
            ++stats_.duplicateRowsDropped;
            if (shouldEmit(stats_.duplicateRowsDropped))
                emitEvent("duplicate_rows_dropped", *qpc, nlohmann::json{{"stream", streamKey}, {"present_id", *presentId}, {"count", stats_.duplicateRowsDropped}});
            return;
        }
        state->dups.insert(key);
        state->dupOrder.push_back(std::move(key));
        if (state->dupOrder.size() > kDupWindow) {
            state->dups.erase(state->dupOrder.front());
            state->dupOrder.pop_front();
        }
    }

    // Is this the first row of its present? Without PresentId every row is its own present.
    bool newPresent = true;
    if (presentId) {
        const StreamState::PresentKey presentKey{*presentId, *qpc};
        newPresent = state->presents.insert(presentKey).second;
        if (newPresent) {
            state->presentOrder.push_back(presentKey);
            if (state->presentOrder.size() > kPresentWindow) {
                state->presents.erase(state->presentOrder.front());
                state->presentOrder.pop_front();
            }
        }
    }

    if (state->monitor.observe(*qpc)) {
        ++stats_.qpcRegressions;
        emitEvent("qpc_regression", *qpc, nlohmann::json{{"stream", streamKey}, {"segments", state->monitor.segments()}});
    }
    const auto elapsed = config_.clock.toElapsed(*qpc);
    if (!elapsed) return rowError("the QPC time could not be converted to elapsed time");

    ++sequence_;
    FrameSample base;
    base.session = config_.session;
    base.process = config_.target;
    base.process.pid = pid;
    base.swapchainKey = swapChain;
    // PresentId is 0 on every row of a real 2.6.1 capture; a zero id carries no identity, so the row counter stands in.
    base.providerSequence = (presentId && *presentId != 0) ? *presentId : sequence_;
    base.frameType = FrameType::Unknown;   // frame-type tracking is not enabled (PresentMon bug #758)
    base.qpcTicks = *qpc;
    base.elapsed = elapsed.value();
    base.displayOutcome = outcome;

    const auto validDuration = [&](const NumberCell& c) {
        if (c.kind != CellKind::Number) return false;   // NA: already counted as missing
        if (!(c.value > 0.0)) {
            ++stats_.invalidDurations;
            return false;
        }
        return true;
    };

    if (newPresent) {
        ++stats_.presentsSeen;
        if (dropped) ++stats_.droppedPresents;
        const std::string runtime = map_.presentRuntime == kNoColumn ? std::string() : std::string(trimCell(cell(map_.presentRuntime)));
        registry_.observePresent(pid, swapChain, runtime, *qpc, dropped);
        // Which runtime presented says something about the graphics library; noted once for each stream.
        if (!state->runtimeNoted && config_.sink && (runtime == "DXGI" || runtime == "D3D9" || runtime == "Other")) {
            state->runtimeNoted = true;
            config_.sink->onEvent(factEvent("present_runtime", elapsed.value(), {{"runtime", runtime}, {"stream", streamKey}}));
        }

        // PresentMon writes 0 for CPU/GPU values it could not compute, so a 0 means "not available" whenever the frame has no
        // start-to-start time (MsBetweenAppStart is 0 or NA). Every missing value stays nullopt, never 0.
        const bool frameTimeAbsent = appStart.kind != CellKind::Number || appStart.value == 0.0;
        const auto optional = [&](const NumberCell& c) -> std::optional<double> {
            if (c.kind != CellKind::Number) return std::nullopt;
            if (c.value < 0.0) {
                ++stats_.invalidDurations;
                return std::nullopt;
            }
            if (c.value == 0.0 && frameTimeAbsent) {
                ++stats_.zeroAsMissing;
                return std::nullopt;
            }
            return c.value;
        };
        base.cpuBusyMs = optional(cpuBusy);
        base.cpuWaitMs = optional(cpuWait);
        base.gpuBusyMs = optional(gpuBusy);
        base.gpuWaitMs = optional(gpuWait);

        // Values carried once per present, on its first application-domain sample.
        FrameSample carrier = base;
        carrier.inPresentApiMs = extraMs(number(map_.inPresentApi, "in_present_api"));
        carrier.untilDisplayedMs = extraMs(until);
        const auto gpuExtra = [&](int column, const char* name) -> std::optional<double> {
            const NumberCell c = number(column, name);
            if (c.kind == CellKind::Number && c.value == 0.0 && frameTimeAbsent) return std::nullopt;
            return extraMs(c);
        };
        carrier.gpuLatencyMs = gpuExtra(map_.gpuLatency, "gpu_latency");
        carrier.gpuTimeMs = gpuExtra(map_.gpuTime, "gpu_time");
        carrier.animationErrorMs = extraMs(number(map_.animationError, "animation_error"), true);
        carrier.pcLatencyMs = extraMs(number(map_.pcLatency, "pc_latency"));
        if (const auto hybrid = parseInt64(cell(map_.hybridPresent)); hybrid && (*hybrid == 0 || *hybrid == 1))
            carrier.hybridPresent = *hybrid == 1;
        if (map_.presentMode != kNoColumn || map_.syncInterval != kNoColumn) {
            PresentInfo info;
            info.mode = presentModeOf(cell(map_.presentMode));
            const auto sync = parseInt64(cell(map_.syncInterval));
            if (sync && *sync >= 0 && *sync <= 4) info.syncInterval = static_cast<std::int32_t>(*sync);
            const auto tearing = parseInt64(cell(map_.allowsTearing));
            if (tearing && (*tearing == 0 || *tearing == 1)) info.allowsTearing = *tearing == 1;
            info.flags = parseFlags(cell(map_.presentFlags));
            if (info.mode != PresentModeKind::Unknown || info.syncInterval || info.allowsTearing) carrier.presentation = info;
        }
        bool carried = false;
        const auto withExtras = [&](FrameSample s) {
            if (!carried) {
                s.inPresentApiMs = carrier.inPresentApiMs;
                s.untilDisplayedMs = carrier.untilDisplayedMs;
                s.gpuLatencyMs = carrier.gpuLatencyMs;
                s.gpuTimeMs = carrier.gpuTimeMs;
                s.animationErrorMs = carrier.animationErrorMs;
                s.pcLatencyMs = carrier.pcLatencyMs;
                s.hybridPresent = carrier.hybridPresent;
                s.presentation = carrier.presentation;
                carried = true;
            }
            return s;
        };

        if (map_.betweenAppStart != kNoColumn && validDuration(appStart)) {
            FrameSample s = base;
            s.domain = FrameDomain::AppFrame;
            s.duration = Milliseconds{appStart.value};
            ++stats_.framesAppFrame;
            if (config_.sink) config_.sink->onFrame(withExtras(std::move(s)));
        }
        if (map_.betweenPresents != kNoColumn && validDuration(presents)) {
            FrameSample s = base;
            s.domain = FrameDomain::AppPresent;
            s.duration = Milliseconds{presents.value};
            ++stats_.framesAppPresent;
            if (config_.sink) config_.sink->onFrame(withExtras(std::move(s)));
        }
    }

    if (outcome == DisplayOutcome::Displayed && map_.betweenDisplayChange != kNoColumn && validDuration(displayChange)) {
        FrameSample s = base;
        s.domain = FrameDomain::Displayed;
        s.duration = Milliseconds{displayChange.value};
        ++stats_.framesDisplayed;
        if (config_.sink) config_.sink->onFrame(std::move(s));
    }
}

// ---- PresentMonCsvIngest ------------------------------------------------------------------------------------------

void PresentMonCsvIngest::handleRecord(const CsvStreamParser::Record& record) {
    if (normalizer_) {
        normalizer_->onRow(record);
        return;
    }
    if (schemaError_) return;   // the header was rejected; keep draining without interpreting anything
    auto map = buildFieldMap(record);
    if (!map) {
        schemaError_ = map.error();
        return;
    }
    layout_ = std::string(layoutName(map.value().layout));
    unused_ = map.value().unknownColumns;
    normalizer_ = std::make_unique<FrameNormalizer>(config_, std::move(map).value(), registry_);
}

void PresentMonCsvIngest::feed(std::string_view bytes) {
    bytes_ += bytes.size();
    parser_.feed(bytes, [this](const CsvStreamParser::Record& r) { handleRecord(r); });
    publish();
}

void PresentMonCsvIngest::finish() {
    parser_.finish();
    publish();
}

void PresentMonCsvIngest::publish() {
    IngestStats s = normalizer_ ? normalizer_->stats() : IngestStats{};
    s.bytesRead = bytes_;
    s.oversizedRecords = parser_.oversizedRecords();
    s.discardedTailRecords = parser_.discardedTailRecords();
    s.utf16Detected = parser_.utf16Detected();
    s.schemaError = schemaError_;
    if (!normalizer_) {
        s.layout = layout_;
        s.unusedColumns = unused_;
    }
    std::lock_guard<std::mutex> lock(statsMutex_);
    published_ = std::move(s);
}

IngestStats PresentMonCsvIngest::stats() const {
    std::lock_guard<std::mutex> lock(statsMutex_);
    return published_;
}

bool PresentMonCsvIngest::failed() const {
    std::lock_guard<std::mutex> lock(statsMutex_);
    return published_.schemaError.has_value() || published_.utf16Detected;
}

}  // namespace ludoris::capture::presentmon
