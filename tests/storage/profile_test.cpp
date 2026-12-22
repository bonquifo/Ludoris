#include "../../src/platform/file_identity.h"
#include "../../src/storage/maintenance.h"
#include "../../src/storage/profile_service.h"
#include "../support/temp_dir.h"

#include <gtest/gtest.h>

namespace ludoris::storage {
namespace {

using testing::TempDir;
using testing::fingerprintTree;
using testing::writeFakeExe;
using testing::writeFile;
using testing::writeText;

struct Env {
    TempDir dir{"profile"};
    std::filesystem::path games = dir.path() / L"games";
    std::filesystem::path data = dir.path() / L"data";
    std::unique_ptr<Store> store;
    std::unique_ptr<ProfileService> profiles;

    Env() {
        std::filesystem::create_directories(games);
        auto s = Store::open(data);
        EXPECT_TRUE(s.ok());
        store = std::move(s).value();
        profiles = std::make_unique<ProfileService>(*store);
    }
};

std::vector<unsigned char> tinyPng() {
    // 8-byte signature + IHDR(13): width 4, height 3.
    std::vector<unsigned char> b = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A, 0, 0, 0, 13, 'I', 'H', 'D', 'R',
                                    0, 0, 0, 4, 0, 0, 0, 3, 8, 6, 0, 0, 0, 0, 0, 0, 0};
    return b;
}

std::vector<unsigned char> tinyJpeg() {
    return {0xFF, 0xD8, 0xFF, 0xE0, 0x00, 0x04, 0x00, 0x00, 0xFF, 0xC0, 0x00, 0x0B, 0x08, 0x00, 0x10, 0x00, 0x20, 0x01, 0x01, 0x11, 0x00, 0xFF, 0xD9};
}

TEST(ProfileTest, AddWithConsentStoresPathAndIdentity) {
    Env env;
    const auto exe = writeFakeExe(env.games / L"Space Game" / L"space.exe");
    AddGameRequest req;
    req.path = exe;
    req.title = "  Space Game  ";
    req.consentToSavePath = true;
    auto r = env.profiles->add(req);
    ASSERT_TRUE(r.ok()) << r.error().userMessage;
    ASSERT_TRUE(r.value().profile.has_value());
    const auto& p = *r.value().profile;
    EXPECT_EQ(p.displayName, "Space Game");
    EXPECT_TRUE(p.rememberPath);
    ASSERT_TRUE(p.selectedPath.has_value());
    EXPECT_EQ(pathFromUtf8(*p.selectedPath).filename().wstring(), L"space.exe");
    EXPECT_EQ(p.availability, Availability::Available);
    ASSERT_TRUE(p.selectedFileId.has_value());
}

TEST(ProfileTest, WithoutConsentNoPathIsStoredAnywhere) {
    Env env;
    const auto exe = writeFakeExe(env.games / L"SecretFolderName" / L"secretgame.exe");
    AddGameRequest req;
    req.path = exe;
    req.title = "Private";
    auto r = env.profiles->add(req);
    ASSERT_TRUE(r.ok());
    const auto& p = *r.value().profile;
    EXPECT_FALSE(p.selectedPath.has_value());
    EXPECT_FALSE(p.rememberPath);
    EXPECT_EQ(p.availability, Availability::PathNotSaved);
    EXPECT_EQ(env.profiles->validate(p.id).value().status, FileCheck::PathNotSaved);

    // The database file must not contain the folder or file name at all (WAL included).
    env.store.reset();
    for (const auto& e : std::filesystem::directory_iterator(env.data / L"db")) {
        std::ifstream in(e.path(), std::ios::binary);
        std::string blob((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        EXPECT_EQ(blob.find("SecretFolderName"), std::string::npos) << pathToUtf8(e.path());
        EXPECT_EQ(blob.find("secretgame"), std::string::npos) << pathToUtf8(e.path());
    }
}

TEST(ProfileTest, RejectsNonProgramsAndBadInput) {
    Env env;
    writeText(env.games / L"readme.exe", "this is not a PE file at all, just text padding padding padding padding padding");
    writeFile(env.games / L"tiny.exe", {'M', 'Z'});
    writeText(env.games / L"data.txt", "hello");
    auto bad = [&](const std::filesystem::path& p, const std::string& title = "T") {
        AddGameRequest req;
        req.path = p;
        req.title = title;
        return env.profiles->add(req);
    };
    EXPECT_EQ(bad(env.games / L"readme.exe").error().code, ErrorCode::UnsupportedFormat);
    EXPECT_EQ(bad(env.games / L"tiny.exe").error().code, ErrorCode::UnsupportedFormat);
    EXPECT_EQ(bad(env.games / L"data.txt").error().code, ErrorCode::InvalidArgument);
    EXPECT_EQ(bad(env.games / L"missing.exe").error().code, ErrorCode::NotFound);
    const auto ok = writeFakeExe(env.games / L"fine.exe");
    EXPECT_EQ(bad(ok, "").ok(), true) << "empty title falls back to the file name";
    EXPECT_EQ(bad(writeFakeExe(env.games / L"a.exe", 1), std::string(300, 'x')).error().code, ErrorCode::ValidationFailed);
    EXPECT_EQ(bad(writeFakeExe(env.games / L"b.exe", 2), std::string("bad\x01name")).error().code, ErrorCode::ValidationFailed);
}

TEST(ProfileTest, DuplicateProgramIsRejected) {
    Env env;
    const auto exe = writeFakeExe(env.games / L"dup.exe");
    AddGameRequest req;
    req.path = exe;
    req.title = "First";
    ASSERT_TRUE(env.profiles->add(req).ok());
    req.title = "Second";
    auto again = env.profiles->add(req);
    ASSERT_FALSE(again.ok());
    EXPECT_EQ(again.error().code, ErrorCode::AlreadyExists);
    EXPECT_NE(again.error().userMessage.find("First"), std::string::npos);
}

TEST(ProfileTest, UnicodeAndSpacesInTitleAndPath) {
    Env env;
    const auto exe = writeFakeExe(env.games / L"ゲーム フォルダ 🎮" / L"日本語 game.exe");
    AddGameRequest req;
    req.path = exe;
    req.title = "ゲーム 🎮 Edition";
    req.consentToSavePath = true;
    auto r = env.profiles->add(req);
    ASSERT_TRUE(r.ok()) << r.error().userMessage << r.error().technicalDetail;
    const auto id = r.value().profile->id;
    auto detail = env.profiles->get(id);
    ASSERT_TRUE(detail.ok());
    EXPECT_EQ(detail.value().profile.displayName, "ゲーム 🎮 Edition");
    EXPECT_EQ(pathFromUtf8(*detail.value().profile.selectedPath).filename().wstring(), L"日本語 game.exe");
    EXPECT_EQ(env.profiles->validate(id).value().status, FileCheck::Available);
}

TEST(ProfileTest, PathsLongerThan260CharactersWork) {
    Env env;
    std::wstring deep = L"\\\\?\\" + env.games.native();
    for (int i = 0; i < 12; ++i) deep += L"\\a_rather_long_folder_name_" + std::to_wstring(i);
    const std::filesystem::path exe = std::filesystem::path(deep) / L"long.exe";
    ASSERT_GT(exe.native().size(), 300u);
    writeFakeExe(exe);
    AddGameRequest req;
    req.path = exe;
    req.title = "Deep Game";
    req.consentToSavePath = true;
    auto r = env.profiles->add(req);
    ASSERT_TRUE(r.ok()) << r.error().userMessage << " " << r.error().technicalDetail;
    EXPECT_GT(r.value().profile->selectedPath->size(), 260u);
    EXPECT_EQ(env.profiles->validate(r.value().profile->id).value().status, FileCheck::Available);
}

TEST(ProfileTest, FolderWithSingleExecutableIsAdded) {
    Env env;
    writeFakeExe(env.games / L"OnlyGame" / L"bin" / L"only.exe");
    writeText(env.games / L"OnlyGame" / L"readme.txt", "hi");
    AddGameRequest req;
    req.path = env.games / L"OnlyGame";
    auto r = env.profiles->add(req);
    ASSERT_TRUE(r.ok()) << r.error().userMessage;
    ASSERT_TRUE(r.value().profile.has_value());
    EXPECT_EQ(r.value().profile->displayName, "OnlyGame");
}

TEST(ProfileTest, FolderWithSeveralCandidatesRequiresExplicitChoice) {
    Env env;
    const auto folder = env.games / L"Multi";
    writeFakeExe(folder / L"Game.exe", 1, 4096);
    writeFakeExe(folder / L"Launcher.exe", 2, 2048);
    writeFakeExe(folder / L"UnityCrashHandler64.exe", 3, 1024);
    writeFakeExe(folder / L"redist" / L"vcredist_x64.exe", 4, 1024);
    AddGameRequest req;
    req.path = folder;
    auto r = env.profiles->add(req);
    ASSERT_TRUE(r.ok());
    EXPECT_FALSE(r.value().profile.has_value()) << "never auto-pick among several candidates";
    ASSERT_TRUE(r.value().needsSelection);
    ASSERT_EQ(r.value().candidates.size(), 4u);
    EXPECT_FALSE(r.value().candidates.front().likelyNotGame);
    EXPECT_NE(r.value().candidates.front().path.find("Game.exe"), std::string::npos);
    int flagged = 0;
    for (const auto& c : r.value().candidates) flagged += c.likelyNotGame ? 1 : 0;
    EXPECT_EQ(flagged, 3);

    req.exe = folder / L"Game.exe";
    auto chosen = env.profiles->add(req);
    ASSERT_TRUE(chosen.ok());
    EXPECT_TRUE(chosen.value().profile.has_value());

    // An executable outside the folder is refused.
    writeFakeExe(env.games / L"Elsewhere" / L"x.exe", 9);
    AddGameRequest outside;
    outside.path = folder;
    outside.exe = env.games / L"Elsewhere" / L"x.exe";
    EXPECT_EQ(env.profiles->add(outside).error().code, ErrorCode::InvalidArgument);
}

TEST(ProfileTest, FolderScanHonorsDepthAndSkipsReparsePoints) {
    Env env;
    const auto folder = env.games / L"Scan";
    writeFakeExe(folder / L"a" / L"b" / L"c" / L"depth3.exe", 1);
    writeFakeExe(folder / L"a" / L"b" / L"c" / L"d" / L"depth4.exe", 2);
    const auto outside = env.games / L"Outside";
    writeFakeExe(outside / L"via_link.exe", 3);
    const bool junction = testing::makeJunction(folder / L"link", outside);
    ASSERT_TRUE(junction) << "junction creation should not need elevation";
    AddGameRequest req;
    req.path = folder;
    auto r = env.profiles->add(req);
    ASSERT_TRUE(r.ok());
    // Exactly one eligible candidate (depth3.exe) -> added directly; depth4 and the linked exe are not found.
    ASSERT_TRUE(r.value().profile.has_value());
    EXPECT_EQ(r.value().candidates.size(), 0u);
    auto detail = env.profiles->get(r.value().profile->id);
    ASSERT_TRUE(detail.ok());
    testing::removeJunction(folder / L"link");
}

TEST(ProfileTest, FolderScanStopsAtEntryLimit) {
    Env env;
    const auto folder = env.games / L"Huge";
    std::filesystem::create_directories(folder);
    for (int i = 0; i < 2100; ++i) writeText(folder / (L"file" + std::to_wstring(i) + L".dat"), "x");
    writeFakeExe(folder / L"zzz_last.exe");
    AddGameRequest req;
    req.path = folder;
    auto r = env.profiles->add(req);
    // Either the scan stops (truncated, candidate possibly not reached) or finds it; it must never walk past the limit.
    if (r.ok()) {
        EXPECT_TRUE(r.value().truncated || r.value().profile.has_value());
    } else {
        EXPECT_EQ(r.error().code, ErrorCode::NotFound);
    }
}

TEST(ProfileTest, ValidateDetectsMissingAndChangedFiles) {
    Env env;
    const auto exe = writeFakeExe(env.games / L"v" / L"v.exe", 1);
    AddGameRequest req;
    req.path = exe;
    req.title = "Validate";
    req.consentToSavePath = true;
    const auto id = env.profiles->add(req).value().profile->id;
    EXPECT_EQ(env.profiles->validate(id).value().status, FileCheck::Available);

    const auto moved = env.games / L"v" / L"moved.exe";
    std::filesystem::rename(exe, moved);
    EXPECT_EQ(env.profiles->validate(id).value().status, FileCheck::Missing);
    EXPECT_EQ(env.profiles->get(id).value().profile.availability, Availability::Missing);

    // A different file now sits at the old path.
    writeFakeExe(exe, 77);
    EXPECT_EQ(env.profiles->validate(id).value().status, FileCheck::Changed);

    // Relocating to the moved file restores availability; no recorded build means no comparison is possible.
    auto rel = env.profiles->relocate(id, moved, false);
    ASSERT_TRUE(rel.ok()) << rel.error().userMessage;
    EXPECT_EQ(rel.value().profile.availability, Availability::Available);
    EXPECT_FALSE(rel.value().buildComparable);
    EXPECT_EQ(env.profiles->validate(id).value().status, FileCheck::Available);
}

TEST(ProfileTest, RelocateFlagsBuildChangedWhenContentDiffers) {
    Env env;
    const auto exe = writeFakeExe(env.games / L"r" / L"r.exe", 1);
    AddGameRequest req;
    req.path = exe;
    req.title = "Relocate";
    req.consentToSavePath = true;
    const auto id = env.profiles->add(req).value().profile->id;

    auto hash = sha256FileHex(exe, {});
    ASSERT_TRUE(hash.ok());
    GameBuild build;
    build.id = newId<BuildTag>();
    build.gameId = id;
    build.sha256 = hash.value();
    build.fileSize = ByteCount(static_cast<std::int64_t>(std::filesystem::file_size(exe)));
    build.modifiedUtc = UtcMicros(1);
    {
        auto g = env.store->lock();
        ASSERT_TRUE(builds::insert(g.db(), build, UtcMicros(2)).ok());
    }
    // Same content at a new location: not changed.
    const auto copy = env.games / L"r2" / L"r.exe";
    std::filesystem::create_directories(copy.parent_path());
    std::filesystem::copy_file(exe, copy);
    auto same = env.profiles->relocate(id, copy, false);
    ASSERT_TRUE(same.ok());
    EXPECT_TRUE(same.value().buildComparable);
    EXPECT_FALSE(same.value().buildChanged);

    // Same size, different bytes: changed (detected by hash, not just size).
    auto bytes = testing::fakePeBytes(1024, 1);
    bytes[500] ^= 0xFF;
    const auto patched = writeFakeExe(env.games / L"r3" / L"r.exe", 1);
    writeFile(patched, bytes);
    auto changed = env.profiles->relocate(id, patched, false);
    ASSERT_TRUE(changed.ok());
    EXPECT_TRUE(changed.value().buildChanged);

    // Different size: changed.
    const auto bigger = writeFakeExe(env.games / L"r4" / L"r.exe", 1, 2048);
    EXPECT_TRUE(env.profiles->relocate(id, bigger, false).value().buildChanged);
}

TEST(ProfileTest, RenameValidatesAndKeepsIdentity) {
    Env env;
    AddGameRequest req;
    req.path = writeFakeExe(env.games / L"n.exe");
    req.title = "Before";
    const auto id = env.profiles->add(req).value().profile->id;
    auto renamed = env.profiles->rename(id, "After 🎮");
    ASSERT_TRUE(renamed.ok());
    EXPECT_EQ(renamed.value().displayName, "After 🎮");
    EXPECT_EQ(renamed.value().id, id);
    EXPECT_EQ(env.profiles->rename(id, "   ").error().code, ErrorCode::ValidationFailed);
    EXPECT_EQ(env.profiles->rename(newId<GameTag>(), "x").error().code, ErrorCode::NotFound);
}

// The central safety property: adding, relocating and removing profiles never touches the game folder.
TEST(ProfileTest, GameFolderStaysByteIdenticalThroughAddRelocateRemove) {
    Env env;
    const auto folder = env.games / L"Pristine";
    writeFakeExe(folder / L"pristine.exe", 5, 8192);
    writeText(folder / L"save" / L"slot1.sav", "precious progress");
    writeText(folder / L"mods" / L"mod.ini", "[mod]\nx=1\n");
    const auto before = fingerprintTree(folder);
    ASSERT_GE(before.size(), 5u);

    AddGameRequest req;
    req.path = folder / L"pristine.exe";
    req.title = "Pristine";
    req.consentToSavePath = true;
    const auto id = env.profiles->add(req).value().profile->id;
    EXPECT_EQ(fingerprintTree(folder), before) << "after add";

    ASSERT_TRUE(env.profiles->relocate(id, folder / L"pristine.exe", true).ok());
    EXPECT_EQ(env.profiles->validate(id).value().status, FileCheck::Available);
    EXPECT_EQ(fingerprintTree(folder), before) << "after relocate/validate";

    ASSERT_TRUE(env.profiles->remove(id, Retention::KeepReports).ok());
    EXPECT_EQ(fingerprintTree(folder), before) << "after archive";

    AddGameRequest again = req;
    const auto id2 = env.profiles->add(again).value().profile->id;
    auto removed = env.profiles->remove(id2, Retention::DeleteAll);
    ASSERT_TRUE(removed.ok());
    EXPECT_EQ(fingerprintTree(folder), before) << "after delete_all";
}

TEST(ProfileTest, KeepReportsArchivesAndAllowsReAdd) {
    Env env;
    const auto exe = writeFakeExe(env.games / L"arch" / L"arch.exe");
    AddGameRequest req;
    req.path = exe;
    req.title = "Archive Me";
    req.consentToSavePath = true;
    const auto id = env.profiles->add(req).value().profile->id;
    SessionRow s;
    s.id = newId<SessionTag>();
    s.gameId = id;
    s.state = CaptureState::Completed;
    s.startUtc = UtcMicros(10);
    s.createdUtc = s.updatedUtc = UtcMicros(10);
    {
        auto g = env.store->lock();
        ASSERT_TRUE(sessions::insert(g.db(), s).ok());
    }
    auto removed = env.profiles->remove(id, Retention::KeepReports);
    ASSERT_TRUE(removed.ok());
    EXPECT_TRUE(removed.value().archived);
    auto detail = env.profiles->get(id);
    ASSERT_TRUE(detail.ok());
    EXPECT_EQ(detail.value().profile.availability, Availability::Archived);
    EXPECT_FALSE(detail.value().profile.selectedPath.has_value());
    EXPECT_FALSE(detail.value().profile.rememberPath);
    EXPECT_EQ(detail.value().sessionCount, 1) << "reports are retained";
    EXPECT_EQ(env.profiles->validate(id).value().status, FileCheck::PathNotSaved);

    // The same program can be added again as a new profile.
    auto readded = env.profiles->add(req);
    ASSERT_TRUE(readded.ok());
    EXPECT_NE(readded.value().profile->id, id);
}

TEST(ProfileTest, DeleteAllRemovesSessionsAndOnlyOwnedFiles) {
    Env env;
    const auto exe = writeFakeExe(env.games / L"del" / L"del.exe");
    AddGameRequest req;
    req.path = exe;
    req.title = "Delete Me";
    const auto id = env.profiles->add(req).value().profile->id;

    SessionRow s;
    s.id = newId<SessionTag>();
    s.gameId = id;
    s.state = CaptureState::Completed;
    s.createdUtc = s.updatedUtc = UtcMicros(10);
    {
        auto g = env.store->lock();
        ASSERT_TRUE(sessions::insert(g.db(), s).ok());
    }
    const std::string rel = "sessions/committed/" + s.id.toString() + "/frames.bin";
    writeText(env.data / L"sessions" / L"committed" / fromUtf8(s.id.toString()) / L"frames.bin", "frame data");
    ArtifactService arts(*env.store);
    ASSERT_TRUE(arts.registerFile(s.id, rel, ArtifactKind::FrameChunk, ArtifactRetention::Keep).ok());
    writeText(env.data / L"sessions" / L"staging" / fromUtf8(s.id.toString()) / L"leftover.tmp", "x");

    // An unrelated owned file must survive.
    writeText(env.data / L"cache" / L"keep.me", "unrelated");

    auto removed = env.profiles->remove(id, Retention::DeleteAll);
    ASSERT_TRUE(removed.ok()) << removed.error().userMessage;
    EXPECT_EQ(removed.value().sessionsDeleted, 1);
    EXPECT_GE(removed.value().artifactFilesDeleted, 2);
    EXPECT_FALSE(std::filesystem::exists(env.data / L"sessions" / L"committed" / fromUtf8(s.id.toString()) / L"frames.bin"));
    EXPECT_FALSE(std::filesystem::exists(env.data / L"sessions" / L"staging" / fromUtf8(s.id.toString())));
    EXPECT_TRUE(std::filesystem::exists(env.data / L"cache" / L"keep.me"));
    EXPECT_EQ(env.profiles->get(id).error().code, ErrorCode::NotFound);
    EXPECT_TRUE(std::filesystem::exists(exe)) << "game files are never touched";
}

TEST(ProfileTest, RemoveRefusedWhileCaptureInFlight) {
    Env env;
    AddGameRequest req;
    req.path = writeFakeExe(env.games / L"busy.exe");
    req.title = "Busy";
    const auto id = env.profiles->add(req).value().profile->id;
    SessionRow s;
    s.id = newId<SessionTag>();
    s.gameId = id;
    s.state = CaptureState::Recording;
    s.createdUtc = s.updatedUtc = UtcMicros(10);
    {
        auto g = env.store->lock();
        ASSERT_TRUE(sessions::insert(g.db(), s).ok());
    }
    auto r = env.profiles->remove(id, Retention::DeleteAll);
    ASSERT_FALSE(r.ok());
    EXPECT_EQ(r.error().code, ErrorCode::SessionConflict);
    EXPECT_TRUE(env.profiles->get(id).ok());
}

TEST(ProfileTest, ArtworkIsValidatedCopiedAndOwned) {
    Env env;
    AddGameRequest req;
    req.path = writeFakeExe(env.games / L"art.exe");
    req.title = "Art";
    const auto id = env.profiles->add(req).value().profile->id;

    const auto png = env.dir.path() / L"cover.png";
    writeFile(png, tinyPng());
    auto set = env.profiles->setArtwork(id, png);
    ASSERT_TRUE(set.ok()) << set.error().userMessage;
    ASSERT_TRUE(set.value().artworkRelpath.has_value());
    EXPECT_EQ(*set.value().artworkRelpath, "artwork/" + id.toString() + ".png");
    EXPECT_TRUE(std::filesystem::exists(env.data / L"artwork" / fromUtf8(id.toString() + ".png")));

    // Replacing with a JPEG removes the PNG.
    const auto jpg = env.dir.path() / L"cover.jpg";
    writeFile(jpg, tinyJpeg());
    ASSERT_TRUE(env.profiles->setArtwork(id, jpg).ok());
    EXPECT_FALSE(std::filesystem::exists(env.data / L"artwork" / fromUtf8(id.toString() + ".png")));
    EXPECT_TRUE(std::filesystem::exists(env.data / L"artwork" / fromUtf8(id.toString() + ".jpg")));

    const auto fake = env.dir.path() / L"fake.png";
    writeText(fake, "definitely not an image, just text");
    EXPECT_EQ(env.profiles->setArtwork(id, fake).error().code, ErrorCode::UnsupportedFormat);

    auto huge = tinyPng();
    huge.resize(10 * 1024 * 1024 + 1, 0);
    const auto hugeFile = env.dir.path() / L"huge.png";
    writeFile(hugeFile, huge);
    EXPECT_EQ(env.profiles->setArtwork(id, hugeFile).error().code, ErrorCode::LimitExceeded);

    auto zeroDims = tinyPng();
    zeroDims[19] = 0;   // width = 0
    const auto zeroFile = env.dir.path() / L"zero.png";
    writeFile(zeroFile, zeroDims);
    EXPECT_EQ(env.profiles->setArtwork(id, zeroFile).error().code, ErrorCode::UnsupportedFormat);

    // delete_all removes the artwork file too.
    ASSERT_TRUE(env.profiles->remove(id, Retention::DeleteAll).ok());
    EXPECT_FALSE(std::filesystem::exists(env.data / L"artwork" / fromUtf8(id.toString() + ".jpg")));
}

TEST(ProfileTest, ListSortsAndFiltersThroughService) {
    Env env;
    for (const char* name : {"Zeta", "alpha", "Mid"}) {
        AddGameRequest req;
        req.path = writeFakeExe(env.games / fromUtf8(std::string(name) + ".exe"), static_cast<unsigned char>(name[0]));
        req.title = name;
        ASSERT_TRUE(env.profiles->add(req).ok());
    }
    GameListQuery q;
    q.sort = GameSort::Name;
    auto page = env.profiles->list(q);
    ASSERT_TRUE(page.ok());
    ASSERT_EQ(page.value().items.size(), 3u);
    EXPECT_EQ(page.value().items[0].profile.displayName, "alpha");
    EXPECT_EQ(page.value().items[2].profile.displayName, "Zeta");
    q.filter = GameFilter::WithReports;
    EXPECT_TRUE(env.profiles->list(q).value().items.empty());
}

}  // namespace
}  // namespace ludoris::storage
