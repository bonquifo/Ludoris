#include "../commands.h"
#include "../store_access.h"

#include <ludoris/build_info.h>
#include "../../platform/process_token.h"
#include "../../platform/qpc.h"
#include "../../platform/text.h"
#include "../../platform/win_handle.h"
#include "../../storage/repositories.h"

#include <windows.h>
#include <tlhelp32.h>

namespace ludoris::cli {

namespace {
nlohmann::json buildInfo() {
    return nlohmann::json{{"version", LUDORIS_VERSION},
                          {"build_type", LUDORIS_BUILD_TYPE},
                          {"git_commit", LUDORIS_GIT_COMMIT},
                          {"vcpkg_pin", LUDORIS_VCPKG_PIN},
                          {"compiler", "MSVC"},
                          {"msc_ver", _MSC_VER},
                          {"cxx_standard", static_cast<long>(_MSVC_LANG)}};
}

// The threads of this process with their names, to show that nothing watches or samples while no capture is armed.
nlohmann::json ownThreads() {
    nlohmann::json out = nlohmann::json::array();
    const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    if (snapshot == INVALID_HANDLE_VALUE) return out;
    THREADENTRY32 entry{};
    entry.dwSize = sizeof entry;
    for (BOOL more = Thread32First(snapshot, &entry); more; more = Thread32Next(snapshot, &entry)) {
        if (entry.th32OwnerProcessID != GetCurrentProcessId()) continue;
        std::string name;
        if (const HANDLE thread = OpenThread(THREAD_QUERY_LIMITED_INFORMATION, FALSE, entry.th32ThreadID)) {
            PWSTR description = nullptr;
            if (SUCCEEDED(GetThreadDescription(thread, &description)) && description) {
                name = toUtf8(description);
                LocalFree(description);
            }
            CloseHandle(thread);
        }
        out.push_back({{"id", static_cast<std::uint32_t>(entry.th32ThreadID)}, {"name", name}});
    }
    CloseHandle(snapshot);
    return out;
}

// Sessions the store still records as armed or in progress. A store that does not exist has none.
nlohmann::json idleCheck(const CliContext& ctx) {
    nlohmann::json out = {{"threads", ownThreads()}};
    int active = 0;
    if (auto store = openStore(ctx, storage::OpenMode::ReadOnlyExisting)) {
        auto g = store.value()->lock();
        const auto rows = storage::sessions::withStates(
            g.db(), {CaptureState::Preflight, CaptureState::Armed, CaptureState::Recording, CaptureState::Stopping, CaptureState::Finalizing});
        if (rows) active = static_cast<int>(rows.value().size());
    }
    out["activeCaptureSessions"] = active;
    out["captureActive"] = active > 0;
    out["note"] = "Ludoris has no background service; watcher and sampler threads exist only inside an armed capture. "
                      "The desktop app checks for game launches only while its watch setting is on.";
    return out;
}
}  // namespace

void registerDoctor(CLI::App& app, CliContext& ctx) {
    auto* cmd = app.add_subcommand("doctor", "Report build, OS and privilege facts used by capability probing.");
    auto idle = std::make_shared<bool>(false);
    cmd->add_flag("--idle-check", *idle, "Also list this process's threads and whether any capture is active");
    cmd->callback([&ctx, idle] {
        nlohmann::json data;
        data["build"] = buildInfo();

        const OsFacts os = queryOsFacts();
        data["os"] = {{"version", os.version}, {"build", os.buildNumber}, {"logical_processors", os.logicalProcessors}};

        data["clock"] = captureClockPairing();

        auto token = queryTokenFacts();
        if (token) {
            data["privileges"] = {{"elevated", token.value().elevated},
                                  {"performance_log_users_member", token.value().performanceLogUsersMember},
                                  {"administrators_enabled", token.value().administratorsEnabled},
                                  {"system_profile_privilege_present", token.value().systemProfilePrivilegePresent},
                                  {"note", "Ludoris never elevates or changes group membership."}};
        } else {
            data["privileges"] = {{"status", "unavailable"}, {"error", token.error()}};
        }
        if (*idle) data["idle"] = idleCheck(ctx);
        ctx.exitCode = emitSuccess("doctor", data);
    });
}

}  // namespace ludoris::cli
