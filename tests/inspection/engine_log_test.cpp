// Engine logs (GAME_PAGE_PLAN WP6): only recognized values are kept. The logs are SYNTHETIC, written to follow the engines'
// line wording; the personal-looking lines in them are invented and must not survive.
#include "../../src/inspection/engine/engine_log.h"
#include "../support/temp_dir.h"

#include <gtest/gtest.h>

#include <chrono>
#include <fstream>

namespace {

using namespace ludoris::inspection::engine;

const char* const kUnityLog =
    "Mono path[0] = 'C:/Users/somebody/Games/Thing/Thing_Data/Managed'\r\n"
    "Initialize engine version: 2022.3.21f1 (bf09ca542b87)\r\n"
    "[UnityMemory] Configuration Parameters - Can be set up in boot.config\r\n"
    "    \"memorysetup-bucket-allocator-granularity=16\"\r\n"
    "    \"memorysetup-main-allocator-block-size=16777216\"\r\n"
    "Direct3D:\r\n"
    "    Version:  Direct3D 11.0 [level 11.1]\r\n"
    "    Renderer: NVIDIA GeForce RTX 5090 (ID=0x2b85)\r\n"
    "    Vendor:   NVIDIA\r\n"
    "    VRAM:     32155 MB\r\n"
    "Logged in as somebody@" "example.com from 203.0.113.7\r\n"
    "WARNING: Shader Unsupported: 'Hidden/Thing' - All passes removed\r\n"
    "Failed to load texture C:/Users/somebody/secret.png\r\n"
    "Crash!!!\r\n";

const char* const kUnrealLog =
    "[2026.12.30-10.00.00:000][  0]LogInit: Engine Version: 5.3.2-29314046+++UE5+Release-5.3\r\n"
    "[2026.12.30-10.00.00:000][  0]LogInit: User: somebody, Computer: SOMEPC\r\n"
    "[2026.12.30-10.00.00:100][  0]LogD3D12RHI: Creating D3D12 RHI with Max Feature Level SM6\r\n"
    "[2026.12.30-10.00.00:200][  0]LogRHI: RHI Adapter Info:\r\n"
    "[2026.12.30-10.00.00:200][  0]LogRHI:             Name: NVIDIA GeForce RTX 5090\r\n"
    "[2026.12.30-10.00.00:200][  0]LogD3D12RHI: Adapter has 32155MB of dedicated video memory, 0MB of dedicated system memory\r\n"
    "[2026.12.30-10.00.00:300][  0]LogTaskGraph: Display: Started task graph with 5 named threads and 37 total threads with 3 sets of task threads.\r\n"
    "[2026.12.30-10.00.01:000][ 10]LogRHI: Warning: PSO creation hitch (120.0 ms)\r\n"
    "[2026.12.30-10.00.02:000][ 20]LogStreaming: Warning: Failed to read file 'C:/Users/somebody/x.uasset' error.\r\n";

TEST(EngineLog, UnityValuesAreRecognizedAndNothingElseIsKept) {
    const auto out = recognizedLogValues("unity", kUnityLog);
    const auto& v = out["values"];
    EXPECT_EQ(v.value("engine_version", ""), "2022.3.21f1");
    EXPECT_EQ(v.value("graphics_api", ""), "Direct3D 11.0");
    EXPECT_EQ(v.value("feature_level", ""), "11.1");
    EXPECT_EQ(v.value("gpu", ""), "NVIDIA GeForce RTX 5090");
    EXPECT_EQ(v.value("vram_mb", ""), "32155");
    EXPECT_EQ(out["memory_setup"].value("main-allocator-block-size", 0LL), 16777216);
    EXPECT_EQ(out["counts"].value("shader_messages", -1), 1);
    EXPECT_EQ(out["counts"].value("load_errors", -1), 1);
    EXPECT_TRUE(out.value("crash", false));
    const std::string text = out.dump();
    for (const char* banned : {"somebody", "example.com", "203.0.113", "C:/", "Users", "secret"})
        EXPECT_EQ(text.find(banned), std::string::npos) << banned;
}

TEST(EngineLog, UnrealValuesAreRecognizedAndNothingElseIsKept) {
    const auto out = recognizedLogValues("unreal", kUnrealLog);
    const auto& v = out["values"];
    EXPECT_EQ(v.value("engine_version", ""), "5.3.2");
    EXPECT_EQ(v.value("graphics_api", ""), "D3D12");
    EXPECT_EQ(v.value("shader_model", ""), "SM6");
    EXPECT_EQ(v.value("gpu", ""), "NVIDIA GeForce RTX 5090");
    EXPECT_EQ(v.value("vram_mb", ""), "32155");
    EXPECT_EQ(v.value("job_workers", ""), "37");
    EXPECT_EQ(out["counts"].value("shader_messages", -1), 1);
    EXPECT_EQ(out["counts"].value("load_errors", -1), 1);
    EXPECT_FALSE(out.value("crash", true));
    const std::string text = out.dump();
    for (const char* banned : {"somebody", "SOMEPC", "uasset", "C:/"}) EXPECT_EQ(text.find(banned), std::string::npos) << banned;
}

TEST(EngineLog, AnUnknownEngineKeepsNothing) {
    EXPECT_TRUE(recognizedLogValues("", kUnityLog)["values"].empty());
}

struct LogFile {
    ludoris::testing::TempDir dir;
    EngineFacts facts;
    LogFolders folders;
    LogFile() {
        facts.engine = "unity";
        facts.company = "Example Studio";
        facts.product = "Example Game";
        folders.localAppDataLow = dir.path();
    }
    std::filesystem::path write(const std::string& text) const {
        const auto path = *engineLogPath(facts, folders);
        std::filesystem::create_directories(path.parent_path());
        std::ofstream(path, std::ios::binary) << text;
        return path;
    }
};

std::int64_t nowMicros() {
    return std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}

TEST(EngineLog, OnlyALogWrittenDuringTheRecordingIsRead) {
    LogFile log;
    const auto before = nowMicros();
    const auto missing = readEngineLog(log.facts, log.folders, before, before + 1);
    ASSERT_TRUE(missing);
    EXPECT_EQ(missing->value("status", ""), "not_written");

    log.write(kUnityLog);
    const auto now = nowMicros();
    const auto read = readEngineLog(log.facts, log.folders, before - 60'000'000, now + 60'000'000);
    ASSERT_TRUE(read);
    EXPECT_EQ(read->value("status", ""), "ok");
    EXPECT_EQ((*read)["values"].value("engine_version", ""), "2022.3.21f1");

    const auto old = readEngineLog(log.facts, log.folders, now + 600'000'000, now + 700'000'000);
    ASSERT_TRUE(old);
    EXPECT_EQ(old->value("status", ""), "not_this_run");
    EXPECT_FALSE(old->contains("values"));
}

TEST(EngineLog, OnlyTheEndOfALongLogIsRead) {
    LogFile log;
    std::string text = "Initialize engine version: 2019.4.1f1 (x)\r\n";
    text += std::string(5 * 1024 * 1024, 'x') + "\r\n";
    text += "    VRAM:     8000 MB\r\n";
    log.write(text);
    const auto now = nowMicros();
    const auto read = readEngineLog(log.facts, log.folders, now - 60'000'000, now + 60'000'000);
    ASSERT_TRUE(read);
    EXPECT_FALSE((*read)["values"].contains("engine_version"));  // outside the last 4 MiB
    EXPECT_EQ((*read)["values"].value("vram_mb", ""), "8000");
}

TEST(EngineLog, NamesThatCouldLeaveTheFolderAreRefused) {
    LogFile log;
    for (const char* bad : {"..", "a\\b", "a/b", "", "c:"}) {
        auto facts = log.facts;
        facts.company = bad;
        EXPECT_FALSE(engineLogPath(facts, log.folders)) << bad;
    }
    auto unreal = EngineFacts{};
    unreal.engine = "unreal";
    unreal.project = "Thing";
    EXPECT_FALSE(engineLogPath(unreal, log.folders));  // no %LOCALAPPDATA% given
    log.folders.localAppData = log.dir.path();
    const auto path = engineLogPath(unreal, log.folders);
    ASSERT_TRUE(path);
    EXPECT_EQ(path->filename(), "Thing.log");
}

}  // namespace
