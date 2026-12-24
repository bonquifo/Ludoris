#include "rea_runner.h"

#include "../../domain/uuid.h"
#include "../../platform/log.h"
#include "../../platform/owned_process.h"
#include "../../platform/sha256.h"
#include "../../platform/text.h"
#include "../../platform/uuid_gen.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <atomic>
#include <fstream>
#include <vector>

namespace ludoris::inspection {

extern const char* const kReaLockJson;

namespace fs = std::filesystem;

namespace {

constexpr const char* kExtractAgain = "Extract the whole Ludoris ZIP again.";

Error missing(const std::string& detail) {
    return makeError(ErrorCode::Unavailable, Subsystem::Inspection,
                     "The files that read game code are missing from this copy of Ludoris.", detail, false, kExtractAgain);
}

Error damaged(const std::string& detail) {
    return makeError(ErrorCode::IntegrityError, Subsystem::Inspection,
                     "The files that read game code are not the ones this copy of Ludoris was made with.", detail, false, kExtractAgain);
}

bool isFile(const fs::path& p) {
    std::error_code ec;
    return fs::is_regular_file(p, ec);
}

std::optional<nlohmann::json> readJson(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    if (!in) return std::nullopt;
    auto j = nlohmann::json::parse(in, nullptr, false);
    if (j.is_discarded()) return std::nullopt;
    return j;
}

std::string stringAt(const nlohmann::json& j, const char* pointer) {
    const nlohmann::json::json_pointer p(pointer);
    return j.contains(p) && j.at(p).is_string() ? j.at(p).get<std::string>() : std::string();
}

fs::path findHome(const fs::path& appDir) {
    const fs::path shipped = appDir / L"collectors" / L"REA";
    if (isFile(shipped / L"rea.lock.json")) return shipped;
    fs::path dir = appDir;
    for (int i = 0; i < 8 && !dir.empty(); ++i) {
        const fs::path candidate = dir / L"external" / L"rea";
        if (isFile(candidate / L"rea.lock.json")) return candidate;
        const fs::path parent = dir.parent_path();
        if (parent == dir) break;
        dir = parent;
    }
    return {};
}

// The path with links resolved: Node checks file rights against the path it ends up opening.
Result<fs::path> resolvedFile(const fs::path& p) {
    std::error_code ec;
    fs::path out = fs::canonical(p, ec);
    if (ec || !isFile(out))
        return makeError(ErrorCode::NotFound, Subsystem::Inspection, "A game file could not be opened for reading.", ec.message());
    return out;
}

// A fresh folder under the data folder's temporary directory, removed when the run is over, however it ends.
class WorkDir {
public:
    explicit WorkDir(const storage::DataRoot& root) : root_(root) {}
    WorkDir(const WorkDir&) = delete;
    WorkDir& operator=(const WorkDir&) = delete;
    ~WorkDir() {
        if (!owned_) return;
        for (int i = 0; i < 20; ++i) {   // handles of a just-killed process can linger for a moment
            if (root_.removeTree(*owned_)) return;
            Sleep(250);
        }
        logWarn("inspection", "could not remove the temporary analysis folder");
    }

    Status create() {
        LUDORIS_TRY(path, root_.resolve(root_.dir(storage::Dir::Tmp) / pathFromUtf8("rea-" + newUuid().toString())));
        LUDORIS_CHECK(root_.ensureDirectory(path.value()));
        owned_.emplace(path.value());
        return Ok();
    }
    const fs::path& path() const { return owned_->path(); }

private:
    const storage::DataRoot& root_;
    std::optional<storage::OwnedPath> owned_;
};

std::vector<std::wstring> childEnvironment(const fs::path& work) {
    wchar_t windows[MAX_PATH + 1];
    const UINT n = GetSystemWindowsDirectoryW(windows, MAX_PATH);
    const std::wstring systemRoot(windows, n <= MAX_PATH ? n : 0);
    std::vector<std::wstring> out{L"SystemRoot=" + systemRoot, L"PATH=" + systemRoot + L"\\System32", L"NO_UPDATE_NOTIFIER=1"};
    for (const wchar_t* name : {L"TEMP", L"TMP", L"HOME", L"USERPROFILE", L"APPDATA", L"LOCALAPPDATA"})
        out.push_back(std::wstring(name) + L"=" + work.wstring());
    return out;
}

}  // namespace

Result<ReaInstall> discoverRea(const fs::path& appDir) {
    const auto lock = nlohmann::json::parse(kReaLockJson, nullptr, false);
    if (lock.is_discarded()) return makeError(ErrorCode::Internal, Subsystem::Inspection, "The built-in REA description is unreadable.");

    ReaInstall install;
    install.home = findHome(appDir);
    if (install.home.empty()) return missing("no rea.lock.json under " + pathToUtf8(appDir));
    install.node = install.home / L"node.exe";
    install.script = install.home / L"package" / L"scripts" / L"rea.mjs";
    install.reaVersion = stringAt(lock, "/rea/version");
    install.nodeVersion = stringAt(lock, "/node/version");

    const auto installed = readJson(install.home / L"rea.lock.json");
    const auto package = readJson(install.home / L"package" / L"package.json");
    if (!installed || !package || !isFile(install.node) || !isFile(install.script)) return missing(pathToUtf8(install.home));
    if (stringAt(*installed, "/rea/version") != install.reaVersion || stringAt(*installed, "/node/version") != install.nodeVersion ||
        stringAt(*package, "/version") != install.reaVersion)
        return damaged("versions differ from " + install.reaVersion + " / " + install.nodeVersion);
    LUDORIS_TRY(hash, sha256FileHex(install.node, {}));
    if (hash.value() != stringAt(lock, "/node/exeSha256")) return damaged("node.exe has another SHA-256");
    return install;
}

Result<std::uint64_t> reaHeapMb(std::uint64_t freePhysicalBytes) {
    const std::uint64_t heap = std::min(kReaMaxHeapMb, (freePhysicalBytes >> 20) / 2);
    if (heap < kReaMinHeapMb)
        return makeError(ErrorCode::Unavailable, Subsystem::Inspection,
                         "There is not enough free memory to read this game's code. It needs about 4 GB free.",
                         std::to_string(freePhysicalBytes >> 20) + " MB free", true, "Close other programs and try again.");
    return heap;
}

struct NodeReaRunner::Command {
    std::vector<fs::path> inputs;
    std::vector<std::wstring> arguments;   // after the script
    std::chrono::milliseconds timeout;
};

Result<ReaRun> NodeReaRunner::run(const ManagedRequest& request, const Sink& sink, std::stop_token stop) {
    LUDORIS_TRY(assembly, resolvedFile(request.assembly));
    Command c;
    c.inputs = {assembly.value()};
    c.arguments = {L"inspect-managed-members", assembly.value().wstring(), L"--max-metadata-representation-bytes", L"4294967296",
                   L"--detail", L"complete", L"--json", L"--no-retain", L"--filter-output",
                   L"subject,operation,evidence_format,normalized_result.coverage,normalized_result.types,normalized_result.call_edges"};
    if (request.withMethods) c.arguments.back() += L",normalized_result.methods";
    c.timeout = request.timeout;
    return launch(c, sink, stop);
}

Result<ReaRun> NodeReaRunner::run(const Il2cppRequest& request, const Sink& sink, std::stop_token stop) {
    LUDORIS_TRY(metadata, resolvedFile(request.metadata));
    Command c;
    c.inputs = {metadata.value()};
    c.arguments = {L"inspect-il2cpp-metadata", metadata.value().wstring()};
    if (request.link) {
        LUDORIS_TRY(binary, resolvedFile(request.binary));
        c.inputs.push_back(binary.value());
        c.arguments.insert(c.arguments.end(), {L"--binary", binary.value().wstring()});
    }
    c.arguments.insert(c.arguments.end(), {L"--detail", L"complete", L"--json", L"--no-retain"});
    c.timeout = request.timeout;
    return launch(c, sink, stop);
}

Result<ReaRun> NodeReaRunner::launch(const Command& command, const Sink& sink, std::stop_token stop) {
    if (stop.stop_requested()) return makeError(ErrorCode::Canceled, Subsystem::Inspection, "Reading the game's code was canceled.");
    std::uint64_t heap = options_.heapMb;
    if (heap == 0) {
        MEMORYSTATUSEX memory{sizeof(memory)};
        if (!GlobalMemoryStatusEx(&memory)) memory.ullAvailPhys = 0;
        LUDORIS_TRY(chosen, reaHeapMb(memory.ullAvailPhys));
        heap = chosen.value();
    }

    WorkDir work(root_);
    LUDORIS_CHECK(work.create());

    OwnedProcessOptions process;
    process.executable = install_.node;
    process.workingDirectory = work.path();
    process.environment = childEnvironment(work.path());
    process.priorityClass = BELOW_NORMAL_PRIORITY_CLASS;
    const std::wstring read = L"--allow-fs-read=";
    process.arguments = {L"--max-old-space-size=" + std::to_wstring(heap), L"--permission",
                         read + (install_.home / L"package").wstring(), read + work.path().wstring()};
    for (const auto& input : command.inputs) process.arguments.push_back(read + input.wstring());
    process.arguments.push_back(L"--allow-fs-write=" + work.path().wstring());
    process.arguments.push_back(install_.script.wstring());
    process.arguments.insert(process.arguments.end(), command.arguments.begin(), command.arguments.end());

    // Declared before the child: its output thread uses them until the child object is gone.
    UniqueHandle ended(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    std::atomic<std::uint64_t> received{0};
    std::atomic<bool> overLimit{false}, refused{false};

    LUDORIS_TRY(started, OwnedProcess::start(process));
    OwnedProcess& child = *started.value();
    if (options_.onStarted) options_.onStarted(child.pid());
    LUDORIS_CHECK(child.startStdoutPump(
        [&](std::string_view chunk) {
            if (overLimit || refused) return;   // still drain, so a dying child is never stuck on a full pipe
            if (received.fetch_add(chunk.size()) + chunk.size() > options_.maxOutputBytes)
                overLimit = true;
            else if (!sink(chunk))
                refused = true;
        },
        [&] { SetEvent(ended.get()); }));

    const auto deadline = std::chrono::steady_clock::now() + command.timeout;
    bool timedOut = false, canceled = false;
    for (;;) {
        const bool outputEnded = WaitForSingleObject(ended.get(), 50) == WAIT_OBJECT_0;
        if (outputEnded && !child.running()) break;
        canceled = stop.stop_requested();
        timedOut = std::chrono::steady_clock::now() >= deadline;
        if (canceled || timedOut || overLimit || refused) {
            (void)child.killJob();
            WaitForSingleObject(ended.get(), INFINITE);
            (void)child.wait(std::chrono::seconds(5));
            break;
        }
        if (outputEnded) Sleep(20);   // the output is closed but the process has not exited yet
    }

    if (canceled || refused) return makeError(ErrorCode::Canceled, Subsystem::Inspection, "Reading the game's code was canceled.");
    if (overLimit)
        return makeError(ErrorCode::LimitExceeded, Subsystem::Inspection, "This file's report is larger than Ludoris reads.",
                         "more than " + std::to_string(options_.maxOutputBytes >> 20) + " MB of output");
    if (timedOut)
        return makeError(ErrorCode::Timeout, Subsystem::Inspection, "Reading this file took too long and was stopped.",
                         std::to_string(std::chrono::duration_cast<std::chrono::seconds>(command.timeout).count()) + " s limit");

    LUDORIS_TRY(code, child.wait(std::chrono::seconds(5)));
    child.waitStderrDrained(std::chrono::seconds(2));
    ReaRun run;
    run.exitCode = code.value();
    run.outputBytes = received;
    run.peakMemoryBytes = child.peakMemoryBytes();
    run.stderrTail = child.stderrTail();
    return run;
}

}  // namespace ludoris::inspection
