#include "open_programs.h"

#include "game_identity.h"

#include "../inspection/inspection_service.h"
#include "../platform/text.h"
#include "../storage/preferences.h"
#include "../storage/profile_service.h"

#include <windows.h>

#include <algorithm>
#include <map>

namespace ludoris::application {
namespace {

namespace fs = std::filesystem;

constexpr const char* kIgnoredKey = "background.ignored_programs";

// Programs that fill the screen without being games.
constexpr const wchar_t* kNotGames[] = {
    L"chrome.exe",   L"msedge.exe",  L"firefox.exe",  L"brave.exe",    L"opera.exe",     L"vivaldi.exe",
    L"vlc.exe",      L"mpc-hc.exe",  L"mpc-hc64.exe", L"mpc-be64.exe", L"mpv.exe",       L"potplayermini64.exe",
    L"wmplayer.exe", L"kodi.exe",    L"plex.exe",     L"spotify.exe",  L"powerpnt.exe",  L"winword.exe",
    L"excel.exe",    L"acrobat.exe", L"acrord32.exe", L"teams.exe",    L"ms-teams.exe",  L"zoom.exe",
    L"discord.exe",  L"slack.exe",   L"obs64.exe",    L"code.exe",     L"devenv.exe",    L"windowsterminal.exe",
    L"mstsc.exe",    L"parsecd.exe", L"moonlight.exe", L"vmconnect.exe", L"blender.exe", L"steamwebhelper.exe"};

// Windows paths and names compare without regard to case.
bool sameText(const std::wstring& a, const std::wstring& b) {
    return CompareStringOrdinal(a.c_str(), static_cast<int>(a.size()), b.c_str(), static_cast<int>(b.size()), TRUE) == CSTR_EQUAL;
}

bool isInside(const fs::path& file, const fs::path& folder) {
    if (folder.empty()) return false;
    const std::wstring prefix = (folder / L"").wstring();
    return file.wstring().size() > prefix.size() && sameText(file.wstring().substr(0, prefix.size()), prefix);
}

std::optional<capture::ProcessInfo> lookAt(capture::IProcessSystem& processes, std::uint32_t pid, const ProgramFilter& filter) {
    if (pid == 0 || pid == 4 || pid == filter.ownPid) return std::nullopt;
    const auto info = processes.inspect(pid);
    if (!info || info.value().exited || isInside(info.value().imagePath, filter.windowsDirectory)) return std::nullopt;
    return info.value();
}

}  // namespace

ProgramFilter systemProgramFilter() {
    ProgramFilter filter;
    filter.ownPid = GetCurrentProcessId();
    wchar_t folder[MAX_PATH];
    const UINT length = GetSystemWindowsDirectoryW(folder, MAX_PATH);
    if (length > 0 && length < MAX_PATH) filter.windowsDirectory = fs::path(std::wstring(folder, length));
    return filter;
}

std::vector<OpenProgram> openPrograms(capture::IDesktopWindows& windows, capture::IProcessSystem& processes,
                                      const ProgramFilter& filter) {
    std::vector<OpenProgram> out;
    for (const auto& window : windows.list()) {
        const auto info = lookAt(processes, window.pid, filter);
        if (!info) continue;
        const auto known = std::find_if(out.begin(), out.end(), [&](const OpenProgram& p) {
            return sameText(p.program.wstring(), info->imagePath.wstring());
        });
        if (known == out.end()) {
            out.push_back({window.pid, info->creationFiletime, info->imagePath, window.title, window.fullScreen});
            continue;
        }
        known->fullScreen = known->fullScreen || window.fullScreen;
        if (known->title.empty()) known->title = window.title;
    }
    std::stable_sort(out.begin(), out.end(), [](const OpenProgram& a, const OpenProgram& b) {
        if (a.fullScreen != b.fullScreen) return a.fullScreen;
        return a.title < b.title;
    });
    return out;
}

Result<LibraryPrograms> libraryPrograms(storage::Store& store) {
    LibraryPrograms out;
    storage::ProfileService profiles(store);
    storage::GameListQuery query;
    query.pageSize = 200;
    for (;;) {
        LUDORIS_TRY(page, profiles.list(query));
        for (const auto& item : page.value().items) {
            if (item.profile.selectedFileId) out.fileIds.insert(*item.profile.selectedFileId);
            if (item.profile.selectedPath) out.paths.push_back(pathFromUtf8(*item.profile.selectedPath));
        }
        if (!page.value().nextCursor) return out;
        query.cursor = page.value().nextCursor;
    }
}

std::vector<std::string> ignoredPrograms(storage::Store& store) {
    std::vector<std::string> out;
    storage::PreferenceService preferences(store);
    const auto entry = preferences.get(kIgnoredKey);
    if (!entry || !entry.value().value.is_string()) return out;
    const auto list = nlohmann::json::parse(entry.value().value.get<std::string>(), nullptr, false);
    if (!list.is_array()) return out;
    for (const auto& item : list)
        if (item.is_string()) out.push_back(item.get<std::string>());
    return out;
}

Status ignoreProgram(storage::Store& store, const fs::path& program) {
    std::vector<std::string> list = ignoredPrograms(store);
    const std::string path = pathToUtf8(program);
    if (std::find(list.begin(), list.end(), path) != list.end()) return Ok();
    list.push_back(path);
    const auto* definition = storage::findPreference(kIgnoredKey);
    const auto room = static_cast<std::size_t>(definition && definition->max ? *definition->max : 0);
    std::string text = nlohmann::json(list).dump();
    while (text.size() > room && !list.empty()) {   // the oldest refusals make way
        list.erase(list.begin());
        text = nlohmann::json(list).dump();
    }
    storage::PreferenceService preferences(store);
    LUDORIS_CHECK(preferences.set(kIgnoredKey, nlohmann::json(text)));
    return Ok();
}

NewGameFinder::NewGameFinder(std::unique_ptr<capture::IDesktopWindows> windows, std::unique_ptr<capture::IProcessSystem> processes,
                             ProgramFilter filter)
    : windows_(std::move(windows)), processes_(std::move(processes)), filter_(std::move(filter)) {}

std::optional<OpenProgram> NewGameFinder::scan(const LibraryPrograms& library, const std::vector<std::string>& ignored) {
    const auto previous = std::exchange(seen_, std::nullopt);
    for (const auto& window : windows_->list()) {
        if (!window.foreground || !window.fullScreen) continue;
        const auto info = lookAt(*processes_, window.pid, filter_);
        if (!info) return std::nullopt;
        const std::wstring path = info->imagePath.wstring();
        const std::wstring name = info->imagePath.filename().wstring();
        const auto same = [&path](const fs::path& other) { return sameText(path, other.wstring()); };
        if (std::any_of(std::begin(kNotGames), std::end(kNotGames), [&](const wchar_t* n) { return sameText(name, n); }) ||
            std::any_of(asked_.begin(), asked_.end(), same) || std::any_of(library.paths.begin(), library.paths.end(), same) ||
            std::any_of(ignored.begin(), ignored.end(), [&](const std::string& p) { return same(pathFromUtf8(p)); }))
            return std::nullopt;
        const auto fileId = processes_->imageFileId(info->imagePath);
        if (!fileId || library.fileIds.contains(fileId.value())) return std::nullopt;

        seen_ = std::make_pair(window.pid, info->creationFiletime);
        if (previous != seen_) return std::nullopt;   // not yet: something only just came to the front
        asked_.push_back(info->imagePath);
        return OpenProgram{window.pid, info->creationFiletime, info->imagePath, window.title, true};
    }
    return std::nullopt;
}

bool NewGameFinder::inFront(std::uint32_t pid) {
    const auto windows = windows_->list();
    return std::any_of(windows.begin(), windows.end(),
                       [pid](const capture::TopWindow& w) { return w.pid == pid && w.foreground && w.fullScreen; });
}

Result<AddedProgram> addProgram(storage::Store& store, const fs::path& program) {
    storage::ProfileService profiles(store);
    storage::AddGameRequest request;
    request.path = program;
    request.consentToSavePath = true;
    LUDORIS_TRY(added, profiles.add(request));
    if (!added.value().profile)
        return makeError(ErrorCode::InvalidArgument, Subsystem::Storage, "That is a folder, not a program.", pathToUtf8(program));
    AddedProgram out;
    out.id = added.value().profile->id;
    (void)identifyProfile(store, out.id, systemIdentitySources(), program);
    inspection::InspectionService inspector(store);
    if (const auto inspected = inspector.inspect(out.id, {}); !inspected) out.warning = inspected.error().userMessage;
    return out;
}

}  // namespace ludoris::application
