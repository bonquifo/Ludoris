#pragma once
// "Watch for game launches": notices that a game from the library has started, so that a recording can be armed for it.
// It looks only at which programs are running, keeps nothing about other processes, and reports each launch once.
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

struct WatchedGame {
    GameId id;
    std::string name;
    std::filesystem::path program;      // the saved path
    std::string fileId;                 // identity of the file that was added or last inspected
};

struct RunningGame {
    GameId id;
    std::string name;
    std::uint32_t pid = 0;
    bool updated = false;               // runs from the saved path, but the file there was replaced: inspect it first
};

// Games that can be watched: the path was saved and the game is still in the library.
Result<std::vector<WatchedGame>> watchedGames(storage::Store& store);

class GameWatch {
public:
    explicit GameWatch(std::unique_ptr<capture::IProcessSystem> system);

    // The first running watched game that was not reported before. All processes of that game count as reported.
    std::optional<RunningGame> scan(const std::vector<WatchedGame>& games);
    // A process already being recorded (or recorded by hand) is not reported again.
    void markHandled(std::uint32_t pid, std::int64_t creationFiletime);

private:
    std::unique_ptr<capture::IProcessSystem> system_;
    std::set<std::pair<std::uint32_t, std::int64_t>> handled_;   // (pid, creation time)
};

}  // namespace ludoris::application
