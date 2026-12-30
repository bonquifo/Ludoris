// The settings file a game gets: the player's choice, else one found once by the game's name and remembered. Temp folders
// and a temp store; the files are made up.
#include "application/settings_capture.h"
#include "platform/text.h"
#include "platform/uuid_gen.h"
#include "support/temp_dir.h"

#include <gtest/gtest.h>

namespace ludoris::application {
namespace {

namespace fs = std::filesystem;
namespace st = inspection::settings;
using ::ludoris::testing::writeText;

constexpr const char* kFile = "[Video]\nwidth=2560\nheight=1440\nvsync=0\nmaxfps=120\n";

struct World {
    ::ludoris::testing::TempDir dir{"settings-capture"};
    std::unique_ptr<storage::Store> store = storage::Store::open(dir.path() / "data").value();
    GameId game = newId<GameTag>();
    fs::path exe = dir.path() / "common" / "Made Up Quest" / "quest.exe";
    fs::path folder = dir.path() / "Documents" / "Made Up Quest";
    st::SettingsRoots roots;

    World() {
        roots.documents = dir.path() / "Documents";
        roots.userPrefix = L"Software\\LudorisTest\\nothing";
        storage::GameRow row;
        row.profile.id = game;
        row.profile.displayName = "Made Up Quest";
        row.profile.selectedPath = pathToUtf8(exe);
        row.profile.rememberPath = true;
        row.profile.createdUtc = row.profile.updatedUtc = UtcMicros(1);
        row.pathIdentity = std::string(64, 'a');
        auto guard = store->lock();
        EXPECT_TRUE(storage::games::insert(guard.db(), row).ok());
    }
    st::GameSettingsRequest request() { return settingsRequest(*store, game, exe, roots); }
    std::string source() {
        auto guard = store->lock();
        const auto row = storage::games::settingsFile(guard.db(), game);
        return row && row.value() ? row.value()->source : std::string("none");
    }
};

TEST(SettingsRequest, AFileIsFoundOnceAndThenTakenFromMemory) {
    World w;
    EXPECT_FALSE(w.request().foundFile.has_value());
    EXPECT_EQ(w.source(), "none") << "nothing found, so the next launch looks again";

    writeText(w.folder / "quest.ini", kFile);
    ASSERT_TRUE(w.request().foundFile.has_value());
    EXPECT_EQ(w.source(), "found");

    // A file that would score higher does not displace the remembered one.
    writeText(w.folder / "other.ini", std::string(kFile) + "upscaler=fsr\n");
    EXPECT_EQ(w.request().foundFile->filename(), "quest.ini");

    // The remembered file is gone: it looks again.
    fs::remove(w.folder / "quest.ini");
    EXPECT_EQ(w.request().foundFile->filename(), "other.ini");
}

TEST(SettingsRequest, ThePlayersChoiceAndRefusalAreKept) {
    World w;
    writeText(w.folder / "quest.ini", kFile);
    ASSERT_TRUE(w.request().foundFile.has_value());

    ASSERT_TRUE(chooseSettingsFile(*w.store, w.game, std::nullopt).ok());
    EXPECT_EQ(w.source(), "declined");
    EXPECT_FALSE(w.request().foundFile.has_value()) << "told to stop reading it";
    EXPECT_FALSE(w.request().chosenFile.has_value());

    const fs::path mine = w.dir.path() / "mine.ini";
    writeText(mine, kFile);
    ASSERT_TRUE(chooseSettingsFile(*w.store, w.game, mine).ok());
    EXPECT_EQ(w.request().chosenFile, mine);
    EXPECT_FALSE(w.request().foundFile.has_value());
    EXPECT_EQ(w.source(), "player");
}

}  // namespace
}  // namespace ludoris::application
