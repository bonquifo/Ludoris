// The "Program analysis tools" settings, against self-made folders shaped like Ghidra and a JDK. Nothing is run.
#include "application/analysis_tools.h"
#include "inspection/ghidra_adapter.h"
#include "platform/text.h"
#include "storage/preferences.h"
#include "support/temp_dir.h"

#include <gtest/gtest.h>

#include <windows.h>

#include <fstream>

namespace {

using namespace ludoris;
using namespace ludoris::application;
namespace fs = std::filesystem;

void write(const fs::path& path, const std::string& text) {
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary) << text;
}

fs::path makeGhidra(const fs::path& home) {
    write(home / "support" / "analyzeHeadless.bat", "@echo off\r\n");
    write(home / "Ghidra" / "application.properties", "application.version=12.2\napplication.java.min=25\n");
    return home;
}

fs::path makeJdk(const fs::path& home, const std::string& version) {
    write(home / "bin" / "javac.exe", "");
    write(home / "release", "JAVA_VERSION=\"" + version + "\"\n");
    return home;
}

struct AnalysisToolsTest : ::testing::Test {
    ludoris::testing::TempDir temp{"app-tools"};
    ludoris::testing::TempDir folders{"tool-folders"};
    std::unique_ptr<storage::Store> store = storage::Store::open(temp.path()).value();

    // Only what the player chose may count, whatever this PC has configured.
    void SetUp() override {
        SetEnvironmentVariableW(L"GHIDRA_INSTALL_DIR", nullptr);
        SetEnvironmentVariableW(L"JAVA_HOME", nullptr);
    }

    std::string saved(const char* key) {
        storage::PreferenceService preferences(*store);
        const auto value = preferences.get(key).value().value;
        return value.is_string() ? value.get<std::string>() : std::string();
    }
};

TEST_F(AnalysisToolsTest, NothingChosenIsSaidPlainly) {
    const auto tools = loadAnalysisTools(*store, {});
    EXPECT_FALSE(tools.ghidra.ready);
    EXPECT_FALSE(tools.ghidra.saved);
    EXPECT_FALSE(tools.java.ready);
    EXPECT_EQ(tools.ghidra.detail, "No Ghidra folder chosen");
    EXPECT_FALSE(tools.java.detail.empty());
}

TEST_F(AnalysisToolsTest, ChosenFoldersAreCheckedSavedAndCleared) {
    const auto ghidra = makeGhidra(folders.path() / "ghidra_12.2");
    const auto jdk = makeJdk(folders.path() / "jdk-25", "25.0.1");
    ASSERT_TRUE(chooseAnalysisTool(*store, AnalysisTool::Ghidra, ghidra, {}).ok());
    ASSERT_TRUE(chooseAnalysisTool(*store, AnalysisTool::Java, jdk, {}).ok());
    EXPECT_EQ(saved("deep.ghidra_path"), pathToUtf8(ghidra));
    EXPECT_EQ(saved("deep.java_path"), pathToUtf8(jdk));

    const auto tools = loadAnalysisTools(*store, {});
    EXPECT_TRUE(tools.ghidra.ready);
    EXPECT_EQ(tools.ghidra.detail, "Ghidra 12.2");
    EXPECT_TRUE(tools.java.ready);
    EXPECT_EQ(tools.java.detail, "JDK 25.0.1");
    EXPECT_TRUE(tools.java.saved);
    const auto options = inspection::ghidraOptionsFromPreferences(*store);
    ASSERT_TRUE(options.ghidraHome && options.javaHome);

    ASSERT_TRUE(clearAnalysisTool(*store, AnalysisTool::Ghidra).ok());
    EXPECT_EQ(saved("deep.ghidra_path"), "");
    EXPECT_FALSE(loadAnalysisTools(*store, {}).ghidra.ready);
}

TEST_F(AnalysisToolsTest, TheOnlyInstallationInsideAChosenFolderIsUsed) {
    const auto child = makeJdk(folders.path() / "jdk-25" / "jdk-25.0.1+8", "25.0.1");
    ASSERT_TRUE(chooseAnalysisTool(*store, AnalysisTool::Java, folders.path() / "jdk-25", {}).ok());
    EXPECT_EQ(saved("deep.java_path"), pathToUtf8(child));
    const auto nested = makeGhidra(folders.path() / "unzipped" / "ghidra_12.2_PUBLIC");
    ASSERT_TRUE(chooseAnalysisTool(*store, AnalysisTool::Ghidra, folders.path() / "unzipped", {}).ok());
    EXPECT_EQ(saved("deep.ghidra_path"), pathToUtf8(nested));
}

TEST_F(AnalysisToolsTest, AFolderThatDoesNotQualifyIsNotSaved) {
    fs::create_directories(folders.path() / "empty" / "child");
    const auto none = chooseAnalysisTool(*store, AnalysisTool::Java, folders.path() / "empty", {});
    ASSERT_FALSE(none.ok());
    EXPECT_NE(none.error().userMessage.find("not a JDK"), std::string::npos) << none.error().userMessage;

    makeJdk(folders.path() / "two" / "a", "25.0.1");
    makeJdk(folders.path() / "two" / "b", "25.0.2");
    const auto two = chooseAnalysisTool(*store, AnalysisTool::Java, folders.path() / "two", {});
    ASSERT_FALSE(two.ok());
    EXPECT_NE(two.error().userMessage.find("more than one"), std::string::npos) << two.error().userMessage;
    EXPECT_EQ(saved("deep.java_path"), "");

    EXPECT_FALSE(chooseAnalysisTool(*store, AnalysisTool::Ghidra, folders.path() / "empty", {}).ok());
    EXPECT_EQ(saved("deep.ghidra_path"), "");
}

TEST_F(AnalysisToolsTest, JavaOlderThanGhidraNeedsIsRefused) {
    ASSERT_TRUE(chooseAnalysisTool(*store, AnalysisTool::Ghidra, makeGhidra(folders.path() / "ghidra"), {}).ok());
    const auto old = chooseAnalysisTool(*store, AnalysisTool::Java, makeJdk(folders.path() / "jdk-17", "17.0.9"), {});
    ASSERT_FALSE(old.ok());
    EXPECT_NE(old.error().userMessage.find("25 or newer"), std::string::npos) << old.error().userMessage;
    EXPECT_EQ(saved("deep.java_path"), "");
}

// A program folder shaped like the package: the copies that come with Ludoris, each with its lock file.
fs::path makeShipped(const fs::path& appDir) {
    write(makeGhidra(appDir / "collectors" / "Ghidra") / "ghidra.lock.json", "{}");
    write(makeJdk(appDir / "collectors" / "Java", "25.0.5") / "ghidra.lock.json", "{}");
    return appDir;
}

TEST_F(AnalysisToolsTest, TheCopiesThatComeWithLudorisAreUsedWithNothingChosen) {
    const auto app = makeShipped(folders.path() / "app");
    // Another Java on the PC must not get in the way of the shipped one.
    SetEnvironmentVariableW(L"JAVA_HOME", makeJdk(folders.path() / "other-jdk", "26.0.1").wstring().c_str());
    const auto tools = loadAnalysisTools(*store, app);
    SetEnvironmentVariableW(L"JAVA_HOME", nullptr);
    EXPECT_TRUE(tools.ghidra.ready);
    EXPECT_TRUE(tools.ghidra.shipped);
    EXPECT_FALSE(tools.ghidra.saved);
    EXPECT_EQ(tools.ghidra.detail, "Ghidra 12.2, included with Ludoris");
    EXPECT_TRUE(tools.ghidra.folder.empty());
    EXPECT_TRUE(tools.java.ready);
    EXPECT_EQ(tools.java.detail, "JDK 25.0.5, included with Ludoris");
}

TEST_F(AnalysisToolsTest, AChosenFolderWinsOverTheShippedCopy) {
    const auto app = makeShipped(folders.path() / "app");
    const auto ghidra = makeGhidra(folders.path() / "own-ghidra");
    const auto jdk = makeJdk(folders.path() / "own-jdk", "25.0.1");
    ASSERT_TRUE(chooseAnalysisTool(*store, AnalysisTool::Ghidra, ghidra, app).ok());
    ASSERT_TRUE(chooseAnalysisTool(*store, AnalysisTool::Java, jdk, app).ok());
    const auto tools = loadAnalysisTools(*store, app);
    EXPECT_FALSE(tools.ghidra.shipped);
    EXPECT_EQ(tools.ghidra.folder, pathToUtf8(ghidra));
    EXPECT_EQ(tools.java.detail, "JDK 25.0.1");
}

TEST_F(AnalysisToolsTest, AChosenJavaThatIsGoneFallsBackToTheShippedOneAndSaysSo) {
    const auto app = makeShipped(folders.path() / "app");
    const auto jdk = makeJdk(folders.path() / "own-jdk", "25.0.1");
    ASSERT_TRUE(chooseAnalysisTool(*store, AnalysisTool::Java, jdk, app).ok());
    fs::remove_all(jdk);
    const auto tools = loadAnalysisTools(*store, app);
    EXPECT_TRUE(tools.java.ready);
    EXPECT_TRUE(tools.java.saved);
    EXPECT_EQ(tools.java.detail, "JDK 25.0.5 (the chosen folder cannot be used), included with Ludoris");
}

}  // namespace
