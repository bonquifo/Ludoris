#include "analysis_tools.h"

#include "../inspection/ghidra_adapter.h"
#include "../platform/text.h"
#include "../storage/preferences.h"

namespace ludoris::application {

namespace {

const char* key(AnalysisTool tool) { return tool == AnalysisTool::Ghidra ? "deep.ghidra_path" : "deep.java_path"; }

// The Java version the saved (or environment's) Ghidra needs; 0 when there is no usable Ghidra.
int requiredJava(const inspection::GhidraOptions& options) {
    const auto home = inspection::configuredGhidraHome(options.ghidraHome, options.appDirectory);
    if (!home) return 0;
    const auto ghidra = inspection::discoverGhidra(*home);
    return ghidra ? ghidra.value().requiredJavaMajor : 0;
}

// Whether `folder` is the copy that comes with Ludoris; its path inside the program folder says nothing to a player.
bool isShipped(const std::filesystem::path& folder, const std::filesystem::path& shipped) {
    std::error_code ec;
    return !shipped.empty() && std::filesystem::equivalent(folder, shipped, ec);
}

}  // namespace

AnalysisTools loadAnalysisTools(storage::Store& store, const std::filesystem::path& appDir) {
    const auto options = inspection::ghidraOptionsFromPreferences(store, appDir);
    AnalysisTools tools;
    tools.ghidra.saved = options.ghidraHome.has_value();
    tools.java.saved = options.javaHome.has_value();

    std::optional<inspection::GhidraInstall> install;
    if (const auto home = inspection::configuredGhidraHome(options.ghidraHome, appDir)) {
        tools.ghidra.folder = pathToUtf8(*home);
        if (auto ghidra = inspection::discoverGhidra(*home)) {
            install = ghidra.value();
            tools.ghidra.ready = true;
            tools.ghidra.detail = "Ghidra " + install->version;
            tools.ghidra.shipped = isShipped(*home, inspection::shippedGhidra(appDir));
        } else {
            tools.ghidra.detail = ghidra.error().userMessage;
        }
    } else {
        tools.ghidra.detail = "No Ghidra folder chosen";
    }

    if (install) {
        if (auto jdk = inspection::resolveJdk(*install, options.javaHome, appDir)) {
            tools.java.ready = true;
            tools.java.folder = pathToUtf8(jdk.value().home);
            tools.java.detail = "JDK " + jdk.value().version;
            tools.java.shipped = isShipped(jdk.value().home, inspection::shippedJdk(appDir));
            // A saved folder that does not work is passed over; say so rather than let it look like it is in use.
            std::error_code ec;
            if (options.javaHome && !std::filesystem::equivalent(*options.javaHome, jdk.value().home, ec))
                tools.java.detail += " (the chosen folder cannot be used)";
        } else {
            tools.java.folder = options.javaHome ? pathToUtf8(*options.javaHome) : std::string();
            tools.java.detail = jdk.error().userMessage;
        }
    } else if (options.javaHome) {
        tools.java.folder = pathToUtf8(*options.javaHome);
        if (auto jdk = inspection::describeJdk(*options.javaHome)) tools.java.detail = "JDK " + jdk.value().version;
        else tools.java.detail = jdk.error().userMessage;
    } else {
        tools.java.detail = "Looked for once a Ghidra folder is chosen";
    }
    for (ToolState* tool : {&tools.ghidra, &tools.java}) {
        if (!tool->shipped) continue;
        tool->folder.clear();
        tool->detail += ", included with Ludoris";
    }
    return tools;
}

Status chooseAnalysisTool(storage::Store& store, AnalysisTool tool, const std::filesystem::path& chosen,
                          const std::filesystem::path& appDir) {
    std::filesystem::path folder;
    if (tool == AnalysisTool::Ghidra) {
        LUDORIS_TRY(ghidra, inspection::chooseGhidraFolder(chosen));
        folder = ghidra.value().home;
    } else {
        LUDORIS_TRY(jdk, inspection::chooseJdkFolder(chosen, requiredJava(inspection::ghidraOptionsFromPreferences(store, appDir))));
        folder = jdk.value().home;
    }
    storage::PreferenceService preferences(store);
    LUDORIS_CHECK(preferences.set(key(tool), nlohmann::json(pathToUtf8(folder))));
    return Ok();
}

Status clearAnalysisTool(storage::Store& store, AnalysisTool tool) {
    storage::PreferenceService preferences(store);
    LUDORIS_CHECK(preferences.set(key(tool), nlohmann::json(nullptr)));
    return Ok();
}

}  // namespace ludoris::application
