#include "process_watcher.h"

#include "../platform/file_identity.h"
#include "../platform/text.h"

#include <windows.h>
#include <psapi.h>

#include <algorithm>
#include <cctype>

namespace ludoris::capture {

namespace {

std::string lowerAscii(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

std::int64_t filetimeToInt(const FILETIME& ft) { return (static_cast<std::int64_t>(ft.dwHighDateTime) << 32) | ft.dwLowDateTime; }

Error mapOpenError(DWORD e, std::uint32_t pid) {
    const std::string detail = "pid " + std::to_string(pid) + ", error " + std::to_string(e);
    if (e == ERROR_ACCESS_DENIED)
        return makeError(ErrorCode::Denied, Subsystem::Capture, "Windows did not allow Ludoris to look at that process.", detail, false,
                         "Ludoris asks for the minimum access and never elevates; run the game as a normal user.");
    if (e == ERROR_INVALID_PARAMETER) return makeError(ErrorCode::NotFound, Subsystem::Capture, "There is no running process with that id.", detail);
    return makeError(ErrorCode::IoError, Subsystem::Capture, "The process could not be inspected.", detail);
}

class SystemProcessApi final : public IProcessSystem {
public:
    std::vector<std::uint32_t> enumerate() override {
        std::vector<DWORD> pids(4096);
        DWORD bytes = 0;
        for (;;) {
            if (!EnumProcesses(pids.data(), static_cast<DWORD>(pids.size() * sizeof(DWORD)), &bytes)) return {};
            if (bytes < pids.size() * sizeof(DWORD)) break;
            pids.resize(pids.size() * 2);
        }
        pids.resize(bytes / sizeof(DWORD));
        return {pids.begin(), pids.end()};
    }

    Result<ProcessInfo> inspect(std::uint32_t pid) override {
        UniqueHandle h(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, pid));
        if (!h) return mapOpenError(GetLastError(), pid);
        ProcessInfo info;
        info.pid = pid;
        FILETIME c, e, k, u;
        if (!GetProcessTimes(h.get(), &c, &e, &k, &u)) return mapOpenError(GetLastError(), pid);
        info.creationFiletime = filetimeToInt(c);
        info.exited = WaitForSingleObject(h.get(), 0) == WAIT_OBJECT_0;
        std::wstring buf(32768, L'\0');
        DWORD n = static_cast<DWORD>(buf.size());
        if (!QueryFullProcessImageNameW(h.get(), 0, buf.data(), &n)) return mapOpenError(GetLastError(), pid);
        buf.resize(n);
        info.imagePath = buf;
        return info;
    }

    Result<std::string> imageFileId(const std::filesystem::path& image) override {
        LUDORIS_TRY(id, queryFileIdentity(image));
        return id.value().idString();
    }

    Result<UniqueHandle> pin(std::uint32_t pid, std::int64_t expectedCreationFiletime) override {
        UniqueHandle h(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, pid));
        if (!h) return mapOpenError(GetLastError(), pid);
        FILETIME c, e, k, u;
        if (!GetProcessTimes(h.get(), &c, &e, &k, &u)) return mapOpenError(GetLastError(), pid);
        if (filetimeToInt(c) != expectedCreationFiletime)
            return makeError(ErrorCode::NotFound, Subsystem::Capture, "The process id now belongs to a different process.", "creation time changed");
        if (WaitForSingleObject(h.get(), 0) == WAIT_OBJECT_0)
            return makeError(ErrorCode::NotFound, Subsystem::Capture, "The process has already exited.", "pid " + std::to_string(pid));
        return h;
    }
};

}  // namespace

std::unique_ptr<IProcessSystem> makeSystemProcessApi() { return std::make_unique<SystemProcessApi>(); }

bool processHasExited(HANDLE handle) { return WaitForSingleObject(handle, 0) == WAIT_OBJECT_0; }

bool programIsRunning(const std::filesystem::path& executable, IProcessSystem& system) {
    const auto wanted = system.imageFileId(executable);
    if (!wanted) return false;
    const std::string name = lowerAscii(pathToUtf8(executable.filename()));
    for (const std::uint32_t pid : system.enumerate()) {
        const auto info = system.inspect(pid);
        if (!info || info.value().exited || lowerAscii(pathToUtf8(info.value().imagePath.filename())) != name) continue;
        const auto id = system.imageFileId(info.value().imagePath);
        if (id && id.value() == wanted.value()) return true;
    }
    return false;
}

ProcessWatcher::ProcessWatcher(WatchTarget target, std::unique_ptr<IProcessSystem> system) : target_(std::move(target)), system_(std::move(system)) {
    target_.imageBaseName = lowerAscii(target_.imageBaseName);
}

bool ProcessWatcher::reportedBefore(std::uint32_t pid, std::int64_t creation) {
    const auto key = std::make_pair(pid, creation);
    if (std::find(reported_.begin(), reported_.end(), key) != reported_.end()) return true;
    reported_.push_back(key);
    return false;
}

Result<BoundProcess> ProcessWatcher::verifyAndBind(const ProcessInfo& info) {
    if (info.exited) return makeError(ErrorCode::NotFound, Subsystem::Capture, "The process has already exited.", "pid " + std::to_string(info.pid));
    auto fileId = system_->imageFileId(info.imagePath);
    if (!fileId) return fileId.error();
    if (fileId.value() != target_.imageFileId)
        return makeError(ErrorCode::ValidationFailed, Subsystem::Capture, "That process is not the program selected for this game.",
                         "image file identity differs from the profile");
    auto handle = system_->pin(info.pid, info.creationFiletime);
    if (!handle) return handle.error();
    BoundProcess b;
    b.identity.pid = info.pid;
    b.identity.creationFiletime = info.creationFiletime;
    b.identity.imageFileId = fileId.value();
    b.imagePath = info.imagePath;
    b.handle = std::move(handle.value());
    return b;
}

ScanResult ProcessWatcher::scanOnce() {
    ScanResult result;
    struct Verified {
        ProcessInfo info;
    };
    std::vector<Verified> verified;
    for (const std::uint32_t pid : system_->enumerate()) {
        if (pid == 0 || pid == 4) continue;
        auto info = system_->inspect(pid);
        if (!info) continue;   // processes we cannot see are not candidates; protected system processes are never the game
        if (info.value().exited) continue;
        if (lowerAscii(pathToUtf8(info.value().imagePath.filename())) != target_.imageBaseName) continue;

        auto fileId = system_->imageFileId(info.value().imagePath);
        if (!fileId) {
            if (!reportedBefore(pid, info.value().creationFiletime)) {
                result.events.push_back({"process_access_denied", ElapsedNs{}, {{"pid", pid}, {"code", toString(fileId.error().code)}}});
                if (fileId.error().code == ErrorCode::Denied) result.outcome = ScanOutcome::Denied;
            }
            continue;
        }
        if (fileId.value() != target_.imageFileId) {
            if (!reportedBefore(pid, info.value().creationFiletime))
                result.events.push_back({"process_path_mismatch", ElapsedNs{}, {{"pid", pid}, {"reason", "same name, different executable file"}}});
            continue;
        }
        verified.push_back({info.value()});
    }

    if (verified.size() == 1) {
        auto bound = verifyAndBind(verified[0].info);
        if (bound) {
            result.outcome = ScanOutcome::Bound;
            result.bound = std::move(bound.value());
        }   // a process that vanished between the scan and the bind is simply not matched this round
    } else if (verified.size() > 1) {
        result.outcome = ScanOutcome::Ambiguous;
        for (const auto& v : verified) {
            ProcessIdentity id;
            id.pid = v.info.pid;
            id.creationFiletime = v.info.creationFiletime;
            id.imageFileId = target_.imageFileId;
            result.candidates.push_back(id);
        }
        // Each distinct set is reported once.
        bool fresh = false;
        for (const auto& v : verified) fresh = !reportedBefore(v.info.pid, v.info.creationFiletime) || fresh;
        if (fresh) {
            nlohmann::json pids = nlohmann::json::array();
            for (const auto& c : result.candidates) pids.push_back(c.pid);
            result.events.push_back({"ambiguous_process", ElapsedNs{}, {{"pids", pids}}});
        }
    }
    return result;
}

Result<BoundProcess> ProcessWatcher::attach(std::uint32_t pid) {
    auto info = system_->inspect(pid);
    if (!info) return info.error();
    return verifyAndBind(info.value());
}

}  // namespace ludoris::capture
