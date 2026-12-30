// Titles, launchers and cover art from synthetic launcher files and a fake installed-programs list.
#include "application/game_identity.h"
#include "inspection/launchers/launcher_catalog.h"
#include "storage/profile_service.h"
#include "support/fake_registry.h"
#include "support/temp_dir.h"

#include <gtest/gtest.h>

namespace {

using namespace ludoris;
using namespace ludoris::inspection;
using ludoris::testing::FakeRegistry;
using ludoris::testing::TempDir;
using ludoris::testing::writeFakeExe;
using ludoris::testing::writeFile;
using ludoris::testing::writeText;
namespace fs = std::filesystem;

std::vector<unsigned char> png(int width, int height) {
    std::vector<unsigned char> b{0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n', 0, 0, 0, 13, 'I', 'H', 'D', 'R'};
    for (const int v : {width, height})
        for (int shift = 24; shift >= 0; shift -= 8) b.push_back(static_cast<unsigned char>((v >> shift) & 0xFF));
    b.resize(64, 0);
    return b;
}

struct Launchers : ::testing::Test {
    TempDir dir{"launchers"};
    FakeRegistry registry;
    fs::path programData = dir / L"ProgramData";

    LauncherSources sources() { return {programData, &registry}; }
    LauncherMatch identify(const fs::path& exe) { return identifyGame(exe, sources()); }

    fs::path steamGame(const std::string& folder, const std::string& name, const std::string& appId = "4200") {
        const fs::path apps = dir / L"library" / L"steamapps";
        writeText(apps / ("appmanifest_" + appId + ".acf"),
                  "\"AppState\"\n{\n\t\"appid\"\t\t\"" + appId + "\"\n\t\"name\"\t\t\"" + name + "\"\n\t\"installdir\"\t\t\"" + folder + "\"\n}\n");
        return writeFakeExe(apps / L"common" / fromUtf8(folder) / L"bin" / L"game.exe", 1);
    }
    void uninstall(const std::wstring& key, const std::wstring& name, const fs::path& location, const std::wstring& uninstaller,
                   const std::wstring& publisher = {}) {
        registry.entries.push_back({key, name, location.wstring(), uninstaller, publisher});
    }
};

TEST_F(Launchers, SteamTitleComesFromTheManifestWithoutStoreMarks) {
    const auto m = identify(steamGame("Fixture Quest", "Fixture Quest\xC2\xAE II\xE2\x84\xA2"));
    EXPECT_EQ(m.launcher, "steam");
    EXPECT_EQ(m.title, "Fixture Quest II");
    EXPECT_EQ(m.titleSource, TitleSource::Launcher);
    EXPECT_EQ(m.appId, "4200");
    EXPECT_EQ(m.evidence, "Steam manifest appmanifest_4200.acf");
}

TEST_F(Launchers, EpicManifestNamesTheGameAndAnOversizedOneIsSkipped) {
    const fs::path game = dir / L"Epic Games" / L"Rocket";
    const auto exe = writeFakeExe(game / L"Binaries" / L"Win64" / L"rocket.exe", 2);
    const fs::path manifests = programData / L"Epic" / L"EpicGamesLauncher" / L"Data" / L"Manifests";
    nlohmann::json item{{"DisplayName", "Rocket Fixture"}, {"InstallLocation", pathToUtf8(game)}, {"CatalogItemId", "abc123"}};
    writeText(manifests / L"a.item", item.dump());
    writeText(manifests / L"broken.item", "{not json");
    auto big = item;
    big["DisplayName"] = "Too big";
    big["pad"] = std::string(2 * 1024 * 1024, 'x');
    writeText(manifests / L"0big.item", big.dump());
    const auto m = identify(exe);
    EXPECT_EQ(m.launcher, "epic");
    EXPECT_EQ(m.title, "Rocket Fixture");
    EXPECT_EQ(m.appId, "abc123");
}

TEST_F(Launchers, GogInfoFileAboveTheProgram) {
    const fs::path game = dir / L"Witch";
    const auto exe = writeFakeExe(game / L"bin" / L"x64" / L"witch.exe", 3);
    writeText(game / L"goggame-123.info", R"({"name":"Witch Fixture","gameId":"123"})");
    const auto m = identify(exe);
    EXPECT_EQ(m.launcher, "gog");
    EXPECT_EQ(m.title, "Witch Fixture");
    EXPECT_EQ(m.appId, "123");
}

TEST_F(Launchers, XboxConfigNamesTheGameAndAResourceNameIsNotResolved) {
    const fs::path game = dir / L"XboxGames" / L"Halo Fixture" / L"Content";
    const auto exe = writeFakeExe(game / L"halo.exe", 4);
    writeText(game / L"MicrosoftGame.config",
              R"(<Game><ShellVisuals DefaultDisplayName="Halo &amp; Fixture" /></Game>)");
    EXPECT_EQ(identify(exe).title, "Halo & Fixture");
    writeText(game / L"MicrosoftGame.config", R"(<Game><ShellVisuals DefaultDisplayName="ms-resource:Title" /></Game>)");
    const auto m = identify(exe);
    EXPECT_EQ(m.launcher, "xbox");
    EXPECT_EQ(m.title, "Content");
    EXPECT_EQ(m.titleSource, TitleSource::Folder);
}

TEST_F(Launchers, InstalledProgramsListNamesTheLauncherByRule) {
    struct Case {
        std::string launcher;
        std::wstring key, uninstaller, publisher;
    };
    const std::vector<Case> cases = {
        {"battlenet", L"Warcraft III", L"\"C:\\ProgramData\\Battle.net\\Agent\\Blizzard Uninstaller.exe\" --uid=w3", L"Blizzard Entertainment"},
        {"ea", L"{1111}", L"\"C:\\Program Files\\Common Files\\EAInstaller\\x\\Cleanup.exe\" uninstall_game", L"Electronic Arts"},
        {"ubisoft", L"Uplay Install 410", L"\"C:\\Ubisoft\\upc.exe\" uplay://uninstall/410", L"Ubisoft"},
        {"rockstar", L"GTA", L"\"C:\\Program Files\\Rockstar Games\\Launcher\\uninstall.exe\"", L""},
        {"riot", L"Riot Game x", L"\"C:\\Riot Games\\Riot Client\\RiotClientServices.exe\" --uninstall-product=x", L"Riot Games, Inc"},
        {"amazon", L"AmazonX", L"\"C:\\Amazon Games\\App\\Amazon Game Remover.exe\" -p x", L""},
        {"gog", L"GOG1", L"\"C:\\x\\unins000.exe\"", L"GOG.com"},
        {"none", L"Indie", L"\"C:\\x\\unins000.exe\"", L"A Studio"},
    };
    unsigned char salt = 10;
    for (const auto& c : cases) {
        registry.entries.clear();
        const fs::path folder = dir / fromUtf8("g-" + c.launcher);
        const auto exe = writeFakeExe(folder / L"game.exe", salt++);
        uninstall(c.key, L"Listed " + fromUtf8(c.launcher), folder, c.uninstaller, c.publisher);
        const auto m = identify(exe);
        EXPECT_EQ(m.launcher, c.launcher);
        EXPECT_EQ(m.titleSource, TitleSource::Uninstall);
        EXPECT_EQ(m.title, "Listed " + c.launcher);
    }
}

TEST_F(Launchers, LongestInstallLocationWinsAndDriveRootsAreIgnored) {
    const fs::path outer = dir / L"Suite";
    const fs::path inner = outer / L"Inner";
    const auto exe = writeFakeExe(inner / L"game.exe", 20);
    uninstall(L"root", L"Drive Root", exe.root_path(), L"x");
    uninstall(L"outer", L"The Suite", outer, L"x");
    uninstall(L"inner", L"The Game", inner, L"x");
    EXPECT_EQ(identify(exe).title, "The Game");
    registry.entries.clear();
    uninstall(L"root", L"Drive Root", exe.root_path(), L"x");
    const auto m = identify(exe);
    EXPECT_EQ(m.launcher, "");
    EXPECT_EQ(m.title, "Inner");
}

TEST_F(Launchers, ItchFolderAndGenericFoldersAreSkippedForTitles) {
    const auto exe = writeFakeExe(dir / L"itch" / L"apps" / L"Tiny Game" / L"bin" / L"tiny.exe", 21);
    const auto m = identify(exe);
    EXPECT_EQ(m.launcher, "itch");
    EXPECT_EQ(m.title, "Tiny Game");
    const auto plain = writeFakeExe(dir / L"My Game" / L"Binaries" / L"Win64" / L"plain.exe", 22);
    EXPECT_EQ(identify(plain).title, "My Game");
    EXPECT_EQ(identify(plain).launcher, "");
    EXPECT_EQ(launcherLabel(""), "Launcher not identified");
    EXPECT_EQ(launcherLabel("none"), "No launcher");
}

TEST_F(Launchers, ProductNameIsUsedUnlessItIsGeneric) {
    const fs::path a = dir / L"some folder" / L"x.exe";
    fs::create_directories(a.parent_path());
    fs::copy_file(LUDORIS_FX_TITLED, a);
    EXPECT_EQ(identify(a).title, "Fixture Quest");
    EXPECT_EQ(identify(a).titleSource, TitleSource::Version);
    const fs::path b = dir / L"other folder" / L"y.exe";
    fs::create_directories(b.parent_path());
    fs::copy_file(LUDORIS_FX_GENERIC, b);
    EXPECT_EQ(identify(b).title, "other folder");
}

TEST_F(Launchers, MalformedSteamManifestFallsBackToTheFolder) {
    const fs::path apps = dir / L"lib2" / L"steamapps";
    writeText(apps / L"appmanifest_1.acf", "garbage \"appid\" ");
    const auto exe = writeFakeExe(apps / L"common" / L"Lost Game" / L"lost.exe", 23);
    const auto m = identify(exe);
    EXPECT_EQ(m.launcher, "");
    EXPECT_EQ(m.title, "Lost Game");
}

TEST_F(Launchers, CoverArtInBothSteamLayouts) {
    const fs::path root = dir / L"Steam";
    uninstall(L"Steam", L"Steam", {}, L"\"" + (root / L"uninstall.exe").wstring() + L"\"");
    const auto exe = steamGame("Art Game", "Art Game", "77");
    const auto roots = steamRoots(exe, sources());
    EXPECT_FALSE(steamCoverArt(roots, "77"));
    writeFile(root / L"appcache" / L"librarycache" / L"77_library_600x900.jpg", png(600, 900));
    ASSERT_TRUE(steamCoverArt(roots, "77"));
    EXPECT_EQ(steamCoverArt(roots, "77")->file.filename(), L"77_library_600x900.jpg");
    fs::remove(root / L"appcache" / L"librarycache" / L"77_library_600x900.jpg");
    const fs::path perApp = root / L"appcache" / L"librarycache" / L"77" / L"abcd";
    writeFile(perApp / L"header.png", png(460, 215));
    writeFile(perApp / L"small.png", png(100, 150));
    writeFile(perApp / L"library_600x900_2x.png", png(600, 900));
    EXPECT_EQ(steamCoverArt(roots, "77")->file.filename(), L"library_600x900_2x.png");
    fs::remove(perApp / L"library_600x900_2x.png");
    EXPECT_EQ(steamCoverArt(roots, "77")->file.filename(), L"header.png");   // nothing portrait: the widest enough
    EXPECT_FALSE(steamCoverArt(roots, "../77"));
}

struct Identity : Launchers {
    std::unique_ptr<storage::Store> store = storage::Store::open(dir / L"data").value();
    application::IdentitySources identity;
    fs::path steamRoot = dir / L"Steam";

    Identity() {
        auto fake = std::make_shared<FakeRegistry>();
        fake->entries.push_back({L"Steam", L"Steam", L"", L"\"" + (steamRoot / L"uninstall.exe").wstring() + L"\"", L""});
        identity = {programData, fake};
    }
    GameId add(const fs::path& exe) {
        storage::ProfileService profiles(*store);
        storage::AddGameRequest request;
        request.path = exe;
        request.consentToSavePath = true;
        return profiles.add(request).value().profile->id;
    }
    GameProfile profile(const GameId& id) { return storage::ProfileService(*store).get(id).value().profile; }
};

TEST_F(Identity, GivesTheOfficialTitleLauncherAndCover) {
    const auto exe = steamGame("PathFixtureSteam", "Path Fixture 2", "91");
    writeFile(steamRoot / L"appcache" / L"librarycache" / L"91" / L"library_600x900.jpg", png(600, 900));
    const auto id = add(exe);
    EXPECT_EQ(profile(id).displayName, "game");
    const auto r = application::identifyProfile(*store, id, identity);
    ASSERT_TRUE(r) << r.error().technicalDetail;
    EXPECT_TRUE(r.value().titleChanged);
    EXPECT_TRUE(r.value().artworkChanged);
    const auto p = profile(id);
    EXPECT_EQ(p.displayName, "Path Fixture 2");
    EXPECT_EQ(p.titleSource, TitleSource::Launcher);
    EXPECT_EQ(p.launcher, "steam");
    EXPECT_EQ(p.launcherAppId, "91");
    EXPECT_EQ(p.artworkSource, "launcher");
    EXPECT_EQ(application::identifyPending(*store, identity).value(), 0) << "an unchanged cover is not copied again";
}

TEST_F(Identity, NeverReplacesThePlayersNamePictureOrLauncher) {
    const auto exe = steamGame("Keep", "Store Name", "92");
    writeFile(steamRoot / L"appcache" / L"librarycache" / L"92" / L"library_600x900.jpg", png(600, 900));
    const auto id = add(exe);
    storage::ProfileService profiles(*store);
    ASSERT_TRUE(profiles.rename(id, "My Name"));
    writeFile(dir / L"mine.png", png(300, 400));
    ASSERT_TRUE(profiles.setArtwork(id, dir / L"mine.png"));
    ASSERT_TRUE(application::setLauncher(*store, id, "gog", identity).ok());
    ASSERT_TRUE(application::identifyProfile(*store, id, identity));
    auto p = profile(id);
    EXPECT_EQ(p.displayName, "My Name");
    EXPECT_EQ(p.launcher, "gog");
    EXPECT_EQ(p.artworkSource, "player");
    ASSERT_TRUE(application::removePicture(*store, id, identity).ok());
    p = profile(id);
    EXPECT_FALSE(p.artworkSource == "player");
    ASSERT_TRUE(application::setLauncher(*store, id, "auto", identity).ok());
    p = profile(id);
    EXPECT_EQ(p.launcher, "steam");
    EXPECT_EQ(p.artworkSource, "launcher") << "the launcher's cover comes back once the launcher is detected";
    EXPECT_FALSE(application::setLauncher(*store, id, "origin", identity).ok());
}

TEST_F(Identity, PendingPassLooksOnceAndRecordsNothingFound) {
    const auto exe = writeFakeExe(dir / L"Lonely" / L"lonely.exe", 30);
    const auto id = add(exe);
    EXPECT_EQ(application::identifyPending(*store, identity).value(), 1);
    EXPECT_EQ(profile(id).launcherSource, "none");
    EXPECT_FALSE(profile(id).launcher);
    EXPECT_EQ(application::identifyPending(*store, identity).value(), 0);
}

}  // namespace
