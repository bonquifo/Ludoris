#include "../commands.h"

#include <ludoris/build_info.h>
#include "../../platform/process_token.h"
#include "../../platform/qpc.h"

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
}  // namespace

void registerDoctor(CLI::App& app, CliContext& ctx) {
    auto* cmd = app.add_subcommand("doctor", "Report build, OS and privilege facts used by capability probing.");
    cmd->callback([&ctx] {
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
        ctx.exitCode = emitSuccess("doctor", data);
    });
}

}  // namespace ludoris::cli
