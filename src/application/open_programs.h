#pragma once
// Finding a game that is not in the library yet: the list of running programs with a window (shown when the player asks
// for it), and, while watching, a full-screen program worth asking about. Nothing is added without the player's say-so,
// and nothing is kept about programs they did not choose or refuse.
#include "../capture/desktop_windows.h"
#include "../capture/process_watcher.h"
#include "../storage/store.h"

#include <filesystem>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace ludoris::application {

struct OpenProgram {
    std::uint32_t pid = 0;
    std::int64_t creationFiletime = 0;
    std::filesystem::path program;
    std::string title;          // its window's caption; may be empty
    bool fullScreen = false;
};

// Never offered: Ludoris itself and whatever is part of Windows.
struct ProgramFilter {
    std::uint32_t ownPid = 0;
    std::filesystem::path windowsDirectory;
};
ProgramFilter systemProgramFilter();

// One entry for each program that has a window and may be looked at; full-screen ones first, then by caption.
std::vector<OpenProgram> openPrograms(capture::IDesktopWindows& windows, capture::IProcessSystem& processes, const ProgramFilter& filter);

// What the library already holds, so that it is not offered again.
struct LibraryPrograms {
    std::set<std::string> fileIds;
    std::vector<std::filesystem::path> paths;
};
Result<LibraryPrograms> libraryPrograms(storage::Store& store);

// Programs the player said are not games (full paths).
std::vector<std::string> ignoredPrograms(storage::Store& store);
Status ignoreProgram(storage::Store& store, const std::filesystem::path& program);

class NewGameFinder {
public:
    NewGameFinder(std::unique_ptr<capture::IDesktopWindows> windows, std::unique_ptr<capture::IProcessSystem> processes,
                  ProgramFilter filter);

    // The program filling the screen in front of the player, if it is worth asking about: there on two looks in a row,
    // not in the library, not refused, not a known browser or media player, and not asked about before.
    std::optional<OpenProgram> scan(const LibraryPrograms& library, const std::vector<std::string>& ignored);
    // Whether that process still fills the screen in front of the player.
    bool inFront(std::uint32_t pid);

private:
    std::unique_ptr<capture::IDesktopWindows> windows_;
    std::unique_ptr<capture::IProcessSystem> processes_;
    ProgramFilter filter_;
    std::optional<std::pair<std::uint32_t, std::int64_t>> seen_;   // the candidate of the last look
    std::vector<std::filesystem::path> asked_;
};

struct AddedProgram {
    GameId id;
    std::string warning;        // why its files could not be inspected; empty when they were
};
// Adds the program to the library, remembering its path so that it can be watched, and inspects it.
Result<AddedProgram> addProgram(storage::Store& store, const std::filesystem::path& program);

}  // namespace ludoris::application
