// ludoris-test-renderer: a self-owned, windowed D3D11 program that capture tests launch as the "game".
// It renders original procedural content, can generate GPU/CPU/I-O/memory load on command, and writes its own
// ground-truth frame log. It is test infrastructure only and is never shipped. See README.md.
#include "adapter_select.h"
#include "frame_limiter.h"
#include "ground_truth.h"
#include "gpu.h"
#include "renderer_limits.h"
#include "options.h"
#include "platform/console_ctrl.h"
#include "platform/text.h"
#include "workloads.h"

#include <windows.h>

#include <nlohmann/json.hpp>

#include <cmath>
#include <cstdio>
#include <iostream>
#include <memory>
#include <stop_token>
#include <string>
#include <vector>

using namespace ludoris;
using namespace ludoris::renderer;

namespace {

std::stop_source g_stop;

constexpr int kExitOk = 0;
constexpr int kExitUsage = 2;
constexpr int kExitRuntime = 3;

LRESULT CALLBACK windowProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_CLOSE:
            g_stop.request_stop();  // the main loop tears everything down in order; the window is destroyed there
            return 0;
        case WM_KEYDOWN:
            if (wp == VK_ESCAPE) g_stop.request_stop();
            return 0;
        case WM_SYSCOMMAND:
            if ((wp & 0xFFF0) == SC_KEYMENU) return 0;  // no Alt menu activation
            break;
        default: break;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

void pumpMessages() {
    MSG m;
    while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) {
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }
}

HWND createRendererWindow(int clientW, int clientH, bool borderless) {
    const wchar_t* kClass = L"LudorisTestRendererWindow";
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof wc;
    wc.lpfnWndProc = windowProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kClass;
    if (!RegisterClassExW(&wc)) return nullptr;
    const DWORD style = borderless ? WS_POPUP : WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;  // never exclusive fullscreen
    RECT r{0, 0, clientW, clientH};
    AdjustWindowRect(&r, style, FALSE);
    const int x = borderless ? 0 : CW_USEDEFAULT, y = borderless ? 0 : CW_USEDEFAULT;  // the primary monitor starts at 0,0
    // Topmost so that it covers the taskbar without being given the focus, which the programs that start it cannot do.
    return CreateWindowExW(borderless ? WS_EX_TOPMOST : 0, kClass, L"Ludoris test renderer", style, x, y, r.right - r.left, r.bottom - r.top,
                           nullptr, nullptr, wc.hInstance, nullptr);
}

void writeLine(std::FILE* f, const std::string& s) {
    std::fwrite(s.data(), 1, s.size(), f);
    std::fputc('\n', f);
    std::fflush(f);
}

nlohmann::ordered_json adapterJson(const AdapterInfo& a) {
    return nlohmann::ordered_json{{"name", a.name}, {"vendorId", a.vendorId}, {"deviceId", a.deviceId}, {"luid", luidToHex(a.luid)}, {"index", a.index}};
}

void printStartup(const AdapterInfo& a, int w, int h, std::int64_t startQpc) {
    nlohmann::ordered_json j;
    j["schema"] = "ludoris.renderer/1.0";
    j["pid"] = GetCurrentProcessId();
    j["adapter"] = adapterJson(a);
    j["width"] = w;
    j["height"] = h;
    j["qpcFrequency"] = qpcFrequency();
    j["startQpc"] = startQpc;
    writeLine(stdout, j.dump());
}

void printAdapters(const AdapterEnumeration& e, const Result<AdapterInfo>& def) {
    nlohmann::ordered_json j;
    j["schema"] = "ludoris.renderer_adapters/1.0";
    j["defaultIndex"] = def.ok() ? nlohmann::ordered_json(def.value().index) : nlohmann::ordered_json(nullptr);
    j["adapters"] = nlohmann::ordered_json::array();
    for (const auto& h : e.adapters) {
        auto a = adapterJson(h.info);
        a["software"] = h.info.software;
        a["dedicatedVideoMemory"] = h.info.dedicatedVideoMemory;
        j["adapters"].push_back(a);
    }
    writeLine(stdout, j.dump());
}

int fail(int code, const std::string& message) {
    std::fprintf(stderr, "ludoris-test-renderer: %s\n", message.c_str());
    return code;
}

std::string errorText(const Error& e) { return e.technicalDetail.empty() ? e.userMessage : e.userMessage + " (" + e.technicalDetail + ")"; }

std::string formatMs(double v) {
    char b[32];
    std::snprintf(b, sizeof b, "%g", v);
    return b;
}

void appendMarker(std::string& marker, const std::string& m) {
    if (!marker.empty()) marker += ';';
    marker += m;
}

// Sleeps (no spinning) until the QPC deadline; returns early if a stop is requested. Window messages are pumped.
void waitUntil(WaitTimer& timer, std::int64_t deadline) {
    for (;;) {
        const std::int64_t now = qpcNow();
        if (now >= deadline || g_stop.stop_requested()) return;
        timer.armRelative(deadline - now);
        const HANDLE h = timer.handle();
        const DWORD r = MsgWaitForMultipleObjectsEx(1, &h, INFINITE, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
        if (r == WAIT_OBJECT_0 + 1) pumpMessages();
    }
}

constexpr const char* kPluginName = "ludoris-test-plugin.dll";

// The plugin beside this program, by its full path.
HMODULE loadPlugin() {
    std::wstring path(32768, L'\0');
    const DWORD n = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
    if (n == 0 || n >= path.size()) return nullptr;
    path.resize(n);
    path.erase(path.find_last_of(L'\\') + 1);
    path += L"ludoris-test-plugin.dll";
    return LoadLibraryExW(path.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
}

int runRenderer(const RendererOptions& opt, const AdapterHandle& adapter, GpuRenderer& gpu) {
    const RunPlan& plan = opt.plan;
    const std::int64_t freq = qpcFrequency();

    int width = opt.width, height = opt.height;
    if (opt.borderless) {
        width = GetSystemMetrics(SM_CXSCREEN);
        height = GetSystemMetrics(SM_CYSCREEN);
    }
    HWND hwnd = createRendererWindow(width, height, opt.borderless);
    if (!hwnd) return fail(kExitRuntime, "cannot create the window");
    if (auto st = gpu.attachWindow(hwnd, width, height, plan.phases.front().params.renderScale, opt.seed); !st)
        return fail(kExitRuntime, errorText(st.error()));
    double currentScale = plan.phases.front().params.renderScale;

    if (opt.threadNames) enableThreadNames();
    nameThisThread(L"ludoris-main");
    WakeChain wakeChain;
    if (opt.wakeChain) wakeChain.start();
    bool dllPending = opt.loadDllAtS.has_value();
    HMODULE plugin = nullptr;
    bool shadersPending = opt.runtimeShaders.has_value();

    std::unique_ptr<IoBursts> io;
    if (!plan.bursts.empty()) {
        auto created = IoBursts::create(opt.ioDir, plan.fixtureMb(), opt.seed);
        if (!created) return fail(kExitRuntime, errorText(created.error()));
        io = std::move(created).value();
    }
    GroundTruthWriter truth;
    if (!opt.groundTruth.empty() && !truth.open(opt.groundTruth, freq)) return fail(kExitRuntime, "cannot create the ground-truth file");

    WaitTimer timer;
    if (!timer.highResolution()) std::fprintf(stderr, "ludoris-test-renderer: note: high-resolution timer unavailable; pacing accuracy is reduced\n");
    FrameLimiter limiter(freq);
    WorkerPool workers;
    AllocWorker alloc;

    ShowWindow(hwnd, SW_SHOWNOACTIVATE);
    UpdateWindow(hwnd);
    pumpMessages();

    const std::int64_t startQpc = qpcNow();
    printStartup(adapter.info, width, height, startQpc);
    if (io) io->start(plan.bursts, startQpc);

    std::size_t phaseIdx = static_cast<std::size_t>(-1);
    std::size_t hitchIdx = 0;
    std::int64_t frame = 0;
    int exitCode = kExitOk;
    std::int64_t occludedPresents = 0;

    for (;;) {
        pumpMessages();
        if (g_stop.stop_requested()) break;
        const std::int64_t frameStart = qpcNow();
        const double elapsedS = static_cast<double>(frameStart - startQpc) / static_cast<double>(freq);
        if (elapsedS >= plan.durationS) break;

        const std::size_t idx = plan.phaseIndexAt(elapsedS);
        const Phase& phase = plan.phases[idx];
        if (idx != phaseIdx) {
            phaseIdx = idx;
            limiter.configure(phase.params.capFps);
            workers.configure(phase.params.workerThreads, phase.params.workerLoadMs);
            alloc.configure(phase.params.alloc);
            if (phase.params.renderScale != currentScale) {
                if (auto st = gpu.setRenderScale(phase.params.renderScale); !st) {
                    exitCode = fail(kExitRuntime, errorText(st.error()));
                    break;
                }
                currentScale = phase.params.renderScale;
            }
        }

        std::string marker;
        if (io)
            for (const auto& e : io->drainEvents())
                appendMarker(marker, std::string(e.start ? "io_start:" : "io_end:") + std::to_string(e.mb) + "MB@" + std::to_string(e.qpc));

        // CPU work on the main thread (QPC-timed), then any hitches due at this time.
        double cpuMs = 0;
        bool didWork = false;
        const std::int64_t workBegin = qpcNow();
        if (phase.params.cpuWorkMs > 0) {
            busySpinMs(phase.params.cpuWorkMs);
            didWork = true;
        }
        while (hitchIdx < plan.hitches.size() && plan.hitches[hitchIdx].tS <= elapsedS) {
            busySpinMs(plan.hitches[hitchIdx].ms);
            appendMarker(marker, "hitch:" + formatMs(plan.hitches[hitchIdx].ms));
            ++hitchIdx;
            didWork = true;
        }
        if (didWork) cpuMs = ticksToMs(qpcNow() - workBegin);

        if (dllPending && elapsedS >= *opt.loadDllAtS) {
            dllPending = false;
            plugin = loadPlugin();
            if (!plugin) {
                exitCode = fail(kExitRuntime, "cannot load " + std::string(kPluginName) + ": error " + std::to_string(GetLastError()));
                break;
            }
            appendMarker(marker, "dll_loaded:" + std::string(kPluginName));
        }
        if (shadersPending && elapsedS >= opt.runtimeShaders->atS) {
            shadersPending = false;
            if (auto st = gpu.compileShaders(opt.runtimeShaders->count, static_cast<std::uint64_t>(startQpc)); !st) {
                exitCode = fail(kExitRuntime, errorText(st.error()));
                break;
            }
            appendMarker(marker, "runtime_shaders:" + std::to_string(opt.runtimeShaders->count));
        }
        wakeChain.wake();

        gpu.drawFrame(elapsedS, phase.params.gpuLoad);

        if (const std::int64_t deadline = limiter.nextDeadline(qpcNow()); deadline != 0) waitUntil(timer, deadline);
        if (g_stop.stop_requested()) break;

        const std::int64_t before = qpcNow();
        const HRESULT hr = gpu.present(phase.params.presentInterval);
        const std::int64_t after = qpcNow();
        if (hr == DXGI_STATUS_OCCLUDED) ++occludedPresents;
        if (FAILED(hr)) {
            exitCode = fail(kExitRuntime, "Present failed: 0x" + [&] { char b[16]; std::snprintf(b, sizeof b, "%08lX", static_cast<unsigned long>(hr)); return std::string(b); }());
            break;
        }
        truth.append(GroundTruthRow{frame, before, after, cpuMs, phase.name, std::move(marker)});
        truth.flushIfDue(after);
        ++frame;
    }

    if (occludedPresents > 0)
        std::fprintf(stderr, "ludoris-test-renderer: note: %lld of %lld presents reported DXGI_STATUS_OCCLUDED (window not visible; vsync does not throttle)\n",
                     static_cast<long long>(occludedPresents), static_cast<long long>(frame));
    workers.stop();
    wakeChain.stop();
    alloc.stop();
    if (plugin) FreeLibrary(plugin);
    io.reset();  // deletes the fixture
    if (!truth.close() && exitCode == kExitOk) exitCode = fail(kExitRuntime, "ground-truth file write failed");
    if (hwnd) DestroyWindow(hwnd);
    return exitCode;
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    std::vector<std::string> args;
    for (int i = 1; i < argc; ++i) args.push_back(toUtf8(argv[i]));

    auto parsed = parseCommandLine(args);
    if (!parsed) {
        std::fprintf(stderr, "ludoris-test-renderer: %s\nTry --help.\n", errorText(parsed.error()).c_str());
        return kExitUsage;
    }
    const RendererOptions opt = std::move(parsed).value();
    for (const auto& n : opt.notes) std::fprintf(stderr, "ludoris-test-renderer: note: %s\n", n.c_str());
    if (opt.mode == Mode::Help) {
        std::fputs(usageText().c_str(), stdout);
        return kExitOk;
    }

    auto adapters = enumerateAdapters();
    if (!adapters) return fail(kExitRuntime, errorText(adapters.error()));
    std::vector<AdapterInfo> infos;
    for (const auto& h : adapters.value().adapters) infos.push_back(h.info);
    const auto chosen = selectAdapter(infos, opt.adapter, adapters.value().highPerformanceOrder);

    if (opt.mode == Mode::ListAdapters) {
        printAdapters(adapters.value(), selectAdapter(infos, AdapterSelector{}, adapters.value().highPerformanceOrder));
        return kExitOk;
    }
    if (!chosen) return fail(kExitRuntime, errorText(chosen.error()));
    const AdapterHandle* handle = nullptr;
    for (const auto& h : adapters.value().adapters)
        if (h.info.index == chosen.value().index) handle = &h;
    if (!handle) return fail(kExitRuntime, "selected adapter vanished");

    auto gpu = GpuRenderer::createDevice(*handle);
    if (!gpu) return fail(kExitRuntime, errorText(gpu.error()));
    if (opt.mode == Mode::PrintAdapterOnly) {
        printStartup(handle->info, opt.width, opt.height, qpcNow());
        return kExitOk;
    }

    installConsoleStopHandler(g_stop);
    return runRenderer(opt, *handle, *gpu.value());
}
