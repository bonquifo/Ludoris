// The REA runner and report reader against a self-owned stand-in for Node.js (fake_node.cpp).
#include "../../src/inspection/rea/rea_report.h"
#include "../../src/platform/win_handle.h"
#include "../support/temp_dir.h"

#include <gtest/gtest.h>

#include <array>
#include <chrono>
#include <thread>

namespace ludoris::inspection {
namespace {

namespace fs = std::filesystem;
using ludoris::testing::TempDir;
using ludoris::testing::writeText;

constexpr std::array<std::string_view, 1> kTypes{"types"};
const std::string kHash = "aaaa";

std::string envelope(const std::string& sha = kHash, const std::string& operation = "inspect_managed_members", int format = 2) {
    return R"({"evidence_format":)" + std::to_string(format) + R"(,"operation":")" + operation +
           R"(","subject":{"identity":{"kind":"file","sha256":")" + sha + R"("}},)";
}
std::string report(const std::string& types, const std::string& coverage = "complete") {
    return envelope() + R"("normalized_result":{"coverage":{"state":")" + coverage + R"("},"types":[)" + types + "]}}\n";
}

class ReaRunnerTest : public ::testing::Test {
protected:
    ReaRunnerTest() : dir_("rea"), root_(storage::DataRoot::open(dir_ / L"data").value()) {}

    Result<ReaReport> read(const std::string& mode, const std::string& payload, std::stop_token stop = {},
                           std::chrono::milliseconds timeout = std::chrono::seconds(30)) {
        const fs::path input = dir_ / L"input.dll";
        writeText(input, mode + "\n" + payload);
        ReaInstall install;
        install.home = dir_ / L"rea";
        install.node = LUDORIS_FAKE_NODE;
        install.script = install.home / L"package" / L"scripts" / L"rea.mjs";
        options_.heapMb = 2048;
        options_.onStarted = [this](std::uint32_t pid) { child_.reset(OpenProcess(SYNCHRONIZE, FALSE, pid)); };
        NodeReaRunner runner(root_, install, options_);
        ManagedRequest request{input, kHash, timeout};
        entries_.clear();
        return readReaReport(runner, request, kTypes, [this](std::string_view, const nlohmann::json& e) { entries_.push_back(e); }, stop);
    }

    ErrorCode failureOf(const std::string& mode, const std::string& payload) {
        auto r = read(mode, payload);
        EXPECT_FALSE(r) << payload;
        return r ? ErrorCode::Internal : r.error().code;
    }

    bool childGone() const { return child_ && WaitForSingleObject(child_.get(), 0) == WAIT_OBJECT_0; }
    bool workFolderGone() const { return fs::is_empty(root_.dir(storage::Dir::Tmp)); }

    TempDir dir_;
    storage::DataRoot root_;
    ReaRunnerOptions options_;
    std::vector<nlohmann::json> entries_;
    UniqueHandle child_;
};

TEST_F(ReaRunnerTest, HandsOverTheAskedListInOrderAndNothingElse) {
    auto r = read("print", envelope() + R"("normalized_result":{"coverage":{"state":"complete","issues":[]},)"
                                        R"("call_edges":[{"caller":"x"}],"types":[{"name":"A","list":{"of":[1,{"b":null}]}},{"name":"B"}]}})");
    ASSERT_TRUE(r) << r.error().technicalDetail;
    ASSERT_EQ(entries_.size(), 2u);
    EXPECT_EQ(entries_[0], nlohmann::json::parse(R"({"name":"A","list":{"of":[1,{"b":null}]}})"));
    EXPECT_EQ(entries_[1]["name"], "B");
    EXPECT_FALSE(r.value().incomplete);
    EXPECT_GT(r.value().outputBytes, 0u);
    EXPECT_GT(r.value().peakMemoryBytes, 0u);
    EXPECT_TRUE(childGone());
    EXPECT_TRUE(workFolderGone());
}

TEST_F(ReaRunnerTest, ReadsAReportMuchLargerThanWhatItHoldsAtOnce) {
    auto r = read("many", envelope() + R"("normalized_result":{"coverage":{"state":"complete"},"types":[)");
    ASSERT_TRUE(r) << r.error().technicalDetail;
    ASSERT_EQ(entries_.size(), 200000u);
    EXPECT_EQ(entries_.back()["name"], "type_199999");
    EXPECT_GT(r.value().outputBytes, 8u << 20);
}

TEST_F(ReaRunnerTest, PartialCoverageOrNoCodeIsIncompleteNotEmpty) {
    for (const auto& payload : {report(R"({"name":"A"})", "partial"), report("")}) {
        auto r = read("print", payload);
        ASSERT_TRUE(r) << r.error().technicalDetail;
        EXPECT_TRUE(r.value().incomplete) << payload;
    }
}

TEST_F(ReaRunnerTest, RefusesAReportAboutOtherBytesOrOfAnotherKind) {
    const std::string body = R"("normalized_result":{"coverage":{"state":"complete"},"types":[]}})";
    EXPECT_EQ(failureOf("print", envelope("bbbb") + body), ErrorCode::IntegrityError);
    EXPECT_EQ(failureOf("print", envelope(kHash, "inspect_il2cpp_metadata") + body), ErrorCode::ParseError);
    EXPECT_EQ(failureOf("print", envelope(kHash, "inspect_managed_members", 3) + body), ErrorCode::ParseError);
}

TEST_F(ReaRunnerTest, BadOrMissingOutputIsAParseFailure) {
    EXPECT_EQ(failureOf("print", "this is not JSON"), ErrorCode::ParseError);
    EXPECT_EQ(failureOf("print", report("").substr(0, 40)), ErrorCode::ParseError);
    EXPECT_EQ(failureOf("silent", ""), ErrorCode::ParseError);
    EXPECT_EQ(failureOf("print", std::string(10000, '[')), ErrorCode::ParseError);
    EXPECT_TRUE(workFolderGone());
}

TEST_F(ReaRunnerTest, NamesWhyAChildThatFailedDidSo) {
    EXPECT_EQ(failureOf("fail", R"({"code":"unsupported_target","category":"unsupported_target","message":"version 99"})"),
              ErrorCode::Unsupported);
    EXPECT_EQ(failureOf("fail", R"({"code":"x","category":"unavailable","message":"gone"})"), ErrorCode::ProviderFailure);
    EXPECT_EQ(failureOf("complain", "Error: Cannot find module 'zod'"), ErrorCode::IntegrityError);
    auto crashed = read("complain", "FATAL ERROR: heap out of memory");
    ASSERT_FALSE(crashed);
    EXPECT_EQ(crashed.error().code, ErrorCode::ProviderFailure);
    EXPECT_NE(crashed.error().technicalDetail.find("heap out of memory"), std::string::npos);
}

TEST_F(ReaRunnerTest, StopsAChildThatHangs) {
    auto r = read("hang", "", {}, std::chrono::milliseconds(400));
    ASSERT_FALSE(r);
    EXPECT_EQ(r.error().code, ErrorCode::Timeout);
    EXPECT_TRUE(childGone());
    EXPECT_TRUE(workFolderGone());
}

TEST_F(ReaRunnerTest, StopsWhenCanceled) {
    std::stop_source source;
    std::jthread canceler([&] {
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
        source.request_stop();
    });
    auto r = read("hang", "", source.get_token());
    ASSERT_FALSE(r);
    EXPECT_EQ(r.error().code, ErrorCode::Canceled);
    EXPECT_TRUE(childGone());
    EXPECT_TRUE(workFolderGone());
}

TEST_F(ReaRunnerTest, StopsAtTheOutputLimit) {
    options_.maxOutputBytes = 1u << 20;
    auto r = read("endless", "");
    ASSERT_FALSE(r);
    EXPECT_EQ(r.error().code, ErrorCode::LimitExceeded);
    EXPECT_TRUE(childGone());
    EXPECT_TRUE(workFolderGone());
}

TEST_F(ReaRunnerTest, GivesTheChildOnlyItsOwnEnvironmentAndTheRightsItNeeds) {
    SetEnvironmentVariableW(L"NODE_OPTIONS", L"--inspect");
    auto r = read("surroundings", envelope() + R"("normalized_result":{"coverage":{"state":"complete"},"types":[)");
    SetEnvironmentVariableW(L"NODE_OPTIONS", nullptr);
    ASSERT_TRUE(r) << r.error().technicalDetail;
    std::vector<std::string> arguments, names;
    std::string work;
    int priority = 0;
    for (const auto& e : entries_) {
        if (e.contains("argument")) arguments.push_back(e["argument"]);
        if (e.contains("variable")) {
            const std::string v = e["variable"];
            names.push_back(v.substr(0, v.find('=')));
            if (names.back() == "TEMP") work = v.substr(v.find('=') + 1);
        }
        if (e.contains("priority")) priority = e["priority"];
    }
    std::sort(names.begin(), names.end());
    EXPECT_EQ(names, (std::vector<std::string>{"APPDATA", "HOME", "LOCALAPPDATA", "NO_UPDATE_NOTIFIER", "PATH", "SystemRoot", "TEMP",
                                               "TMP", "USERPROFILE"}));
    EXPECT_EQ(priority, BELOW_NORMAL_PRIORITY_CLASS);

    const std::string input = pathToUtf8(fs::canonical(dir_ / L"input.dll"));
    ASSERT_GE(arguments.size(), 8u);
    EXPECT_EQ(arguments[0], "--max-old-space-size=2048");
    EXPECT_EQ(arguments[1], "--permission");
    std::vector<std::string> rights;
    for (const auto& a : arguments)
        if (a.rfind("--allow", 0) == 0) rights.push_back(a);
    EXPECT_EQ(rights, (std::vector<std::string>{"--allow-fs-read=" + pathToUtf8(dir_ / L"rea" / L"package"), "--allow-fs-read=" + work,
                                                "--allow-fs-read=" + input, "--allow-fs-write=" + work}));
    EXPECT_NE(std::find(arguments.begin(), arguments.end(), "inspect-managed-members"), arguments.end());
    EXPECT_FALSE(fs::exists(fromUtf8(work))) << "the work folder and what the child left in it are removed";
}

TEST(ReaHeapTest, TakesHalfTheFreeMemoryUpToALimit) {
    EXPECT_EQ(reaHeapMb(100ull << 30).value(), 8192u);
    EXPECT_EQ(reaHeapMb(6000ull << 20).value(), 3000u);
    EXPECT_EQ(reaHeapMb(4096ull << 20).value(), 2048u);
    ASSERT_FALSE(reaHeapMb(4000ull << 20));
    EXPECT_EQ(reaHeapMb(0).error().code, ErrorCode::Unavailable);
}

// A folder that looks like a shipped copy, with a stand-in node.exe.
class ReaDiscoveryTest : public ::testing::Test {
protected:
    ReaDiscoveryTest() : dir_("rea-find") {
        const fs::path home = dir_ / L"collectors" / L"REA";
        fs::create_directories(home / L"package" / L"scripts");
        fs::copy_file(LUDORIS_REA_LOCK, home / L"rea.lock.json");
        writeText(home / L"package" / L"package.json", R"({"name":"rea-agents","version":"7.1.0"})");
        writeText(home / L"package" / L"scripts" / L"rea.mjs", "");
        writeText(home / L"node.exe", "not Node.js");
    }
    ErrorCode code() {
        auto r = discoverRea(dir_.path());
        return r ? ErrorCode::Internal : r.error().code;
    }
    TempDir dir_;
};

TEST_F(ReaDiscoveryTest, RefusesAnotherNodeOrAnotherVersionAndReportsWhatIsMissing) {
    EXPECT_EQ(code(), ErrorCode::IntegrityError) << "node.exe has another hash";
    writeText(dir_ / L"collectors" / L"REA" / L"package" / L"package.json", R"({"version":"7.2.0"})");
    EXPECT_EQ(code(), ErrorCode::IntegrityError);
    fs::remove(dir_ / L"collectors" / L"REA" / L"node.exe");
    EXPECT_EQ(code(), ErrorCode::Unavailable);
    fs::remove_all(dir_ / L"collectors");
    EXPECT_EQ(code(), ErrorCode::Unavailable);
}

}  // namespace
}  // namespace ludoris::inspection
