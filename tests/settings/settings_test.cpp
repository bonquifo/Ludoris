// WP4 settings readers: recognized keys only, known locations, read-only, and the Detected conditions they give.
#include "inspection/settings/conditions_fill.h"
#include "inspection/settings/settings_parse.h"
#include "inspection/settings/take_snapshot.h"
#include "platform/text.h"
#include "platform/uuid_gen.h"
#include "support/temp_dir.h"

#include <gtest/gtest.h>

#include <algorithm>

namespace ludoris::inspection::settings {
namespace {

namespace fs = std::filesystem;
using testing::TempDir;
using testing::fingerprintTree;
using testing::writeText;

std::vector<SettingItem> itemsOf(const std::string& text, TextFormat format) {
    return recognizedItems(parseSettings(text, format));
}

std::string valueOf(const std::vector<SettingItem>& items, const std::string& key) {
    const auto it = std::ranges::find(items, key, &SettingItem::key);
    return it == items.end() ? std::string("<absent>") : it->value;
}

// A test-owned registry tree under HKCU, removed when the test ends.
struct TestRegistry {
    std::wstring prefix = L"Software\\LudorisTest\\" + fromUtf8(newUuid().toString());
    ~TestRegistry() { RegDeleteTreeW(HKEY_CURRENT_USER, prefix.c_str()); }
    void set(const std::wstring& key, const std::wstring& name, DWORD value) const {
        const std::wstring full = prefix + L"\\" + key;
        RegSetKeyValueW(HKEY_CURRENT_USER, full.c_str(), name.c_str(), REG_DWORD, &value, sizeof value);
    }
    void setText(const std::wstring& key, const std::wstring& name, const std::wstring& value) const {
        const std::wstring full = prefix + L"\\" + key;
        RegSetKeyValueW(HKEY_CURRENT_USER, full.c_str(), name.c_str(), REG_SZ, value.c_str(),
                        static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t)));
    }
};

SettingsRoots testRoots(const TempDir& dir, const TestRegistry& registry) {
    SettingsRoots roots;
    roots.documents = dir.path() / "Documents";
    roots.savedGames = dir.path() / "Saved Games";
    roots.localAppData = dir.path() / "AppData";
    roots.roamingAppData = dir.path() / "Roaming";
    roots.localAppDataLow = dir.path() / "LocalLow";
    roots.userPrefix = registry.prefix;
    roots.machineRoot = HKEY_CURRENT_USER;
    roots.machinePrefix = registry.prefix + L"\\Machine";
    return roots;
}

TEST(SettingsParse, IniKeepsRecognizedKeysAndSkipsUnrealArrayEdits) {
    const auto items = itemsOf(
        "; comment\r\n[ScalabilityGroups]\r\nsg.ShadowQuality=3\r\n[/Script/Engine.GameUserSettings]\r\n"
        "bUseVSync=False\r\nFrameRateLimit=117.000000\r\n+Paths=../Content\r\nServerPassword=hunter2\r\n",
        TextFormat::Ini);
    EXPECT_EQ(valueOf(items, "sg.ShadowQuality"), "3");
    EXPECT_EQ(valueOf(items, "bUseVSync"), "False");
    EXPECT_EQ(valueOf(items, "FrameRateLimit"), "117.000000");
    EXPECT_EQ(items.size(), 3u) << "nothing but recognized keys";
}

TEST(SettingsParse, GenericKeysCountOnlyInsideAVideoSection) {
    const auto items = itemsOf("[Audio]\nwidth=5\n[Video]\nwidth=3840\nheight=2160\n", TextFormat::Ini);
    EXPECT_EQ(valueOf(items, "width"), "3840");
    EXPECT_EQ(valueOf(items, "height"), "2160");
}

TEST(SettingsParse, ALaterDuplicateReplacesAnEarlierOne) {
    const auto items = itemsOf("maxfps=60\nMaxFPS=144\n", TextFormat::Ini);
    ASSERT_EQ(items.size(), 1u);
    EXPECT_EQ(items[0].value, "144");
}

TEST(SettingsParse, JsonNestedAndNameValuePairs) {
    const auto items = itemsOf(R"({"graphics":{"width":1920,"vsync":true},
        "options":[{"name":"fpsLimit","value":120}],"secret":{"token":"abc"}})",
                               TextFormat::Json);
    EXPECT_EQ(valueOf(items, "width"), "1920");
    EXPECT_EQ(valueOf(items, "vsync"), "true");
    EXPECT_EQ(valueOf(items, "fpsLimit"), "120");
    EXPECT_EQ(items.size(), 3u);
}

TEST(SettingsParse, XmlElementsAttributesAndValuePairs) {
    const auto items = itemsOf(R"(<?xml version="1.0"?><settings><!-- <vsync>off</vsync> -->
        <Resolution width="2560" height="1440"/><MaxFPS>240</MaxFPS><option name="VSync" value="1"/>
        <Player>someone</Player></settings>)",
                               TextFormat::Xml);
    EXPECT_EQ(valueOf(items, "width"), "2560");
    EXPECT_EQ(valueOf(items, "height"), "1440");
    EXPECT_EQ(valueOf(items, "MaxFPS"), "240");
    EXPECT_EQ(valueOf(items, "VSync"), "1");
    EXPECT_EQ(items.size(), 4u);
}

TEST(SettingsParse, MalformedAndHostileInputGivesNothingExtra) {
    EXPECT_TRUE(itemsOf("{\"width\": ", TextFormat::Json).empty());
    EXPECT_TRUE(itemsOf(std::string(5000, '['), TextFormat::Json).empty());
    EXPECT_TRUE(itemsOf("<a><b><c", TextFormat::Xml).empty());
    const auto items = itemsOf("maxfps=1\x1B[31m\xE2\x80\xAE" + std::string(200, '9') + "\n", TextFormat::Ini);
    ASSERT_EQ(items.size(), 1u);
    EXPECT_EQ(items[0].value.find('\x1B'), std::string::npos);
    EXPECT_EQ(items[0].value.find("\xE2\x80\xAE"), std::string::npos);
    EXPECT_EQ(items[0].value.size(), kMaxValueChars);
}

TEST(SettingsParse, Utf16WithAByteOrderMarkIsRead) {
    const std::wstring wide = L"maxfps=75\r\n";
    std::string bytes = "\xFF\xFE";
    bytes.append(reinterpret_cast<const char*>(wide.data()), wide.size() * sizeof(wchar_t));
    EXPECT_EQ(valueOf(itemsOf(decodeText(bytes), TextFormat::Ini), "maxfps"), "75");
}

TEST(SettingsTable, TheEmbeddedTableIsValidAndUnsafePathsAreRejected) {
    EXPECT_FALSE(embeddedLocationTable().empty());
    const auto table = [](const char* root, const char* path, const char* format) {
        return nlohmann::json{{"schema", "ludoris.settings_locations/1.0"},
                              {"games",
                               {{{"id", "x"},
                                 {"exe_names", {"x.exe"}},
                                 {"files", {{{"root", root}, {"path", path}, {"format", format}}}}}}}};
    };
    EXPECT_TRUE(parseLocationTable(table("documents", "X/x.ini", "ini")).ok());
    EXPECT_FALSE(parseLocationTable(table("documents", "../x.ini", "ini")).ok());
    EXPECT_FALSE(parseLocationTable(table("documents", "C:/x.ini", "ini")).ok());
    EXPECT_FALSE(parseLocationTable(table("windows", "x.ini", "ini")).ok());
    EXPECT_FALSE(parseLocationTable(table("documents", "x.bin", "binary")).ok());
}

TEST(GameSettings, AnUnrealGameIsFoundFromItsShippingExecutableOrLauncher) {
    TempDir dir("unreal");
    TestRegistry registry;
    const fs::path game = dir.path() / "Game";
    const fs::path shipping = game / "Fixture" / "Binaries" / "Win64" / "Fixture-Win64-Shipping.exe";
    testing::writeFakeExe(shipping);
    testing::writeFakeExe(game / "Fixture.exe");
    writeText(dir.path() / "AppData" / "Fixture" / "Saved" / "Config" / "Windows" / "GameUserSettings.ini",
              "[/Script/Engine.GameUserSettings]\nFrameRateLimit=120.000000\nResolutionSizeX=2560\nResolutionSizeY=1440\n");

    EXPECT_EQ(unrealProjectName(shipping), "Fixture");
    EXPECT_EQ(unrealProjectName(game / "Fixture.exe"), "Fixture");
    const auto before = fingerprintTree(dir.path());
    const auto files = readGameSettings({game / "Fixture.exe", std::nullopt}, testRoots(dir, registry));
    ASSERT_EQ(files.size(), 1u);
    EXPECT_EQ(files[0].reader, "unreal");
    EXPECT_EQ(files[0].fileName, "GameUserSettings.ini");
    EXPECT_EQ(files[0].location, SettingsLocation::LocalAppData);
    EXPECT_EQ(files[0].sha256.size(), 64u);
    EXPECT_EQ(valueOf(files[0].items, "FrameRateLimit"), "120.000000");
    EXPECT_EQ(fingerprintTree(dir.path()), before) << "nothing is written";
}

TEST(GameSettings, AnUnrealGamesOverrideFilesAreReadBesideItsUserSettings) {
    TempDir dir("unreal-overrides");
    TestRegistry registry;
    const fs::path shipping = dir.path() / "Game" / "Fixture" / "Binaries" / "Win64" / "Fixture-Win64-Shipping.exe";
    testing::writeFakeExe(shipping);
    const fs::path config = dir.path() / "AppData" / "Fixture" / "Saved" / "Config" / "Windows";
    writeText(config / "Engine.ini", "[SystemSettings]\nr.Nanite=0\nt.MaxFPS=90\nr.SomethingElse=1\n[Personal]\nName=Somebody\n");
    writeText(config / "Scalability.ini", "[ShadowQuality@3]\nr.SomethingElse=2\n");

    const auto files = readGameSettings({shipping, std::nullopt}, testRoots(dir, registry));
    ASSERT_EQ(files.size(), 1u) << "a file without a recognized key is not listed";
    EXPECT_EQ(files[0].fileName, "Engine.ini");
    EXPECT_EQ(valueOf(files[0].items, "r.Nanite"), "0");
    EXPECT_EQ(valueOf(files[0].items, "t.MaxFPS"), "90");
    EXPECT_EQ(files[0].items.size(), 2u);
}

TEST(GameSettings, AUnityGameIsReadFromItsPlayerPrefs) {
    TempDir dir("unity");
    TestRegistry registry;
    const fs::path exe = dir.path() / "Game" / "Fixture.exe";
    testing::writeFakeExe(exe);
    writeText(dir.path() / "Game" / "Fixture_Data" / "app.info", "LudorisCo\r\nFixture Game\r\n");
    registry.set(L"Software\\LudorisCo\\Fixture Game", L"Screenmanager Resolution Width_h182942802", 1920);
    registry.set(L"Software\\LudorisCo\\Fixture Game", L"Screenmanager Resolution Height_h2627697771", 1080);
    registry.set(L"Software\\LudorisCo\\Fixture Game", L"UnityGraphicsQuality_h1669003810", 2);
    registry.set(L"Software\\LudorisCo\\Fixture Game", L"PlayerScore_h11", 9000);

    const auto files = readGameSettings({exe, std::nullopt}, testRoots(dir, registry));
    ASSERT_EQ(files.size(), 1u);
    EXPECT_EQ(files[0].reader, "unity");
    EXPECT_EQ(files[0].location, SettingsLocation::Registry);
    EXPECT_EQ(files[0].items.size(), 3u);
    EXPECT_EQ(valueOf(files[0].items, "Screenmanager Resolution Width"), "1920");
    EXPECT_EQ(valueOf(files[0].items, "UnityGraphicsQuality"), "2");
}

TEST(GameSettings, TheTableAndAChosenFileAreReadAndALargeFileIsRefused) {
    TempDir dir("table");
    TestRegistry registry;
    const fs::path exe = dir.path() / "Game" / "war3.exe";
    testing::writeFakeExe(exe);
    writeText(dir.path() / "Documents" / "Warcraft III" / "War3Preferences.txt",
              "[Video]\nrefreshrate=60\nmaxfps=300\nvsync=0\n");
    const fs::path chosen = dir.path() / "big.ini";
    writeText(chosen, std::string(kMaxSettingsBytes + 1, ' '));

    const auto files = readGameSettings({exe, chosen}, testRoots(dir, registry));
    ASSERT_EQ(files.size(), 2u);
    EXPECT_EQ(files[0].reader, "table");
    EXPECT_EQ(files[0].status, MetricStatus::Ok);
    EXPECT_EQ(valueOf(files[0].items, "refreshrate"), "60");
    EXPECT_EQ(files[1].reader, "player");
    EXPECT_EQ(files[1].status, MetricStatus::Invalid);
    EXPECT_TRUE(files[1].items.empty());
}

// Key names as one engine writes them; the values are made up.
constexpr const char* kSplitKeys =
    "[DISPLAY]\nresolution_width=2560\nresolution_height=1440\nfullscreen=true\nvsync=Off\nframerate_limit_enabled=false\n"
    "framerate_limit=175\nbackground_framerate_limit_enabled=true\nbackground_framerate_limit=45\nupscale=DLSS\n"
    "upscale_quality=Balanced\n[LOGIN]\naccount_name=someone\n";

TEST(SettingsParse, ALimitSwitchedOffByItsOwnKeyIsNoLimit) {
    const auto items = itemsOf(kSplitKeys, TextFormat::Ini);
    EXPECT_EQ(valueOf(items, "framerate_limit"), "0");
    EXPECT_EQ(valueOf(items, "background_framerate_limit"), "45");
    EXPECT_EQ(valueOf(items, "resolution_width"), "2560");
    EXPECT_EQ(valueOf(items, "account_name"), "<absent>");

    SettingsSnapshot snapshot;
    GameSettingsFile file;
    file.reader = "found";
    file.items = items;
    snapshot.games.push_back(file);
    TestConditions conditions;
    (void)fillDetectedConditions(conditions, snapshot);
    EXPECT_EQ(conditions.capMode, CapMode::Uncapped);
    EXPECT_EQ(conditions.width.value, 2560);
    EXPECT_EQ(conditions.upscaler.value, UpscalerMode::DlssBalanced);

    // "Ultra Quality" is a mode of its own, not Quality.
    for (auto& item : snapshot.games.front().items)
        if (item.meaning == SettingMeaning::UpscalerQuality) item.value = "UltraQuality";
    TestConditions ultra;
    (void)fillDetectedConditions(ultra, snapshot);
    EXPECT_EQ(ultra.upscaler.value, UpscalerMode::DlssUltraQuality);
}

// Some publishers keep an Unreal game's settings under its title in Documents, and rename the shipping program. The file
// below is written for this test, with the shapes such games use.
TEST(GameSettings, AnUnrealGameUnderDocumentsIsReadWithItsListAndItsSwitchedOffLimit) {
    TempDir dir("unreal-documents");
    TestRegistry registry;
    const fs::path project = dir.path() / "steamapps" / "common" / "Made Up Raiders" / "RaidGame";
    const fs::path exe = project / "Binaries" / "Win64" / "MadeUpRaiders.exe";
    testing::writeFakeExe(exe);
    fs::create_directories(project / "Content" / "Paks");
    writeText(dir.path() / "Documents" / "My Games" / "Made Up Raiders" / "Saved" / "Config" / "Windows" / "GameUserSettings.ini",
              "[ScalabilityGroups]\nsg.ResolutionQuality=100\n"
              "[/Script/RaidGame.RaidSettings]\n"
              "ScreenPercentage=50.000000\n"
              "IsFrameGenerationEnabled=True\n"
              "HWRayTracingEnabled=False\n"
              "ActiveGraphicsPreset=veryhigh\n"
              "GraphicsSettings=((\"UpscalingMethod\", \"DLSS\"),(\"Upscaling\", \"Performance\"),(\"Textures\", \"veryhigh\"))\n"
              "ResolutionSizeX=2560\nResolutionSizeY=1440\n"
              "FrameRateLimit=60.000000\nLimitFrameRate=False\n");
    EXPECT_EQ(unrealProjectName(exe), "RaidGame");

    GameSettingsRequest request;
    request.executable = exe;
    SettingsSnapshot snapshot;
    snapshot.games = readGameSettings(request, testRoots(dir, registry));
    ASSERT_EQ(snapshot.games.size(), 1u);
    TestConditions c;
    (void)fillDetectedConditions(c, snapshot);
    EXPECT_EQ(c.width.value, 2560);
    EXPECT_EQ(c.upscaler.value, UpscalerMode::DlssPerformance);
    EXPECT_EQ(c.renderScale.value, 0.5);
    EXPECT_EQ(c.frameGeneration.value, OnOffUnknown::On);
    EXPECT_EQ(c.rayTracing.value, RayTracingMode::Off);
    EXPECT_EQ(c.qualityPreset.value, "veryhigh");
    EXPECT_EQ(c.capMode, CapMode::Uncapped) << "the limit is switched off";
}

TEST(GameSettings, AnUnknownGamesFileIsFoundInAFolderNamedAfterTheGame) {
    TempDir dir("locate");
    TestRegistry registry;
    const fs::path exe = dir.path() / "steamapps" / "common" / "Made Up Quest 2" / "bin" / "quest.exe";
    testing::writeFakeExe(exe);
    const SettingsRoots roots = testRoots(dir, registry);
    EXPECT_FALSE(locateSettingsFile(exe, roots).has_value()) << "nothing there yet";

    const fs::path folder = dir.path() / "Documents" / "My Games" / "Made Up Quest 2";
    writeText(folder / "keybinds.ini", "[KEYS]\njump=space\n");
    writeText(folder / "audio.ini", "[SOUND]\nvolume=5\n");
    writeText(folder / "DefaultConfig.ini", kSplitKeys);
    EXPECT_FALSE(locateSettingsFile(exe, roots).has_value()) << "no file of the player's with graphics settings";

    writeText(folder / "quest_config.ini", kSplitKeys);
    // Another game's folder is not searched.
    writeText(dir.path() / "Documents" / "My Games" / "Made Up Quest" / "config.ini", kSplitKeys);
    const auto before = fingerprintTree(dir.path());
    const auto found = locateSettingsFile(exe, roots);
    ASSERT_TRUE(found.has_value());
    EXPECT_EQ(found->filename(), "quest_config.ini");
    EXPECT_EQ(found->parent_path().filename(), "Made Up Quest 2");

    const auto files = readGameSettings({exe, std::nullopt, found}, roots);
    ASSERT_EQ(files.size(), 1u);
    EXPECT_EQ(files[0].reader, "found");
    EXPECT_EQ(files[0].location, SettingsLocation::Documents);
    EXPECT_EQ(fingerprintTree(dir.path()), before) << "nothing is written";
}

TEST(WindowsSettings, ReadsTheKeysUnderTheGivenRoots) {
    TempDir dir("windows");
    TestRegistry registry;
    const fs::path exe = dir.path() / "game.exe";
    registry.set(L"Machine\\SYSTEM\\CurrentControlSet\\Control\\GraphicsDrivers", L"HwSchMode", 2);
    registry.set(L"Software\\Microsoft\\GameBar", L"AutoGameModeEnabled", 0);
    registry.setText(L"Software\\Microsoft\\DirectX\\UserGpuPreferences", exe.wstring(), L"GpuPreference=2;");
    registry.setText(L"Software\\Microsoft\\DirectX\\UserGpuPreferences", L"DirectXUserGlobalSettings",
                     L"SwapEffectUpgradeEnable=1;VRROptimizeEnable=0;");
    SettingsRoots roots = testRoots(dir, registry);
    roots.powerPlanId = [] { return std::optional<std::string>("8c5e7fda-e8bf-4a96-9a85-a6e23a8c635c"); };

    const WindowsSettings w = readWindowsSettings(exe, roots);
    EXPECT_EQ(w.hardwareScheduling, true);
    EXPECT_EQ(w.gameMode, "off");
    EXPECT_EQ(w.gpuPreference, "high_performance");
    EXPECT_EQ(w.windowedOptimizations, true);
    EXPECT_EQ(w.variableRefreshOptimization, false);
    EXPECT_EQ(w.powerPlan, "high_performance");

    const WindowsSettings empty = readWindowsSettings(exe, testRoots(dir, TestRegistry{}));
    EXPECT_EQ(empty.hardwareScheduling, std::nullopt);
    EXPECT_EQ(empty.gameMode, "default");
}

class ScriptedDrs final : public NvidiaDrs {
public:
    Result<DrsRead> next = DrsRead{};
    Result<DrsRead> read(const fs::path&, std::span<const std::uint32_t>) override { return next; }
};

TEST(NvidiaProfile, ValuesAreNamedAndUnsupportedIsStated) {
    ScriptedDrs drs;
    drs.next = DrsRead{true,
                       {{kDrsMaxFrameRate, 117, true},
                        {kDrsVerticalSync, 0x47814940, false},
                        {kDrsGsyncGlobal, 2, false}}};
    const NvidiaProfile p = readNvidiaProfile(drs, "x.exe");
    ASSERT_EQ(p.status, MetricStatus::Ok);
    EXPECT_TRUE(p.applicationProfile);
    ASSERT_EQ(p.settings.size(), 3u);
    EXPECT_EQ(p.settings[0].name, "max_frame_rate");
    EXPECT_EQ(p.settings[0].text, "117 fps");
    EXPECT_EQ(p.settings[1].text, "on");
    EXPECT_EQ(p.settings[2].text, "full screen and windowed");

    drs.next = makeError(ErrorCode::Unsupported, Subsystem::Inspection, "No NVIDIA driver is installed.");
    const NvidiaProfile none = readNvidiaProfile(drs, "x.exe");
    EXPECT_EQ(none.status, MetricStatus::Unsupported);
    EXPECT_EQ(none.reason, "No NVIDIA driver is installed.");
    EXPECT_TRUE(none.settings.empty());
}

SettingsSnapshot snapshotWith(std::vector<SettingItem> items) {
    GameSettingsFile file;
    file.reader = "table";
    file.fileName = "settings.ini";
    file.location = SettingsLocation::Documents;
    file.items = std::move(items);
    SettingsSnapshot s;
    s.games = {file};
    return s;
}

SettingsSnapshot withDriver(SettingsSnapshot s, std::uint32_t cap) {
    NvidiaProfile p;
    p.status = MetricStatus::Ok;
    p.settings = {{"max_frame_rate", cap, std::to_string(cap) + " fps", true}};
    s.nvidia = p;
    return s;
}

TEST(ConditionsFill, FillsUnknownFieldsAsDetectedAndKeepsManualOnes) {
    const auto snapshot = snapshotWith({{"FrameRateLimit", "0.000000", SettingMeaning::FrameCap},
                                        {"ResolutionSizeX", "2560", SettingMeaning::Width},
                                        {"ResolutionSizeY", "1440", SettingMeaning::Height},
                                        {"bUseVSync", "True", SettingMeaning::VSync},
                                        {"sg.ResolutionQuality", "75.000000", SettingMeaning::RenderScale},
                                        {"sg.ShadowQuality", "3", SettingMeaning::QualityGroup},
                                        {"sg.TextureQuality", "3", SettingMeaning::QualityGroup},
                                        {"sg.EffectsQuality", "3", SettingMeaning::QualityGroup}});
    TestConditions c;
    c.width = Sourced<int>{1920, ValueSource::Manual};
    c.height = Sourced<int>{1080, ValueSource::Manual};
    EXPECT_TRUE(fillDetectedConditions(c, snapshot).empty());
    EXPECT_EQ(c.width.value, 1920);
    EXPECT_EQ(c.capMode, CapMode::Uncapped);
    EXPECT_EQ(c.vsync.value, OnOffUnknown::On);
    EXPECT_EQ(c.vsync.source, ValueSource::Detected);
    EXPECT_EQ(c.vsync.detail, kFromGameSettings);
    EXPECT_EQ(c.renderScale.value, 0.75);
    EXPECT_EQ(c.qualityPreset.value, "Epic");
    EXPECT_TRUE(validateConditions(c).ok());
}

TEST(ConditionsFill, TheLowerLimitIsTheCapAndDisagreementIsReported) {
    auto snapshot = withDriver(snapshotWith({{"maxfps", "300", SettingMeaning::FrameCap}}), 117);
    TestConditions c;
    const auto conflicts = fillDetectedConditions(c, snapshot);
    EXPECT_EQ(c.capMode, CapMode::Capped);
    EXPECT_EQ(c.fpsCap.value, 117);
    EXPECT_EQ(c.fpsCap.detail, kFromNvidiaProfile);
    ASSERT_EQ(conflicts.size(), 1u);
    EXPECT_EQ(conflicts[0].field, "frame cap");
    EXPECT_EQ(conflicts[0].first, "300 fps");
    EXPECT_EQ(conflicts[0].second, "117 fps");
}

TEST(SettingsSnapshotJson, RoundTripsAndRejectsAnUnknownSchema) {
    auto snapshot = withDriver(snapshotWith({{"maxfps", "300", SettingMeaning::FrameCap}}), 117);
    snapshot.takenUtcMicros = 5;
    snapshot.windows = WindowsSettings{true, "on", std::nullopt, false, "default", "balanced"};
    const nlohmann::json j = snapshot;
    const auto back = j.get<SettingsSnapshot>();
    EXPECT_EQ(nlohmann::json(back), j);
    EXPECT_EQ(back.games, snapshot.games);
    EXPECT_EQ(back.windows, snapshot.windows);
    nlohmann::json bad = j;
    bad["schema"] = "ludoris.settings_snapshot/9.0";
    EXPECT_THROW(bad.get<SettingsSnapshot>(), std::invalid_argument);
}

TEST(SettingsSnapshotJson, ChangesBetweenTwoRecordingsAreListed) {
    const auto before = withDriver(snapshotWith({{"maxfps", "300", SettingMeaning::FrameCap}}), 117);
    const auto after = withDriver(snapshotWith({{"maxfps", "60", SettingMeaning::FrameCap}}), 117);
    const auto changes = settingsChanges(before, after);
    ASSERT_EQ(changes.size(), 1u);
    EXPECT_EQ(changes[0], (SettingChange{"game settings", "settings.ini: maxfps", "300", "60"}));
    EXPECT_TRUE(settingsChanges(before, SettingsSnapshot{}).empty()) << "nothing to compare with";
}

TEST(ConditionsSchema, VersionOneStillLoadsAndDetailRoundTrips) {
    nlohmann::json old = TestConditions{};
    old["schema"] = "ludoris.conditions/1.0";
    old["vsync"] = {{"value", "on"}, {"source", "manual"}};
    EXPECT_EQ(old.get<TestConditions>().vsync.value, OnOffUnknown::On);

    TestConditions c;
    c.vsync = {OnOffUnknown::Off, ValueSource::Detected, "NVIDIA profile"};
    const nlohmann::json j = c;
    EXPECT_EQ(j["schema"], "ludoris.conditions/1.1");
    EXPECT_EQ(j.get<TestConditions>().vsync.detail, "NVIDIA profile");
}

}  // namespace
}  // namespace ludoris::inspection::settings
