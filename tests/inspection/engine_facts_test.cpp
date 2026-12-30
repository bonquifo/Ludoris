// Unity and Unreal facts read from SYNTHETIC game folders, built here from the public file formats. Nothing is run.
#include "inspection/engine/engine_facts.h"
#include "support/temp_dir.h"

#include <gtest/gtest.h>

#include <cstring>
#include <fstream>

namespace {

namespace fs = std::filesystem;
using namespace ludoris::inspection::engine;
using std::string_literals::operator""s;

void write(const fs::path& file, const std::string& bytes) {
    fs::create_directories(file.parent_path());
    std::ofstream out(file, std::ios::binary);
    out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
}

template <class T>
void put(std::string& out, T v) {
    out.append(reinterpret_cast<const char*>(&v), sizeof v);
}

std::string wide(const std::string& ascii) {
    std::string out;
    for (const char c : ascii) {
        out.push_back(c);
        out.push_back('\0');
    }
    return out;
}

std::string value(const EngineFacts& facts, const std::string& id) {
    const auto* f = facts.find(id);
    return f ? f->value : std::string();
}

TEST(EngineFacts, AUnityGameWithCompiledScripts) {
    ludoris::testing::TempDir dir("engine-unity");
    const fs::path game = dir.path() / "Game";
    const fs::path data = game / "Quest_Data";
    write(game / "Quest.exe", "MZ");
    write(game / "GameAssembly.dll", "MZ");
    write(game / "UnityPlayer.dll", "MZ");
    write(data / "globalgamemanagers", "\0\0\0\x16"s + "2022.3.10f1"s + "\0rest"s);
    std::string metadata;
    put<std::uint32_t>(metadata, 0xFAB11BAF);
    put<std::int32_t>(metadata, 29);
    metadata += "\0Unity.RenderPipelines.Universal.Runtime.dll\0Unity.InputSystem.dll\0SteamMirror.dll\0"s;
    write(data / "il2cpp_data" / "Metadata" / "global-metadata.dat", metadata);
    write(data / "boot.config",
          "gfx-enable-gfx-jobs=1\r\ngc-max-time-slice=3\r\nwait-for-native-debugger=0\r\nplayer-name=Somebody Personal\r\nvr-enabled=0\r\n");
    write(data / "app.info", "Fixture Company\nFixture Quest\n");
    write(data / "sharedassets0.assets", std::string(2 * 1024 * 1024, 'a'));
    write(data / "StreamingAssets" / "aa" / "catalog.bundle", std::string(1024, 'b'));
    write(data / "Plugins" / "x86_64" / "lib_burst_generated.dll", "MZ");

    const auto facts = readEngineFacts(game / "Quest.exe");
    EXPECT_EQ(facts.engine, "unity");
    EXPECT_EQ(facts.company, "Fixture Company");
    EXPECT_EQ(facts.product, "Fixture Quest");
    EXPECT_EQ(value(facts, "editor_version"), "2022.3.10f1");
    EXPECT_EQ(value(facts, "scripting"), "IL2CPP");
    EXPECT_TRUE(facts.find("scripting")->observed);
    EXPECT_EQ(value(facts, "graphics_jobs"), "on");
    EXPECT_EQ(value(facts, "garbage_collection"), "3 ms");
    EXPECT_EQ(value(facts, "render_pipeline"), "Universal");
    EXPECT_EQ(value(facts, "input_system"), "Input System");
    EXPECT_EQ(facts.find("netcode"), nullptr) << "only the exact assembly name counts";
    EXPECT_EQ(facts.find("development_build"), nullptr);
    EXPECT_EQ(value(facts, "addressables"), "Addressables");
    EXPECT_EQ(value(facts, "burst"), "Burst");
    EXPECT_NE(value(facts, "content_packing").find("2 files"), std::string::npos) << value(facts, "content_packing");
    for (const auto& f : facts.facts) {
        EXPECT_LE(f.value.size(), 64u);
        EXPECT_EQ(f.value.find("Personal"), std::string::npos) << "unrecognized settings are never kept";
    }
}

TEST(EngineFacts, AUnityGameOnMonoWithAnUnreadableMetadataIsSaidAsItIs) {
    ludoris::testing::TempDir dir("engine-mono");
    const fs::path game = dir.path();
    write(game / "Old.exe", "MZ");
    write(game / "Old_Data" / "data.unity3d", "UnityFS\0\0\0\0\x07" "5.x.x\0" "2019.4.1f1\0"s);
    write(game / "Old_Data" / "Managed" / "Assembly-CSharp.dll", "MZ");
    write(game / "Old_Data" / "Managed" / "Mirror.dll", "MZ");
    write(game / "Old_Data" / "boot.config", "player-connection-mode=Listen\n");
    const auto facts = readEngineFacts(game / "Old.exe");
    EXPECT_EQ(value(facts, "editor_version"), "2019.4.1f1");
    EXPECT_EQ(value(facts, "scripting"), "Mono");
    EXPECT_EQ(value(facts, "netcode"), "Mirror");
    EXPECT_EQ(value(facts, "render_pipeline"), "Built-in");
    EXPECT_FALSE(facts.find("render_pipeline")->observed);
    EXPECT_EQ(value(facts, "development_build"), "yes");

    write(game / "Enc_Data" / "globalgamemanagers", "no version here");
    write(game / "Enc_Data" / "il2cpp_data" / "Metadata" / "global-metadata.dat", "garbage bytes that are not metadata");
    write(game / "Enc.exe", "MZ");
    const auto encrypted = readEngineFacts(game / "Enc.exe");
    ASSERT_NE(encrypted.find("scripting"), nullptr);
    EXPECT_FALSE(encrypted.find("scripting")->observed);
    EXPECT_EQ(encrypted.find("editor_version"), nullptr);
}

std::string pakV11(bool encrypted, bool keyed, std::uint64_t indexOffset, std::uint64_t indexSize) {
    std::string footer;
    footer += keyed ? std::string(16, '\x5a') : std::string(16, '\0');
    put<std::uint8_t>(footer, encrypted ? 1 : 0);
    put<std::uint32_t>(footer, 0x5A6F12E1);
    put<std::uint32_t>(footer, 11);
    put<std::uint64_t>(footer, indexOffset);
    put<std::uint64_t>(footer, indexSize);
    footer += std::string(20, '\x11');
    for (const char* name : {"Oodle", "", "", "", ""}) {
        std::string slot(name);
        slot.resize(32, '\0');
        footer += slot;
    }
    return footer;
}

std::string utoc(std::uint32_t entries, std::uint8_t flags) {
    std::string header = "-==--==--==--==-";
    header.resize(144, '\0');
    header[16] = 5;
    std::memcpy(header.data() + 24, &entries, 4);
    header[80] = static_cast<char>(flags);
    return header;
}

fs::path unrealGame(const fs::path& root, bool encrypted) {
    const fs::path project = root / "Quest";
    const fs::path exe = project / "Binaries" / "Win64" / "Quest-Win64-Shipping.exe";
    std::string program = "MZ" + std::string(100, '\x90') + wide("++UE5+Release-5.3") + std::string(10, '\0') +
                          wide("/Script/Niagara") + "\0\0"s + wide("/Script/ChaosSolverEngine") + "\0\0"s + "/Script/EnhancedInput\0"s +
                          "/Script/QuestSecretModule\0"s + "/Script/DLSS\0"s;
    write(exe, program);
    write(root / "Quest.exe", "MZ");   // the starter at the top
    fs::create_directories(root / "Engine");
    std::string index = "../../Content/Maps/Menu.umap\0../../Content/Maps/World.umap\0x.ushaderbytecode\0"s;
    write(project / "Content" / "Paks" / "Quest-Windows.pak", "data" + index + pakV11(encrypted, encrypted, 4, index.size()));
    write(project / "Content" / "Paks" / "Quest-Windows.utoc", utoc(1234, encrypted ? 0x3 : 0x9));
    write(project / "Content" / "Paks" / "Quest-Windows.ucas", std::string(4096, 'c'));
    write(project / "Content" / "PipelineCaches" / "Windows" / "Quest.upipelinecache", "p");
    return root / "Quest.exe";
}

TEST(EngineFacts, AnUnrealGameIsFoundFromItsStarterAndItsArchiveHeadersAreRead) {
    ludoris::testing::TempDir dir("engine-unreal");
    const auto starter = unrealGame(dir.path(), false);
    const auto facts = readEngineFacts(starter);
    EXPECT_EQ(facts.engine, "unreal");
    EXPECT_EQ(facts.project, "Quest");
    EXPECT_EQ(value(facts, "version"), "5.3");
    EXPECT_EQ(value(facts, "build_type"), "Shipping");
    EXPECT_EQ(value(facts, "module.niagara"), "Niagara");
    EXPECT_EQ(value(facts, "module.chaos"), "Chaos");
    EXPECT_EQ(value(facts, "module.input"), "Enhanced Input");
    EXPECT_EQ(value(facts, "module.dlss"), "DLSS");
    for (const auto& f : facts.facts) EXPECT_EQ(f.value.find("Secret"), std::string::npos) << "only recognized names are kept";
    EXPECT_NE(value(facts, "containers").find("1 .pak and 1 IoStore container"), std::string::npos) << value(facts, "containers");
    EXPECT_EQ(value(facts, "containers_encrypted"), "not encrypted");
    EXPECT_EQ(value(facts, "compression"), "Oodle");
    EXPECT_EQ(value(facts, "maps"), "2");
    EXPECT_EQ(value(facts, "shader_libraries"), "1");
    EXPECT_EQ(value(facts, "pipeline_cache"), "1");
}

TEST(EngineFacts, AnEncryptedArchiveIsNeverOpened) {
    ludoris::testing::TempDir dir("engine-unreal-enc");
    unrealGame(dir.path(), true);
    const auto facts = readEngineFacts(dir.path() / "Quest" / "Binaries" / "Win64" / "Quest-Win64-Shipping.exe");
    EXPECT_EQ(value(facts, "containers_encrypted"), "encrypted");
    EXPECT_EQ(facts.find("maps"), nullptr);
    EXPECT_EQ(facts.find("shader_libraries"), nullptr);
}

TEST(EngineFacts, AnythingElseGivesNothing) {
    ludoris::testing::TempDir dir("engine-none");
    write(dir.path() / "tool.exe", "MZ");
    const auto facts = readEngineFacts(dir.path() / "tool.exe");
    EXPECT_TRUE(facts.engine.empty());
    EXPECT_TRUE(facts.facts.empty());
    EXPECT_TRUE(readEngineFacts(dir.path() / "missing.exe").engine.empty());
}

}  // namespace
