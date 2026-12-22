#pragma once
// Test helper: launches the built ludoris-test-renderer.exe inside a kill-on-close job object, captures stdout/stderr,
// and offers window-message control. Only the self-owned renderer is ever launched.
#include "platform/text.h"
#include "platform/win_handle.h"

#include <windows.h>
#include <psapi.h>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <optional>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

namespace ludoris::testing {

inline std::filesystem::path rendererExePath() {
    wchar_t buf[MAX_PATH * 2];
    const DWORD n = GetModuleFileNameW(nullptr, buf, static_cast<DWORD>(std::size(buf)));
    return std::filesystem::path(std::wstring(buf, n)).parent_path() / L"ludoris-test-renderer.exe";
}

inline std::int64_t qpcNowTicks() {
    LARGE_INTEGER v;
    QueryPerformanceCounter(&v);
    return v.QuadPart;
}
inline std::int64_t qpcFreqTicks() {
    LARGE_INTEGER v;
    QueryPerformanceFrequency(&v);
    return v.QuadPart;
}

class RendererProcess {
public:
    RendererProcess() = default;
    RendererProcess(const RendererProcess&) = delete;
    RendererProcess& operator=(const RendererProcess&) = delete;
    ~RendererProcess() { shutdown(); }

    // `args` are UTF-8, each already free of characters that need quoting except spaces (they are quoted here).
    bool start(const std::vector<std::string>& args, std::string* error = nullptr) {
        const auto fail = [&](const std::string& m) {
            if (error) *error = m + " (win32 error " + std::to_string(GetLastError()) + ")";
            return false;
        };
        SECURITY_ATTRIBUTES sa{sizeof sa, nullptr, TRUE};
        HANDLE outR = nullptr, outW = nullptr, errR = nullptr, errW = nullptr;
        if (!CreatePipe(&outR, &outW, &sa, 0) || !CreatePipe(&errR, &errW, &sa, 0)) return fail("CreatePipe");
        UniqueHandle outRead(outR), outWrite(outW), errRead(errR), errWrite(errW);
        SetHandleInformation(outRead.get(), HANDLE_FLAG_INHERIT, 0);
        SetHandleInformation(errRead.get(), HANDLE_FLAG_INHERIT, 0);

        job_.reset(CreateJobObjectW(nullptr, nullptr));
        if (!job_) return fail("CreateJobObject");
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION lim{};
        lim.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        if (!SetInformationJobObject(job_.get(), JobObjectExtendedLimitInformation, &lim, sizeof lim)) return fail("SetInformationJobObject");

        std::wstring cmd = L"\"" + rendererExePath().wstring() + L"\"";
        for (const auto& a : args) cmd += L" \"" + fromUtf8(a) + L"\"";
        STARTUPINFOW si{};
        si.cb = sizeof si;
        si.dwFlags = STARTF_USESTDHANDLES;
        si.hStdInput = nullptr;
        si.hStdOutput = outWrite.get();
        si.hStdError = errWrite.get();
        PROCESS_INFORMATION pi{};
        startQpc_ = qpcNowTicks();
        if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, TRUE, CREATE_SUSPENDED | CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi))
            return fail("CreateProcess");
        process_.reset(pi.hProcess);
        UniqueHandle thread(pi.hThread);
        pid_ = pi.dwProcessId;
        if (!AssignProcessToJobObject(job_.get(), process_.get())) {
            TerminateProcess(process_.get(), 99);
            return fail("AssignProcessToJobObject");
        }
        ResumeThread(thread.get());
        outWrite.reset();
        errWrite.reset();
        outRead_ = std::move(outRead);
        errRead_ = std::move(errRead);
        outThread_ = std::thread([this] { pump(outRead_.get(), out_); });
        errThread_ = std::thread([this] { pump(errRead_.get(), err_); });
        return true;
    }

    DWORD pid() const { return pid_; }
    std::int64_t launchQpc() const { return startQpc_; }
    std::string stdoutText() const { std::scoped_lock l(mu_); return out_; }
    std::string stderrText() const { std::scoped_lock l(mu_); return err_; }

    // Waits for the first stdout line and parses it. nullopt on timeout or bad JSON.
    std::optional<nlohmann::json> waitStartupJson(std::chrono::milliseconds timeout = std::chrono::seconds(20)) {
        const auto end = std::chrono::steady_clock::now() + timeout;
        while (std::chrono::steady_clock::now() < end) {
            const std::string o = stdoutText();
            if (const auto nl = o.find('\n'); nl != std::string::npos) {
                auto j = nlohmann::json::parse(o.substr(0, nl), nullptr, false);
                if (j.is_discarded()) return std::nullopt;
                return j;
            }
            if (!isRunning()) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        return std::nullopt;
    }

    bool isRunning() const { return process_ && WaitForSingleObject(process_.get(), 0) == WAIT_TIMEOUT; }

    // Exit code, or nullopt if still running after `timeout` (the caller should then fail the test; the job kills it on teardown).
    std::optional<DWORD> waitExit(std::chrono::milliseconds timeout) {
        if (WaitForSingleObject(process_.get(), static_cast<DWORD>(timeout.count())) != WAIT_OBJECT_0) return std::nullopt;
        DWORD code = 0;
        GetExitCodeProcess(process_.get(), &code);
        joinPumps();
        return code;
    }

    void kill() {
        if (job_) TerminateJobObject(job_.get(), 77);
    }

    // Posts WM_CLOSE (or Esc) to the renderer's top-level window; polls up to `wait` for the window to exist.
    bool postToWindow(UINT msg, WPARAM wp, std::chrono::milliseconds wait = std::chrono::seconds(10)) {
        const auto end = std::chrono::steady_clock::now() + wait;
        while (std::chrono::steady_clock::now() < end) {
            struct Ctx {
                DWORD pid;
                HWND hwnd;
            } ctx{pid_, nullptr};
            EnumWindows(
                [](HWND h, LPARAM l) -> BOOL {
                    auto* c = reinterpret_cast<Ctx*>(l);
                    DWORD p = 0;
                    GetWindowThreadProcessId(h, &p);
                    if (p == c->pid && IsWindowVisible(h)) {
                        c->hwnd = h;
                        return FALSE;
                    }
                    return TRUE;
                },
                reinterpret_cast<LPARAM>(&ctx));
            if (ctx.hwnd) return PostMessageW(ctx.hwnd, msg, wp, 0) != FALSE;
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
        return false;
    }

    // Total user+kernel CPU seconds consumed by the renderer (valid after exit too: we hold the handle).
    double cpuSeconds() const {
        FILETIME c, e, k, u;
        if (!GetProcessTimes(process_.get(), &c, &e, &k, &u)) return -1;
        const auto to = [](FILETIME f) { return static_cast<double>((static_cast<std::uint64_t>(f.dwHighDateTime) << 32) | f.dwLowDateTime) * 1e-7; };
        return to(k) + to(u);
    }
    double peakWorkingSetMb() const {
        PROCESS_MEMORY_COUNTERS pmc{};
        if (!K32GetProcessMemoryInfo(process_.get(), &pmc, sizeof pmc)) return -1;
        return static_cast<double>(pmc.PeakWorkingSetSize) / (1024.0 * 1024.0);
    }

private:
    void pump(HANDLE h, std::string& sink) {
        char buf[4096];
        DWORD n = 0;
        while (ReadFile(h, buf, sizeof buf, &n, nullptr) && n > 0) {
            std::scoped_lock l(mu_);
            sink.append(buf, n);
        }
    }
    void joinPumps() {
        if (outThread_.joinable()) outThread_.join();
        if (errThread_.joinable()) errThread_.join();
    }
    void shutdown() {
        kill();
        if (process_) WaitForSingleObject(process_.get(), 5000);
        joinPumps();
    }

    mutable std::mutex mu_;
    UniqueHandle job_, process_, outRead_, errRead_;
    std::thread outThread_, errThread_;
    std::string out_, err_;
    DWORD pid_ = 0;
    std::int64_t startQpc_ = 0;
};

// Runs a short-lived invocation (e.g. --list-adapters) to completion and returns its exit code, stdout and stderr.
struct RunResult {
    bool started = false;
    std::optional<DWORD> exitCode;
    std::string out, err;
};
inline RunResult runToCompletion(const std::vector<std::string>& args, std::chrono::milliseconds timeout = std::chrono::seconds(30)) {
    RunResult r;
    RendererProcess p;
    r.started = p.start(args);
    if (!r.started) return r;
    r.exitCode = p.waitExit(timeout);
    r.out = p.stdoutText();
    r.err = p.stderrText();
    return r;
}

struct TruthRow {
    std::int64_t frame = 0, before = 0, after = 0;
    double cpuMs = 0;
    std::string phase, marker;
};

inline std::vector<TruthRow> readGroundTruth(const std::filesystem::path& path, std::string* header = nullptr) {
    std::ifstream in(path, std::ios::binary);
    std::vector<TruthRow> rows;
    std::string line;
    if (!std::getline(in, line)) return rows;
    if (header) *header = line;
    while (std::getline(in, line)) {
        if (line.empty()) continue;
        std::vector<std::string> f;
        std::stringstream ss(line);
        std::string cell;
        while (std::getline(ss, cell, ',')) f.push_back(cell);
        if (!line.empty() && line.back() == ',') f.emplace_back();  // trailing empty marker
        if (f.size() < 6) continue;
        TruthRow r;
        r.frame = std::stoll(f[0]);
        r.before = std::stoll(f[1]);
        r.after = std::stoll(f[2]);
        r.cpuMs = std::stod(f[3]);
        r.phase = f[4];
        r.marker = f[5];
        rows.push_back(std::move(r));
    }
    return rows;
}

inline double medianIntervalMs(const std::vector<TruthRow>& rows) {
    std::vector<double> iv;
    const double f = static_cast<double>(qpcFreqTicks());
    for (std::size_t i = 1; i < rows.size(); ++i) iv.push_back(static_cast<double>(rows[i].before - rows[i - 1].before) * 1000.0 / f);
    if (iv.empty()) return -1;
    std::sort(iv.begin(), iv.end());
    return iv[iv.size() / 2];
}

}  // namespace ludoris::testing
