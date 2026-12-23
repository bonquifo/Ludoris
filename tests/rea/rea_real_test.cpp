// The shipped copy of REA on the self-built Unity fixtures (tools\build-unity-fixture.ps1). Label `rea_real`; each test
// skips, saying so, when external\rea or what it reads is not there. Nothing here starts a fixture game.
#include "../../src/inspection/rea/rea_report.h"
#include "../support/temp_dir.h"

#include <gtest/gtest.h>

#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <psapi.h>

#include <array>
#include <atomic>
#include <iostream>
#include <thread>

namespace ludoris::inspection {
namespace {

namespace fs = std::filesystem;
using ludoris::testing::fingerprintTree;
using ludoris::testing::TempDir;

const fs::path kRepo = fromUtf8(LUDORIS_REPO_ROOT);
const fs::path kRea = kRepo / L"external" / L"rea";
const fs::path kFullRea = kRepo / L"external" / L"rea-full";
const fs::path kMono = kRepo / L"out" / L"fixtures" / L"unity" / L"Mono2x";
const fs::path kIl2cpp = kRepo / L"out" / L"fixtures" / L"unity" / L"IL2CPP";
const fs::path kManaged = kMono / L"LudorisUnityFixture_Data" / L"Managed";
const fs::path kCode = kManaged / L"Assembly-CSharp.dll";
const fs::path kMetadata = kIl2cpp / L"LudorisUnityFixture_Data" / L"il2cpp_data" / L"Metadata" / L"global-metadata.dat";
const fs::path kBinary = kIl2cpp / L"GameAssembly.dll";

std::string hashOf(const fs::path& file) { return sha256FileHex(file, {}).value(); }

bool ownsTcpConnection(std::uint32_t pid) {
    for (const ULONG family : {static_cast<ULONG>(AF_INET), static_cast<ULONG>(AF_INET6)}) {
        std::vector<unsigned char> buffer;
        DWORD size = 0;
        DWORD result = ERROR_INSUFFICIENT_BUFFER;
        for (int i = 0; i < 5 && result == ERROR_INSUFFICIENT_BUFFER; ++i) {
            buffer.resize(size);
            result = GetExtendedTcpTable(buffer.empty() ? nullptr : buffer.data(), &size, FALSE, family, TCP_TABLE_OWNER_PID_ALL, 0);
        }
        EXPECT_EQ(result, static_cast<DWORD>(NO_ERROR));
        if (result != NO_ERROR) continue;
        if (family == AF_INET) {
            const auto* table = reinterpret_cast<const MIB_TCPTABLE_OWNER_PID*>(buffer.data());
            for (DWORD i = 0; i < table->dwNumEntries; ++i)
                if (table->table[i].dwOwningPid == pid) return true;
        } else {
            const auto* table = reinterpret_cast<const MIB_TCP6TABLE_OWNER_PID*>(buffer.data());
            for (DWORD i = 0; i < table->dwNumEntries; ++i)
                if (table->table[i].dwOwningPid == pid) return true;
        }
    }
    return false;
}

class ReaRealTest : public ::testing::Test {
protected:
    ReaRealTest() : dir_("rea-real"), root_(storage::DataRoot::open(dir_ / L"data").value()) {}

    void SetUp() override {
        if (!fs::exists(kRea / L"node.exe")) GTEST_SKIP() << "external\\rea is not there: run tools\\bootstrap-rea.ps1";
        if (!fs::exists(kCode) || !fs::exists(kBinary)) GTEST_SKIP() << "no fixtures: run tools\\build-unity-fixture.ps1";
        auto found = discoverRea(kRepo / L"out");
        ASSERT_TRUE(found) << found.error().userMessage << " " << found.error().technicalDetail;
        install_ = found.value();
    }

    struct Answer {
        std::uint32_t exitCode = 0;
        nlohmann::json report;
    };
    template <class Request>
    Answer ask(const ReaInstall& install, const Request& request) {
        NodeReaRunner runner(root_, install);
        std::string output;
        auto run = runner.run(request, [&](std::string_view chunk) { output += chunk; return true; }, {});
        EXPECT_TRUE(run) << run.error().technicalDetail;
        if (!run) return {};
        Answer a{run.value().exitCode, nlohmann::json::parse(output, nullptr, false)};
        EXPECT_FALSE(a.report.is_discarded()) << output.substr(0, 500) << run.value().stderrTail;
        return a;
    }

    TempDir dir_;
    storage::DataRoot root_;
    ReaInstall install_;
};

TEST_F(ReaRealTest, TheTrimmedCopyAnswersLikeTheFullPackage) {
    if (!fs::exists(kFullRea / L"package" / L"scripts" / L"rea.mjs")) GTEST_SKIP() << "external\\rea-full is not there";
    ReaInstall full = install_;
    full.home = kFullRea;
    full.script = kFullRea / L"package" / L"scripts" / L"rea.mjs";
    const fs::path junk = dir_ / L"junk.bin";
    ludoris::testing::writeFile(junk, std::vector<unsigned char>(4096, 0x5A));

    const std::array<ManagedRequest, 4> managed{{{kCode, {}}, {kManaged / L"mscorlib.dll", {}}, {kBinary, {}}, {junk, {}}}};
    for (const auto& request : managed) {
        const Answer a = ask(install_, request), b = ask(full, request);
        EXPECT_EQ(a.exitCode, b.exitCode) << pathToUtf8(request.assembly);
        EXPECT_TRUE(a.report == b.report) << pathToUtf8(request.assembly);
    }
    const std::array<Il2cppRequest, 4> il2cpp{{{kMetadata, {}, {}, {}, false},
                                               {kMetadata, kBinary, {}, {}, true},
                                               {kMetadata, kCode, {}, {}, true},
                                               {junk, {}, {}, {}, false}}};
    for (const auto& request : il2cpp) {
        const Answer a = ask(install_, request), b = ask(full, request);
        EXPECT_EQ(a.exitCode, b.exitCode) << pathToUtf8(request.metadata) << " " << pathToUtf8(request.binary);
        EXPECT_TRUE(a.report == b.report) << pathToUtf8(request.metadata) << " " << pathToUtf8(request.binary);
    }
}

TEST_F(ReaRealTest, ReadsTheGamesOwnCodeFromBothBuildKinds) {
    NodeReaRunner runner(root_, install_);
    const std::array<std::string_view, 2> managedLists{"types", "call_edges"};
    std::vector<std::string> types;
    std::size_t calls = 0;
    auto mono = readReaReport(runner, ManagedRequest{kCode, hashOf(kCode)}, managedLists,
                              [&](std::string_view list, const nlohmann::json& e) {
                                  if (list == "types") types.push_back(e.value("full_name", ""));
                                  else ++calls;
                              }, {});
    ASSERT_TRUE(mono) << mono.error().userMessage << " " << mono.error().technicalDetail;
    EXPECT_FALSE(mono.value().incomplete);
    EXPECT_NE(std::find(types.begin(), types.end(), "LudorisFixture.Gameplay.EnemySpawner"), types.end());
    EXPECT_GT(calls, 0u);

    const std::array<std::string_view, 2> il2cppLists{"methods", "method_addresses"};
    std::size_t methods = 0, addresses = 0;
    bool spawnerUpdate = false;
    auto native = readReaReport(runner, Il2cppRequest{kMetadata, kBinary, hashOf(kMetadata), hashOf(kBinary), true}, il2cppLists,
                                [&](std::string_view list, const nlohmann::json& e) {
                                    if (list == "methods") {
                                        ++methods;
                                        spawnerUpdate |= e.value("name", "") == "Update";
                                    } else {
                                        ++addresses;
                                    }
                                }, {});
    ASSERT_TRUE(native) << native.error().userMessage << " " << native.error().technicalDetail;
    EXPECT_FALSE(native.value().incomplete);
    EXPECT_GT(methods, 1000u);
    EXPECT_EQ(methods, addresses);
    EXPECT_TRUE(spawnerUpdate);

    auto nothing = readReaReport(runner, ManagedRequest{kBinary, hashOf(kBinary)}, managedLists,
                                 [](std::string_view, const nlohmann::json&) {}, {});
    ASSERT_TRUE(nothing) << nothing.error().technicalDetail;
    EXPECT_TRUE(nothing.value().incomplete) << "a file with no managed code is not one with nothing found";
}

TEST_F(ReaRealTest, ChangesNothingAndConnectsNowhereFromAFolderWithSpacesAndAccents) {
    const fs::path game = dir_ / fromUtf8("Spiel Ordner \xC3\xBC \xC3\xA9");
    fs::create_directories(game / L"real");
    fs::copy_file(kCode, game / L"real" / L"Assembly-CSharp.dll");
    const bool linked = ludoris::testing::makeJunction(game / L"link", game / L"real");
    const fs::path input = game / (linked ? L"link" : L"real") / L"Assembly-CSharp.dll";
    const auto gameBefore = fingerprintTree(game / L"real");
    const auto reaBefore = fingerprintTree(install_.home);

    std::atomic<std::uint32_t> pid{0};
    std::atomic<bool> done{false}, connected{false};
    std::atomic<int> looks{0};
    std::thread watcher([&] {
        while (!done) {
            if (pid != 0) {
                if (ownsTcpConnection(pid)) connected = true;
                ++looks;
            }
            Sleep(2);
        }
    });
    ReaRunnerOptions options;
    options.onStarted = [&](std::uint32_t id) { pid = id; };
    NodeReaRunner runner(root_, install_, options);
    const std::array<std::string_view, 1> lists{"types"};
    std::size_t types = 0;
    auto r = readReaReport(runner, ManagedRequest{input, hashOf(input)}, lists,
                           [&](std::string_view, const nlohmann::json&) { ++types; }, {});
    done = true;
    watcher.join();
    if (linked) ludoris::testing::removeJunction(game / L"link");

    ASSERT_TRUE(r) << r.error().userMessage << " " << r.error().technicalDetail;
    EXPECT_GT(types, 0u);
    EXPECT_GT(looks.load(), 0);
    EXPECT_FALSE(connected.load());
    EXPECT_TRUE(fingerprintTree(game / L"real") == gameBefore);
    EXPECT_TRUE(fingerprintTree(install_.home) == reaBefore);
    EXPECT_TRUE(fs::is_empty(root_.dir(storage::Dir::Tmp)));
}

// The "10 MB case" of the plan: the largest managed assembly at hand, from the Unity editor that builds the fixtures.
TEST_F(ReaRealTest, ReadsATenMegabyteAssemblyWithoutHoldingItsReport) {
    fs::path big;
    std::error_code ec;
    for (const auto& editor : fs::directory_iterator(L"C:\\Program Files\\Unity\\Hub\\Editor", ec)) {
        const fs::path candidate = editor.path() / L"Editor" / L"Data" / L"Managed" / L"UnityEngine" / L"UnityEditor.CoreModule.dll";
        if (big.empty() && fs::is_regular_file(candidate)) big = candidate;
    }
    if (big.empty()) GTEST_SKIP() << "no Unity editor on this machine";
    const auto committed = [] {
        PROCESS_MEMORY_COUNTERS counters{sizeof(counters)};
        GetProcessMemoryInfo(GetCurrentProcess(), &counters, sizeof(counters));
        return counters.PeakPagefileUsage;
    };
    const std::string hash = hashOf(big);
    const auto before = committed();
    const auto start = std::chrono::steady_clock::now();
    NodeReaRunner runner(root_, install_);
    const std::array<std::string_view, 2> lists{"types", "call_edges"};
    std::uint64_t types = 0, calls = 0;
    auto r = readReaReport(runner, ManagedRequest{big, hash}, lists, [&](std::string_view list, const nlohmann::json&) {
        ++(list == "types" ? types : calls);
    }, {});
    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    const std::uint64_t growth = (committed() - before) >> 20;
    std::cout << pathToUtf8(big) << ": " << fs::file_size(big) << " bytes, " << seconds << " s, " << types << " types, " << calls
              << " calls, ";
    if (r) std::cout << (r.value().outputBytes >> 20) << " MB of output, REA peak " << (r.value().peakMemoryBytes >> 20) << " MB, ";
    else std::cout << "stopped: " << r.error().userMessage << " ";
    std::cout << "this process grew " << growth << " MB\n";
    if (!r)
        EXPECT_TRUE(r.error().code == ErrorCode::LimitExceeded || r.error().code == ErrorCode::Timeout) << r.error().technicalDetail;
    else
        EXPECT_GT(calls, 100000u);
#ifndef __SANITIZE_ADDRESS__   // the sanitizer keeps freed memory aside, so growth says nothing about ours there
    EXPECT_LT(growth, 500u);
#else
    (void)growth;
#endif
}

}  // namespace
}  // namespace ludoris::inspection
