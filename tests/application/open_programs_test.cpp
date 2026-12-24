// Finding a game that is not in the library: against a scripted desktop, and adding this test program's own file.
#include "application/open_programs.h"
#include "platform/text.h"
#include "storage/profile_service.h"
#include "support/temp_dir.h"

#include <gtest/gtest.h>

#include <windows.h>

#include <map>

namespace {

using namespace ludoris;
using namespace ludoris::application;

struct Desktop {
    std::vector<capture::TopWindow> windows;
    std::map<std::uint32_t, std::filesystem::path> programs;
    std::map<std::uint32_t, std::int64_t> created;

    void run(std::uint32_t pid, const std::filesystem::path& program, const std::string& title, bool fullScreen, bool foreground) {
        programs[pid] = program;
        created[pid] = 100;
        windows.push_back({pid, title, fullScreen, foreground});
    }
};

class Windows final : public capture::IDesktopWindows {
public:
    explicit Windows(Desktop& d) : desktop_(d) {}
    std::vector<capture::TopWindow> list() override { return desktop_.windows; }

private:
    Desktop& desktop_;
};

class Processes final : public capture::IProcessSystem {
public:
    explicit Processes(Desktop& d) : desktop_(d) {}
    std::vector<std::uint32_t> enumerate() override { return {}; }
    Result<capture::ProcessInfo> inspect(std::uint32_t pid) override {
        const auto it = desktop_.programs.find(pid);
        if (it == desktop_.programs.end()) return makeError(ErrorCode::Denied, Subsystem::Capture, "not allowed");
        return capture::ProcessInfo{pid, desktop_.created[pid], it->second, false};
    }
    Result<std::string> imageFileId(const std::filesystem::path& image) override { return "id of " + pathToUtf8(image.filename()); }
    Result<UniqueHandle> pin(std::uint32_t, std::int64_t) override {
        return makeError(ErrorCode::Unsupported, Subsystem::Capture, "never used here");
    }

private:
    Desktop& desktop_;
};

const ProgramFilter kFilter{7, L"C:\\Windows"};
const std::filesystem::path kGame = L"C:\\Games\\Synthetic\\game.exe";

struct Finder {
    Desktop desktop;
    NewGameFinder finder{std::make_unique<Windows>(desktop), std::make_unique<Processes>(desktop), kFilter};
    LibraryPrograms library;
    std::vector<std::string> ignored;

    std::optional<OpenProgram> look() { return finder.scan(library, ignored); }
    std::optional<OpenProgram> lookTwice() {
        EXPECT_FALSE(look()) << "one look is not enough";
        return look();
    }
};

TEST(OpenPrograms, ListsEachProgramOnceWithFullScreenOnesFirst) {
    Desktop desktop;
    desktop.run(10, L"C:\\Tools\\editor.exe", "Notes", false, true);
    desktop.run(11, kGame, "", false, false);
    desktop.windows.push_back({11, "Synthetic Game", true, false});
    desktop.run(7, L"C:\\Ludoris\\ludoris.exe", "Ludoris", false, false);
    desktop.run(12, L"C:\\WINDOWS\\explorer.exe", "Folder", false, false);
    desktop.windows.push_back({99, "Protected", false, false});   // may not be looked at
    Windows windows(desktop);
    Processes processes(desktop);

    const auto found = openPrograms(windows, processes, kFilter);
    ASSERT_EQ(found.size(), 2u);
    EXPECT_EQ(found[0].program, kGame);
    EXPECT_EQ(found[0].title, "Synthetic Game");
    EXPECT_TRUE(found[0].fullScreen);
    EXPECT_EQ(found[1].title, "Notes");
}

TEST(NewGameFinder, AsksOnceAboutAProgramThatStaysInFrontFullScreen) {
    Finder f;
    f.desktop.run(11, kGame, "Synthetic Game", true, true);
    const auto found = f.lookTwice();
    ASSERT_TRUE(found);
    EXPECT_EQ(found->program, kGame);
    EXPECT_EQ(found->pid, 11u);
    EXPECT_TRUE(f.finder.inFront(11));
    EXPECT_FALSE(f.look()) << "asked once";

    f.desktop.created[11] = 200;   // started again later
    EXPECT_FALSE(f.look());
    EXPECT_FALSE(f.look()) << "not again while Ludoris runs";

    f.desktop.windows.front().foreground = false;
    EXPECT_FALSE(f.finder.inFront(11));
}

TEST(NewGameFinder, LeavesAloneWhatIsNotAGameInFront) {
    for (const auto& [program, fullScreen, foreground] :
         std::vector<std::tuple<std::filesystem::path, bool, bool>>{{kGame, false, true},
                                                                     {kGame, true, false},
                                                                     {L"C:\\Program Files\\Google\\Chrome.EXE", true, true},
                                                                     {L"C:\\Windows\\System32\\app.exe", true, true}}) {
        Finder f;
        f.desktop.run(11, program, "x", fullScreen, foreground);
        EXPECT_FALSE(f.look()) << pathToUtf8(program);
        EXPECT_FALSE(f.look()) << pathToUtf8(program);
    }
}

TEST(NewGameFinder, SkipsLibraryGamesAndRefusedPrograms) {
    Finder byPath, byFile, refused;
    for (Finder* f : {&byPath, &byFile, &refused}) f->desktop.run(11, kGame, "Synthetic Game", true, true);
    byPath.library.paths.push_back(L"c:\\games\\synthetic\\GAME.exe");
    byFile.library.fileIds.insert("id of game.exe");
    refused.ignored.push_back(pathToUtf8(kGame));
    for (Finder* f : {&byPath, &byFile, &refused}) {
        EXPECT_FALSE(f->look());
        EXPECT_FALSE(f->look());
    }
}

TEST(NewGameFinder, SomethingElseInBetweenStartsTheCountAgain) {
    Finder f;
    f.desktop.run(11, kGame, "Synthetic Game", true, true);
    EXPECT_FALSE(f.look());
    f.desktop.windows.front().foreground = false;
    EXPECT_FALSE(f.look());
    f.desktop.windows.front().foreground = true;
    EXPECT_FALSE(f.look());
    EXPECT_TRUE(f.look());
}

std::filesystem::path thisProgram() {
    wchar_t buffer[32768];
    const DWORD n = GetModuleFileNameW(nullptr, buffer, static_cast<DWORD>(std::size(buffer)));
    return std::filesystem::path(std::wstring(buffer, n));
}

TEST(AddProgram, AddsItWithItsPathAndInspectsItAndItIsThenKnown) {
    ::ludoris::testing::TempDir dir{"open-programs"};
    auto store = storage::Store::open(dir.path() / "data");
    ASSERT_TRUE(store.ok());
    const auto added = addProgram(*store.value(), thisProgram());
    ASSERT_TRUE(added.ok()) << added.error().userMessage;
    EXPECT_EQ(added.value().warning, "");

    storage::ProfileService profiles(*store.value());
    const auto game = profiles.get(added.value().id);
    ASSERT_TRUE(game.ok());
    EXPECT_TRUE(game.value().profile.selectedPath.has_value());
    EXPECT_FALSE(game.value().builds.empty());

    const auto library = libraryPrograms(*store.value());
    ASSERT_TRUE(library.ok());
    EXPECT_EQ(library.value().paths.size(), 1u);
    EXPECT_EQ(library.value().fileIds.size(), 1u);
    EXPECT_FALSE(addProgram(*store.value(), thisProgram()).ok()) << "it is in the library already";
}

TEST(IgnoredPrograms, AreRememberedAndTheOldestMakeWay) {
    ::ludoris::testing::TempDir dir{"open-programs"};
    auto store = storage::Store::open(dir.path() / "data");
    ASSERT_TRUE(store.ok());
    EXPECT_TRUE(ignoredPrograms(*store.value()).empty());
    ASSERT_TRUE(ignoreProgram(*store.value(), kGame).ok());
    ASSERT_TRUE(ignoreProgram(*store.value(), kGame).ok());
    EXPECT_EQ(ignoredPrograms(*store.value()), std::vector<std::string>{pathToUtf8(kGame)});

    const std::wstring longName(900, L'a');
    for (int i = 0; i < 40; ++i)
        ASSERT_TRUE(ignoreProgram(*store.value(), L"C:\\" + longName + std::to_wstring(i) + L".exe").ok()) << i;
    const auto kept = ignoredPrograms(*store.value());
    ASSERT_FALSE(kept.empty());
    EXPECT_LT(kept.size(), 40u);
    EXPECT_NE(kept.back().find("39.exe"), std::string::npos) << "the newest is kept";
}

}  // namespace
