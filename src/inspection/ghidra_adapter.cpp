#include "ghidra_adapter.h"

#include "../platform/log.h"
#include "../platform/text.h"
#include "../platform/uuid_gen.h"
#include "../platform/win_handle.h"
#include "../storage/preferences.h"

#include <windows.h>

#include <algorithm>
#include <cstring>
#include <fstream>
#include <functional>
#include <map>
#include <sstream>

namespace ludoris::inspection {

extern const char* const kLudorisExportScript;
extern const char* const kLudorisPreScript;

namespace fs = std::filesystem;

namespace {

Error unavailable(const std::string& message, const std::string& detail = {}, const std::string& remediation = {}) {
    return makeError(ErrorCode::Unsupported, Subsystem::Inspection, message, detail, false, remediation);
}

std::map<std::string, std::string> readProperties(const fs::path& file) {
    std::map<std::string, std::string> out;
    std::ifstream in(file);
    std::string line;
    while (std::getline(in, line)) {
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
        if (line.empty() || line[0] == '#') continue;
        const auto eq = line.find('=');
        if (eq == std::string::npos) continue;
        out[line.substr(0, eq)] = line.substr(eq + 1);
    }
    return out;
}

// Parses "a" or "a.b" (extra components ignored); false if the text does not start with a number.
bool parseMajorMinor(const std::string& text, int& major, int& minor) {
    major = minor = 0;
    std::size_t i = 0;
    auto number = [&](int& out) {
        const std::size_t start = i;
        while (i < text.size() && std::isdigit(static_cast<unsigned char>(text[i]))) out = out * 10 + (text[i++] - '0');
        return i > start;
    };
    if (!number(major)) return false;
    if (i < text.size() && text[i] == '.') {
        ++i;
        number(minor);
    }
    return true;
}

// Java cannot start, or load Ghidra, from such a folder (it takes its own location as narrow text).
constexpr const char* kFolderJavaCannotName =
    "Java cannot run from a folder whose name has characters outside this PC's Windows language. Move it (or Ludoris, for "
    "the copies that come with it) to a folder with plain letters.";

int leadingMajor(const std::string& version) {
    int a = 0, b = 0;
    if (!parseMajorMinor(version, a, b)) return 0;
    return a == 1 ? b : a;   // "1.8.0" means Java 8
}

struct DirState {
    bool exists = false;
    std::uint64_t files = 0;
    std::int64_t newest = 0;
    bool operator==(const DirState& o) const { return exists == o.exists && files == o.files && newest == o.newest; }
};

DirState snapshotDir(const fs::path& dir) {
    DirState s;
    std::error_code ec;
    if (!fs::exists(dir, ec)) return s;
    s.exists = true;
    for (fs::recursive_directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code e2;
        if (it->is_regular_file(e2)) {
            ++s.files;
            const auto t = it->last_write_time(e2).time_since_epoch().count();
            if (!e2) s.newest = std::max<std::int64_t>(s.newest, t);
        }
    }
    return s;
}

// VM arguments Ghidra's own launcher would pass (support\launch.properties: VMARGS and VMARGS_WINDOWS).
std::vector<std::wstring> launchVmArgs(const fs::path& launchProperties) {
    std::vector<std::wstring> out;
    std::ifstream in(launchProperties);
    std::string line;
    while (std::getline(in, line)) {
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
        for (const char* key : {"VMARGS=", "VMARGS_WINDOWS="}) {
            if (line.rfind(key, 0) == 0 && line.size() > std::strlen(key)) out.push_back(fromUtf8(line.substr(std::strlen(key))));
        }
    }
    return out;
}

// Quotes one argument for CreateProcess (paths on Windows cannot contain double quotes).
std::wstring quoteArg(const std::wstring& a) {
    if (!a.empty() && a.find_first_of(L" \t") == std::wstring::npos) return a;
    std::wstring r = L"\"" + a;
    if (!r.empty() && r.back() == L'\\') r += L"\\";   // a trailing backslash would escape the closing quote
    return r + L"\"";
}

fs::path envPath(const wchar_t* name) {
    wchar_t buf[2048];
    const DWORD n = GetEnvironmentVariableW(name, buf, static_cast<DWORD>(std::size(buf)));
    if (n == 0 || n >= std::size(buf)) return {};
    return fs::path(std::wstring(buf, n));
}

// <appDir>\collectors\<shipped>, else external\<source> above appDir; recognized by the lock file copied into both.
fs::path findShipped(const fs::path& appDir, const wchar_t* shipped, const wchar_t* source) {
    if (appDir.empty()) return {};
    std::error_code ec;
    const auto has = [&ec](const fs::path& folder) { return fs::is_regular_file(folder / L"ghidra.lock.json", ec); };
    if (const fs::path folder = appDir / L"collectors" / shipped; has(folder)) return folder;
    fs::path dir = appDir;
    for (int i = 0; i < 8 && !dir.empty(); ++i) {
        if (const fs::path folder = dir / L"external" / source; has(folder)) return folder;
        const fs::path parent = dir.parent_path();
        if (parent == dir) break;
        dir = parent;
    }
    return {};
}

std::wstring buildEnvironment(const std::map<std::wstring, std::wstring>& overrides) {
    std::map<std::wstring, std::wstring> env;   // case-insensitive keys are not needed: we replace by exact upper-cased name
    LPWCH block = GetEnvironmentStringsW();
    for (const wchar_t* p = block; *p;) {
        const std::wstring entry(p);
        p += entry.size() + 1;
        const auto eq = entry.find(L'=', 1);
        if (eq == std::wstring::npos) continue;
        std::wstring key = entry.substr(0, eq);
        std::wstring up = key;
        std::transform(up.begin(), up.end(), up.begin(), ::towupper);
        env[up] = entry;
    }
    FreeEnvironmentStringsW(block);
    for (const auto& [k, v] : overrides) {
        std::wstring up = k;
        std::transform(up.begin(), up.end(), up.begin(), ::towupper);
        env[up] = k + L"=" + v;
    }
    std::wstring out;
    for (const auto& [k, entry] : env) {
        out += entry;
        out.push_back(L'\0');
    }
    out.push_back(L'\0');
    return out;
}

}  // namespace

Result<GhidraInstall> discoverGhidra(const fs::path& home) {
    std::error_code ec;
    GhidraInstall g;
    g.home = home;
    g.analyzeHeadless = home / L"support" / L"analyzeHeadless.bat";
    if (!fs::is_regular_file(g.analyzeHeadless, ec))
        return unavailable("That folder is not a Ghidra installation (support\\analyzeHeadless.bat is missing).", pathToUtf8(home),
                           "Choose the folder that contains the 'support' and 'Ghidra' folders.");
    if (!fitsAnsiCodePage(home.wstring())) return unavailable(kFolderJavaCannotName, pathToUtf8(home));
    const auto props = readProperties(home / L"Ghidra" / L"application.properties");
    const auto v = props.find("application.version");
    if (v == props.end()) return unavailable("The Ghidra version could not be read.", "Ghidra\\application.properties has no application.version");
    g.version = v->second;
    int major = 0, minor = 0;
    if (!parseMajorMinor(g.version, major, minor) || major != 12)
        return unavailable("Ghidra " + g.version + " is not a supported version (12.0 or newer 12.x is supported).", g.version,
                           "Install Ghidra 12.2 (needs JDK 25) or 12.1 (needs JDK 21).");
    const auto jmin = props.find("application.java.min");
    g.requiredJavaMajor = jmin != props.end() ? std::atoi(jmin->second.c_str()) : (minor >= 2 ? 25 : 21);
    if (g.requiredJavaMajor <= 0) g.requiredJavaMajor = minor >= 2 ? 25 : 21;
    return g;
}

fs::path shippedGhidra(const fs::path& appDir) { return findShipped(appDir, L"Ghidra", L"ghidra"); }
fs::path shippedJdk(const fs::path& appDir) { return findShipped(appDir, L"Java", L"jdk"); }

std::optional<fs::path> configuredGhidraHome(const std::optional<fs::path>& explicitPath, const fs::path& appDir) {
    if (explicitPath && !explicitPath->empty()) return explicitPath;
    if (const fs::path env = envPath(L"GHIDRA_INSTALL_DIR"); !env.empty()) return env;
    if (const fs::path shipped = shippedGhidra(appDir); !shipped.empty()) return shipped;
    return std::nullopt;
}

Result<JdkInfo> describeJdk(const fs::path& home) {
    std::error_code ec;
    if (!fs::is_regular_file(home / L"bin" / L"javac.exe", ec))
        return unavailable("That folder is not a JDK (bin\\javac.exe is missing).", pathToUtf8(home),
                           "Choose the folder of a Java Development Kit, not a Java runtime.");
    if (!fitsAnsiCodePage(home.wstring())) return unavailable(kFolderJavaCannotName, pathToUtf8(home));
    const auto rel = readProperties(home / L"release");
    const auto it = rel.find("JAVA_VERSION");
    if (it == rel.end()) return unavailable("The JDK\'s version could not be read.", "the 'release' file has no JAVA_VERSION");
    std::string version = it->second;
    version.erase(std::remove(version.begin(), version.end(), '"'), version.end());
    return JdkInfo{home, leadingMajor(version), version};
}

namespace {

// `accept(folder)` for the chosen folder, else for the only child folder it accepts.
template <class T, class Accept>
Result<T> chooseFolder(const fs::path& chosen, const std::string& what, Accept accept) {
    Result<T> direct = accept(chosen);
    if (direct) return direct;
    std::optional<T> found;
    int matches = 0;
    std::error_code ec;
    for (fs::directory_iterator it(chosen, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code e2;
        if (!it->is_directory(e2)) continue;
        if (Result<T> child = accept(it->path())) {
            found = child.value();
            ++matches;
        }
    }
    if (matches == 1) return *found;
    if (matches > 1)
        return unavailable("That folder holds more than one " + what + " installation. Choose one of them.", pathToUtf8(chosen));
    return direct;
}

}  // namespace

Result<GhidraInstall> chooseGhidraFolder(const fs::path& chosen) {
    return chooseFolder<GhidraInstall>(chosen, "Ghidra", [](const fs::path& p) { return discoverGhidra(p); });
}

Result<JdkInfo> chooseJdkFolder(const fs::path& chosen, int requiredJavaMajor) {
    return chooseFolder<JdkInfo>(chosen, "Java", [requiredJavaMajor](const fs::path& p) -> Result<JdkInfo> {
        auto jdk = describeJdk(p);
        if (jdk && jdk.value().major < requiredJavaMajor)
            return unavailable("That is Java " + jdk.value().version + ", but Ghidra needs Java " + std::to_string(requiredJavaMajor) +
                                   " or newer.",
                               pathToUtf8(p));
        return jdk;
    });
}

GhidraOptions ghidraOptionsFromPreferences(storage::Store& store, const fs::path& appDir) {
    GhidraOptions options;
    options.appDirectory = appDir;
    storage::PreferenceService preferences(store);
    const auto folder = [&preferences](const char* key) -> std::optional<fs::path> {
        const auto entry = preferences.get(key);
        if (!entry || !entry.value().value.is_string()) return std::nullopt;
        return pathFromUtf8(entry.value().value.get<std::string>());
    };
    options.ghidraHome = folder("deep.ghidra_path");
    options.javaHome = folder("deep.java_path");
    return options;
}

Result<JdkInfo> resolveJdk(const GhidraInstall& ghidra, const std::optional<fs::path>& override, const fs::path& appDir) {
    std::vector<std::pair<fs::path, std::string>> candidates;
    if (override) candidates.push_back({*override, "configured Java folder"});
    if (auto shipped = shippedJdk(appDir); !shipped.empty()) candidates.push_back({shipped, "the Java that comes with Ludoris"});
    if (auto j = envPath(L"JAVA_HOME"); !j.empty()) candidates.push_back({j, "JAVA_HOME"});
    {
        wchar_t buf[MAX_PATH];
        wchar_t* filePart = nullptr;
        if (SearchPathW(nullptr, L"java.exe", nullptr, MAX_PATH, buf, &filePart) > 0) candidates.push_back({fs::path(buf).parent_path().parent_path(), "PATH"});
    }
    {
        const auto props = readProperties(ghidra.home / L"support" / L"launch.properties");
        const auto it = props.find("JAVA_HOME_OVERRIDE");
        if (it != props.end() && !it->second.empty()) candidates.push_back({pathFromUtf8(it->second), "Ghidra launch.properties"});
    }
    std::string lastProblem = "no Java installation was found";
    for (const auto& [home, origin] : candidates) {
        const auto jdk = describeJdk(home);
        if (!jdk) {
            lastProblem = origin + ": " + jdk.error().userMessage;
            continue;
        }
        if (jdk.value().major < ghidra.requiredJavaMajor) {
            lastProblem = origin + " is JDK " + jdk.value().version + ", but Ghidra " + ghidra.version + " needs JDK " +
                          std::to_string(ghidra.requiredJavaMajor) + " or newer";
            continue;
        }
        return jdk;
    }
    return unavailable("Deep analysis needs a JDK " + std::to_string(ghidra.requiredJavaMajor) + " or newer for Ghidra " + ghidra.version + ".", lastProblem,
                       "Choose a Java Development Kit folder under Preferences, or extract Ludoris again to restore the one it comes with.");
}

MetricStatus GhidraAnalyzer::capabilityStatus(const std::filesystem::path&, std::string& reason) const {
    const auto home = configuredGhidraHome(options_.ghidraHome, options_.appDirectory);
    if (!home) {
        reason = "no Ghidra folder is chosen";
        return MetricStatus::Unsupported;
    }
    auto g = discoverGhidra(*home);
    if (!g) {
        reason = g.error().userMessage;
        return MetricStatus::Unsupported;
    }
    auto j = resolveJdk(g.value(), options_.javaHome, options_.appDirectory);
    if (!j) {
        reason = j.error().userMessage + " (" + j.error().technicalDetail + ")";
        return MetricStatus::Unsupported;
    }
    reason = "Ghidra " + g.value().version + " with JDK " + j.value().version;
    return MetricStatus::Ok;
}

Result<DeepOutcome> GhidraAnalyzer::analyze(const fs::path& executable, const std::string& sha256, std::stop_token stop) {
    const auto home = configuredGhidraHome(options_.ghidraHome, options_.appDirectory);
    if (!home) return unavailable("Deep analysis is not available because no Ghidra folder is configured.", "GHIDRA_INSTALL_DIR is not set", "Choose the Ghidra folder under Preferences.");
    LUDORIS_TRY(install, discoverGhidra(*home));
    LUDORIS_TRY(jdk, resolveJdk(install.value(), options_.javaHome, options_.appDirectory));

    // ---- private working directory (created here, deleted afterwards) ----
    // Ghidra rejects project paths with an element that starts with '.', so a data folder such as "C:\\x\\.data" cannot
    // host the project; the per-user temp folder is used instead (still a fresh, randomly named folder owned by this call).
    const std::string workName = "ghidra-" + newId<OperationTag>().toString();
    fs::path work = root_.dir(storage::Dir::Tmp) / pathFromUtf8(workName);
    bool dotElement = false;
    for (const auto& part : work.relative_path())
        if (!part.empty() && part.native()[0] == L'.' ) dotElement = true;
    struct Cleanup {
        std::function<bool()> remove;
        ~Cleanup() {
            for (int i = 0; i < 20; ++i) {   // handles of a just-killed process can linger for a moment
                if (remove()) return;
                Sleep(250);
            }
            logWarn("inspection", "could not remove the temporary analysis folder");
        }
    } cleanup;
    // Every path on Java's command line must survive as narrow text, the work folder's included.
    if (!dotElement && fitsAnsiCodePage(work.wstring())) {
        LUDORIS_TRY(workOwned, root_.resolve(work));
        LUDORIS_CHECK(root_.ensureDirectory(workOwned.value()));
        cleanup.remove = [this, owned = workOwned.value()] { return static_cast<bool>(root_.removeTree(owned)); };
    } else {
        wchar_t tmp[MAX_PATH + 1];
        const DWORD tn = GetTempPathW(MAX_PATH, tmp);
        if (tn == 0 || tn > MAX_PATH) return makeError(ErrorCode::IoError, Subsystem::Inspection, "The system temporary folder could not be located.");
        work = fs::path(std::wstring(tmp, tn)) / pathFromUtf8("ludoris-" + workName);
        for (const auto& part : work.relative_path())
            if (!part.empty() && part.native()[0] == L'.') return unavailable("Deep analysis cannot run because the temporary folder path contains an element starting with '.'.");
        if (!fitsAnsiCodePage(work.wstring()))
            return unavailable("Deep analysis cannot run because the data and temporary folder names have characters Java cannot read.");
        std::error_code mk;
        fs::create_directories(work, mk);
        if (mk) return makeError(ErrorCode::IoError, Subsystem::Inspection, "The temporary analysis folder could not be created.", mk.message());
        cleanup.remove = [work] {
            std::error_code ec;
            fs::remove_all(fs::path(L"\\\\?\\" + work.wstring()), ec);   // remove_all does not follow links
            return !fs::exists(work, ec);
        };
    }

    for (const char* sub : {"proj", "settings", "cache", "jtmp", "scripts"}) {
        std::error_code ec;
        fs::create_directories(work / sub, ec);
        if (ec) return makeError(ErrorCode::IoError, Subsystem::Inspection, "The temporary analysis folder could not be created.", ec.message());
    }
    // A program in a folder Java cannot name is analyzed as a copy in the work folder, with its symbol file if one is beside it.
    fs::path input = executable;
    if (!fitsAnsiCodePage(executable.wstring())) {
        std::error_code ec;
        fs::create_directories(work / L"input", ec);
        const std::wstring name = executable.filename().wstring();
        input = work / L"input" / (fitsAnsiCodePage(name) ? name : L"program" + executable.extension().wstring());
        if (!ec) fs::copy_file(executable, input, ec);
        if (ec) return makeError(ErrorCode::IoError, Subsystem::Inspection, "The program could not be copied for analysis.", ec.message());
        const fs::path symbols = fs::path(executable).replace_extension(L".pdb");
        std::error_code ignored;
        if (fs::is_regular_file(symbols, ignored)) fs::copy_file(symbols, work / L"input" / symbols.filename(), ignored);
    }
    const fs::path watchFile = work / L"watch.txt";
    const fs::path outFile = work / L"export.json";
    const fs::path appLog = work / L"application.log";
    const fs::path scriptLog = work / L"script.log";
    auto writeText = [](const fs::path& p, const std::string& text) {
        std::ofstream f(p, std::ios::binary | std::ios::trunc);
        f << text;
        return static_cast<bool>(f);
    };
    if (!writeText(watchFile, watchFileContents()) || !writeText(work / L"scripts" / L"LudorisExport.java", kLudorisExportScript) ||
        !writeText(work / L"scripts" / L"LudorisPre.java", kLudorisPreScript))
        return makeError(ErrorCode::IoError, Subsystem::Inspection, "The analysis helper scripts could not be written.");

    // ---- isolation baseline: Ghidra's per-user folders must stay untouched ----
    const fs::path appData = envPath(L"APPDATA") / L"ghidra";
    const fs::path localAppData = envPath(L"LOCALAPPDATA") / L"ghidra";
    const DirState beforeApp = snapshotDir(appData), beforeLocal = snapshotDir(localAppData);

    // ---- command line: java.exe is started directly (Ghidra's .bat launcher would save its JDK choice under %APPDATA%) ----
    const fs::path javaExe = jdk.value().home / L"bin" / L"java.exe";
    std::vector<std::wstring> args = {L"-XX:ParallelGCThreads=2", L"-XX:CICompilerCount=2", L"-Xmx2G"};
    if (const fs::path profile = envPath(L"USERPROFILE"); !profile.empty() && fitsAnsiCodePage(profile.wstring())) args.push_back(L"-Duser.home=" + profile.wstring());
    for (auto& a : launchVmArgs(install.value().home / L"support" / L"launch.properties")) args.push_back(std::move(a));
    args.push_back(L"-Dapplication.settingsdir=" + (work / L"settings").wstring());
    args.push_back(L"-Dapplication.cachedir=" + (work / L"cache").wstring());
    args.push_back(L"-Djava.io.tmpdir=" + (work / L"jtmp").wstring());
    args.push_back(L"-cp");
    args.push_back((install.value().home / L"Ghidra" / L"Framework" / L"Utility" / L"lib" / L"Utility.jar").wstring());
    for (const wchar_t* a : {L"ghidra.Ghidra", L"ghidra.app.util.headless.AnalyzeHeadless"}) args.push_back(a);
    for (const std::wstring& a : std::vector<std::wstring>{
             (work / L"proj").wstring(), L"ludoris", L"-import", input.wstring(), L"-scriptPath", (work / L"scripts").wstring(), L"-preScript",
             L"LudorisPre.java", L"-postScript", L"LudorisExport.java", watchFile.wstring(), outFile.wstring(), std::to_wstring(options_.maxFunctionsPerApi),
             L"-deleteProject", L"-analysisTimeoutPerFile", std::to_wstring(options_.analysisTimeoutPerFileSeconds), L"-max-cpu",
             std::to_wstring(std::max(1, options_.maxCpu)), L"-log", appLog.wstring(), L"-scriptlog", scriptLog.wstring()})
        args.push_back(a);
    std::wstring commandLine = quoteArg(javaExe.wstring());
    for (const auto& a : args) commandLine += L" " + quoteArg(a);
    const std::wstring javaPath = javaExe.wstring();
    std::wstring env = buildEnvironment({{L"JAVA_HOME", jdk.value().home.wstring()}});

    UniqueHandle job(CreateJobObjectW(nullptr, nullptr));
    if (!job) return makeError(ErrorCode::Internal, Subsystem::Inspection, "A job object could not be created.", std::to_string(GetLastError()));
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION jobLimits{};
    jobLimits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (!SetInformationJobObject(job.get(), JobObjectExtendedLimitInformation, &jobLimits, sizeof jobLimits))
        return makeError(ErrorCode::Internal, Subsystem::Inspection, "The job object could not be configured.", std::to_string(GetLastError()));

    UniqueHandle nul(CreateFileW(L"NUL", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr));
    STARTUPINFOW si{};
    si.cb = sizeof si;
    si.dwFlags = STARTF_USESTDHANDLES;
    SetHandleInformation(nul.get(), HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT);
    si.hStdInput = si.hStdOutput = si.hStdError = nul.get();
    PROCESS_INFORMATION pi{};
    std::vector<wchar_t> mutableCmd(commandLine.begin(), commandLine.end());
    mutableCmd.push_back(L'\0');
    if (!CreateProcessW(javaPath.c_str(), mutableCmd.data(), nullptr, nullptr, TRUE, CREATE_SUSPENDED | CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT,
                        env.data(), work.c_str(), &si, &pi))
        return makeError(ErrorCode::ProviderFailure, Subsystem::Inspection, "The analysis tool could not be started.", "CreateProcess error " + std::to_string(GetLastError()));
    UniqueHandle process(pi.hProcess), thread(pi.hThread);
    if (!AssignProcessToJobObject(job.get(), process.get())) {
        TerminateProcess(process.get(), 1);
        return makeError(ErrorCode::Internal, Subsystem::Inspection, "The analysis tool could not be placed in its job object.", std::to_string(GetLastError()));
    }
    ResumeThread(thread.get());

    // ---- wait: cancellation and timeout kill the whole job ----
    const auto deadline = std::chrono::steady_clock::now() + options_.timeout;
    bool timedOut = false, canceled = false;
    for (;;) {
        const DWORD w = WaitForSingleObject(process.get(), 100);
        if (w == WAIT_OBJECT_0) break;
        if (stop.stop_requested()) { canceled = true; break; }
        if (std::chrono::steady_clock::now() > deadline) { timedOut = true; break; }
    }
    if (canceled || timedOut) {
        TerminateJobObject(job.get(), 1);
        WaitForSingleObject(process.get(), 5000);
        for (int i = 0; i < 100; ++i) {   // wait until every process of the job is gone so its files can be deleted
            JOBOBJECT_BASIC_ACCOUNTING_INFORMATION acct{};
            if (!QueryInformationJobObject(job.get(), JobObjectBasicAccountingInformation, &acct, sizeof acct, nullptr) || acct.ActiveProcesses == 0) break;
            Sleep(100);
        }
    }
    DWORD exitCode = 0;
    GetExitCodeProcess(process.get(), &exitCode);
    job.reset();   // kill-on-close reaps anything left

    auto readText = [](const fs::path& p) {
        std::ifstream f(p, std::ios::binary);
        std::stringstream ss;
        ss << f.rdbuf();
        return ss.str();
    };
    if (canceled) return makeError(ErrorCode::Canceled, Subsystem::Inspection, "Deep analysis was canceled.");
    if (timedOut)
        return makeError(ErrorCode::Timeout, Subsystem::Inspection, "Deep analysis took longer than the allowed time and was stopped.", std::to_string(options_.timeout.count()) + " s");

    DeepOutcome outcome;
    const DirState afterApp = snapshotDir(appData), afterLocal = snapshotDir(localAppData);
    const bool isolated = beforeApp == afterApp && beforeLocal == afterLocal;
    if (!isolated) outcome.notes.push_back("Ghidra wrote to its per-user folder (%APPDATA% or %LOCALAPPDATA% \\ghidra) despite the redirect; see docs/validation/B2.md.");

    std::error_code ec;
    if (!fs::is_regular_file(outFile, ec)) {
        std::string tail = readText(appLog);
        if (tail.size() > 1500) tail = tail.substr(tail.size() - 1500);
        return makeError(ErrorCode::ProviderFailure, Subsystem::Inspection, "Deep analysis finished without producing results.",
                         "exit code " + std::to_string(exitCode) + "; log tail: " + tail);
    }
    DeepExportLimits limits;
    if (fs::file_size(outFile, ec) > limits.maxFileBytes)
        return makeError(ErrorCode::LimitExceeded, Subsystem::Inspection, "The deep analysis output was larger than allowed and was discarded.");
    auto doc = nlohmann::json::parse(readText(outFile), nullptr, false);
    if (doc.is_discarded()) return makeError(ErrorCode::ParseError, Subsystem::Inspection, "The deep analysis output could not be read.");
    LUDORIS_TRY(parsed, evidenceFromDeepExport(doc, sha256, limits));
    outcome.evidence = std::move(parsed.value().evidence);
    outcome.analysisIncomplete = parsed.value().analysisIncomplete;
    outcome.details = std::move(parsed.value().details);
    outcome.details["javaVersion"] = jdk.value().version;
    outcome.details["isolationVerified"] = isolated;
    const std::string log = readText(appLog);
    if (log.find("Analysis timed out") != std::string::npos || log.find("analysis timeout") != std::string::npos) {
        outcome.analysisIncomplete = true;
        outcome.notes.push_back("Ghidra's analysis hit its per-file time limit; results are a lower bound.");
    }
    if (outcome.analysisIncomplete && outcome.notes.empty()) outcome.notes.push_back("Ghidra did not finish its automatic analysis.");
    return outcome;
}

}  // namespace ludoris::inspection
