// The launch watcher against a scripted process list: what counts as the game, and that each launch is reported once.
#include "application/game_watch.h"
#include "platform/uuid_gen.h"
#include "storage/profile_service.h"
#include "support/temp_dir.h"

#include <gtest/gtest.h>

#include <windows.h>

#include <map>

namespace {

using namespace ludoris;
using namespace ludoris::application;

class Processes final : public capture::IProcessSystem {
public:
    struct Process {
        capture::ProcessInfo info;
        std::string fileId;
    };
    std::map<std::uint32_t, Process> running;
    int identityReads = 0;

    void start(std::uint32_t pid, const std::filesystem::path& image, const std::string& fileId, std::int64_t created = 100) {
        running[pid] = {{pid, created, image, false}, fileId};
    }
    std::vector<std::uint32_t> enumerate() override {
        std::vector<std::uint32_t> out{0, 4};
        for (const auto& [pid, process] : running) out.push_back(pid);
        return out;
    }
    Result<capture::ProcessInfo> inspect(std::uint32_t pid) override {
        const auto it = running.find(pid);
        if (it == running.end()) return makeError(ErrorCode::NotFound, Subsystem::Capture, "gone");
        return it->second.info;
    }
    Result<std::string> imageFileId(const std::filesystem::path& image) override {
        ++identityReads;
        for (const auto& [pid, process] : running)
            if (process.info.imagePath == image) return process.fileId;
        return makeError(ErrorCode::NotFound, Subsystem::Capture, "gone");
    }
    Result<UniqueHandle> pin(std::uint32_t, std::int64_t) override {
        return makeError(ErrorCode::Unsupported, Subsystem::Capture, "the watcher never opens the game for longer");
    }
};

struct Watch {
    Processes* processes;
    GameWatch watch;
    std::vector<WatchedGame> games{{newId<GameTag>(), "Synthetic Game", L"C:\\Games\\Synthetic\\game.exe", "file-1"}};
    Watch() : Watch(std::make_unique<Processes>()) {}
    explicit Watch(std::unique_ptr<Processes> p) : processes(p.get()), watch(std::move(p)) {}
};

TEST(GameWatch, ReportsALaunchOnce) {
    Watch w;
    EXPECT_FALSE(w.watch.scan(w.games));
    w.processes->start(10, L"C:\\Games\\Synthetic\\GAME.EXE", "file-1");
    const auto found = w.watch.scan(w.games);
    ASSERT_TRUE(found);
    EXPECT_EQ(found->id, w.games[0].id);
    EXPECT_EQ(found->pid, 10u);
    EXPECT_FALSE(found->updated);
    EXPECT_FALSE(w.watch.scan(w.games)) << "the same process is not recorded again";
}

TEST(GameWatch, ANewProcessOfTheGameIsANewLaunchEvenWithAReusedId) {
    Watch w;
    w.processes->start(10, L"C:\\Games\\Synthetic\\game.exe", "file-1", 100);
    ASSERT_TRUE(w.watch.scan(w.games));
    w.processes->start(10, L"C:\\Games\\Synthetic\\game.exe", "file-1", 200);
    EXPECT_TRUE(w.watch.scan(w.games));
}

TEST(GameWatch, ProcessesOfOneGameStartedTogetherAreOneLaunch) {
    Watch w;
    w.processes->start(10, L"C:\\Games\\Synthetic\\game.exe", "file-1");
    w.processes->start(11, L"C:\\Games\\Synthetic\\game.exe", "file-1");
    ASSERT_TRUE(w.watch.scan(w.games));
    EXPECT_FALSE(w.watch.scan(w.games));
}

TEST(GameWatch, AnotherProgramWithTheSameNameIsNotTheGame) {
    Watch w;
    w.processes->start(10, L"C:\\Elsewhere\\game.exe", "file-2");
    EXPECT_FALSE(w.watch.scan(w.games));
}

TEST(GameWatch, TheSavedPathWithAReplacedFileIsReportedAsUpdated) {
    Watch w;
    w.processes->start(10, L"C:\\Games\\Synthetic\\game.exe", "file-2");
    const auto found = w.watch.scan(w.games);
    ASSERT_TRUE(found);
    EXPECT_TRUE(found->updated);
}

TEST(GameWatch, AHandledProcessIsIgnoredAndUnrelatedProgramsAreNotRead) {
    Watch w;
    w.processes->start(10, L"C:\\Games\\Synthetic\\game.exe", "file-1", 100);
    w.processes->start(11, L"C:\\Windows\\notepad.exe", "file-9");
    w.watch.markHandled(10, 100);
    EXPECT_FALSE(w.watch.scan(w.games));
    EXPECT_EQ(w.processes->identityReads, 0);
}

TEST(GameWatch, OnlyGamesWithASavedPathThatAreStillInTheLibraryAreWatched) {
    ::ludoris::testing::TempDir dir{"watch"};
    auto store = storage::Store::open(dir.path() / "data");
    ASSERT_TRUE(store.ok());
    storage::ProfileService profiles(*store.value());
    const auto add = [&](const wchar_t* name, unsigned char salt, bool savePath) {
        storage::AddGameRequest request;
        request.path = ::ludoris::testing::writeFakeExe(dir.path() / L"games" / name / L"game.exe", salt);
        request.title = std::filesystem::path(name).string();
        request.consentToSavePath = savePath;
        return profiles.add(request).value().profile->id;
    };
    const auto watched = add(L"saved", 1, true);
    (void)add(L"not-saved", 2, false);
    const auto removed = add(L"removed", 3, true);
    ASSERT_TRUE(profiles.remove(removed, Retention::KeepReports).ok());

    const auto games = watchedGames(*store.value());
    ASSERT_TRUE(games.ok()) << games.error().technicalDetail;
    ASSERT_EQ(games.value().size(), 1u);
    EXPECT_EQ(games.value()[0].id, watched);
    EXPECT_FALSE(games.value()[0].fileId.empty());
}

}  // namespace
