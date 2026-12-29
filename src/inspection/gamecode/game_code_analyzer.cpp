#include "game_code_analyzer.h"

#include "../../platform/sha256.h"
#include "../../platform/text.h"
#include "../byte_source.h"
#include "../pe_parser.h"
#include "code_findings.h"
#include "il2cpp_calls.h"
#include "symbol_names.h"

#include <algorithm>
#include <array>

namespace ludoris::inspection::gamecode {

namespace fs = std::filesystem;

namespace {

using Clock = std::chrono::steady_clock;

// A failure that says nothing about one file: stop, rather than try the next.
bool endsTheAnalysis(const Error& e, std::stop_token stop) {
    return stop.stop_requested() || e.code == ErrorCode::Canceled || e.code == ErrorCode::Unavailable ||
           (e.code == ErrorCode::IntegrityError && e.remediation.find("ZIP") != std::string::npos);
}

nlohmann::json fileDetail(const fs::path& file, const std::string& sha256) {
    std::error_code ec;
    const auto size = fs::file_size(file, ec);
    return {{"name", pathToUtf8(file.filename())}, {"sha256", sha256}, {"bytes", ec ? nlohmann::json(nullptr) : nlohmann::json(size)}};
}

struct Job {
    const GameCodeOptions& options;
    IReaRunner& runner;
    const fs::path folder;
    std::stop_token stop;
    Clock::time_point deadline;
    const CodeRules& rules = CodeRules::embedded();
    DeepOutcome outcome;
    nlohmann::json files = nlohmann::json::array();
    std::optional<fs::path> namesDir;   // Ludoris's cache, for function names

    std::chrono::milliseconds timeFor() const {
        const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - Clock::now());
        return std::max(std::chrono::milliseconds(0), std::min(left, options.perFile));
    }
    std::string relative(const fs::path& file) const { return pathToUtf8(file.lexically_relative(folder)); }

    void report(const CodeGraph& graph, const FindingsInput& input) {
        CodeFindings found = findCodeFacts(graph, rules, input);
        outcome.evidence = std::move(found.evidence);
        for (auto& n : found.notes) outcome.notes.push_back(std::move(n));
        outcome.details["counts"] = std::move(found.counts);
        outcome.details["scrambled"] = found.scrambled;
    }

    Status managed(const CodeLayout& layout) {
        const bool xna = layout.kind == CodeKind::DotNet;
        const std::array<std::string_view, 3> sections{"types", "call_edges", "methods"};
        ManagedGraphBuilder builder;
        FindingsInput input;
        input.engine = xna ? Engine::Xna : Engine::Unity;
        std::optional<Error> lastError;
        std::size_t unread = 0;
        for (const fs::path& file : layout.assemblies) {
            const std::string name = safeName(pathToUtf8(file.filename()));
            if (timeFor().count() == 0) {
                ++unread;
                continue;
            }
            LUDORIS_TRY(hash, sha256FileHex(file, stop));
            ManagedRequest request{file, hash.value(), timeFor()};
            request.withMethods = xna;
            builder.beginFile(name);
            auto read = readReaReport(runner, request, std::span(sections).first(xna ? 3 : 2),
                                      [&](std::string_view section, const nlohmann::json& e) { builder.add(section, e); }, stop);
            if (!read) {
                builder.discardFile();
                if (endsTheAnalysis(read.error(), stop)) return read.error();
                lastError = read.error();
                outcome.notes.push_back(name + ": " + read.error().userMessage);
                outcome.analysisIncomplete = true;
                continue;
            }
            builder.endFile();
            input.relativePaths.push_back(relative(file));
            files.push_back(fileDetail(file, hash.value()));
            if (read.value().incomplete) {
                outcome.notes.push_back(name + " could only be read in part, or holds no code.");
                outcome.analysisIncomplete = true;
            }
        }
        if (unread) {
            outcome.notes.push_back(std::to_string(unread) + " files were not read: the analysis reached its time limit.");
            outcome.analysisIncomplete = true;
        }
        if (files.empty()) {
            if (lastError) return *lastError;
            return makeError(ErrorCode::Timeout, Subsystem::Inspection, "Reading this game's code took too long and was stopped.");
        }
        report(builder.finish(), input);
        outcome.details["codeFiles"] = {{"read", files.size()}, {"total", layout.assemblies.size() + layout.leftOut}};
        return Ok();
    }

    Status il2cpp(const CodeLayout& layout) {
        auto binary = BoundedFileReader::open(layout.binary);
        if (!binary) return binary.error();
        auto pe = parsePe(*binary.value());
        if (!pe) return pe.error();
        if (!pe.value().protectorMarkers.empty())
            return makeError(ErrorCode::Unsupported, Subsystem::Inspection,
                             "GameAssembly.dll shows packer or protector markers, so its code is not read.");
        LUDORIS_TRY(metadataHash, sha256FileHex(layout.metadata, stop));
        LUDORIS_TRY(binaryHash, sha256FileHex(layout.binary, stop));
        files.push_back(fileDetail(layout.binary, binaryHash.value()));
        files.push_back(fileDetail(layout.metadata, metadataHash.value()));

        const std::array<std::string_view, 4> sections{"images", "types", "methods", "method_addresses"};
        Il2cppProgram program;
        const auto collect = [&](std::string_view section, const nlohmann::json& e) { program.add(section, e); };
        Il2cppRequest request{layout.metadata, layout.binary, metadataHash.value(), binaryHash.value(), true, timeFor()};
        auto read = readReaReport(runner, request, sections, collect, stop);
        bool namesOnly = false;
        if (!read) {
            if (read.error().code != ErrorCode::LimitExceeded) return read.error();
            program = {};
            request.link = false;
            request.timeout = timeFor();
            read = readReaReport(runner, request, sections, collect, stop);
            if (!read) return read.error();
            namesOnly = true;
        }

        CallMap calls;
        if (!namesOnly) {
            auto scan = scanCalls(*binary.value(), pe.value(), program.gameFunctionStarts(), program.functionStarts(), stop);
            if (!scan) {
                if (scan.error().code == ErrorCode::Canceled) return scan.error();
                namesOnly = true;
                outcome.notes.push_back("The calls between functions could not be read: " + scan.error().userMessage);
            } else {
                calls = std::move(scan.value().calls);
                outcome.details["functionsScanned"] = scan.value().functions;
                outcome.details["functionsWithoutBounds"] = scan.value().withoutBounds;
            }
        } else {
            outcome.notes.push_back("The calls between functions could not be read: the report about them is too large.");
        }

        // Names by address, for the processor samples of a later detailed recording.
        if (namesDir) {
            std::map<std::uint32_t, std::string> names;
            for (const auto& m : program.methods)
                if (m.rva && m.type < program.types.size())
                    names.emplace(*m.rva, safeName(program.types[m.type].name) + "." + safeName(m.name));
            writeFunctionNames(*namesDir, codeFileKey(layout.binary), names);
        }

        const CodeGraph graph = buildIl2cppGraph(program, rules, calls);
        if (namesOnly || read.value().incomplete) outcome.analysisIncomplete = true;
        if (namesOnly) {
            outcome.notes.push_back("Only the number of classes and functions is shown.");
            outcome.details["counts"] = {{"classes", graph.classNames.size()}, {"functions", graph.nodes.size()}};
            return Ok();
        }
        FindingsInput input;
        input.il2cpp = true;
        input.relativePaths = {relative(layout.binary)};
        report(graph, input);
        return Ok();
    }
};

}  // namespace

MetricStatus GameCodeAnalyzer::capabilityStatus(const fs::path& executable, std::string& reason) const {
    if (detectCodeLayout(executable).kind == CodeKind::Native) {
        if (native_) return native_->capabilityStatus(executable, reason);
        reason = "Deeper analysis is not available for this program.";
        return MetricStatus::Unsupported;
    }
    if (!options_.runner) {
        if (auto found = discoverRea(options_.appDirectory); !found) {
            reason = found.error().userMessage + " " + found.error().remediation;
            return MetricStatus::Unsupported;
        }
    }
    reason.clear();
    return MetricStatus::Ok;
}

Result<DeepOutcome> GameCodeAnalyzer::analyze(const fs::path& executable, const std::string& sha256, std::stop_token stop) {
    if (options_.isRunning && options_.isRunning(executable))
        return makeError(ErrorCode::Deferred, Subsystem::Inspection,
                         "The game is running. Close it, then run the analysis again.", {}, true);
    const CodeLayout layout = detectCodeLayout(executable);
    if (layout.kind == CodeKind::Native) {
        if (native_) return native_->analyze(executable, sha256, stop);
        return makeError(ErrorCode::Unsupported, Subsystem::Inspection, "Deeper analysis is not available for this program.");
    }

    std::unique_ptr<NodeReaRunner> shipped;
    IReaRunner* runner = options_.runner;
    std::string reader;
    if (!runner) {
        LUDORIS_TRY(install, discoverRea(options_.appDirectory));
        reader = "REA " + install.value().reaVersion + " on Node.js " + install.value().nodeVersion;
        shipped = std::make_unique<NodeReaRunner>(root_, std::move(install.value()));
        runner = shipped.get();
    }

    Job job{options_, *runner, executable.parent_path(), stop, Clock::now() + options_.budget};
    job.namesDir = root_.dir(storage::Dir::Cache);
    job.outcome.details = {{"kind", codeKindName(layout.kind)}, {"reader", reader}, {"rulesVersion", job.rules.version()}};
    job.outcome.notes = layout.notes;
    if (layout.kind == CodeKind::UnityIl2cpp) {
        LUDORIS_CHECK(job.il2cpp(layout));
    } else {
        LUDORIS_CHECK(job.managed(layout));
    }
    job.outcome.details["files"] = std::move(job.files);
    return std::move(job.outcome);
}

}  // namespace ludoris::inspection::gamecode
