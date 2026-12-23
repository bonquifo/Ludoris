#include "../../src/platform/owned_process.h"
#include "presentmon/presentmon_test_support.h"

#include <gtest/gtest.h>

#include <condition_variable>

#include <windows.h>
#include <shellapi.h>
#include <tlhelp32.h>

#include <string>
#include <vector>

#pragma comment(lib, "shell32.lib")

namespace ludoris::capture {
namespace {

using testing::systemCmdExe;

std::vector<std::wstring> parseWithWindows(const std::wstring& commandLine) {
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(commandLine.c_str(), &argc);
    std::vector<std::wstring> out;
    if (argv) {
        for (int i = 0; i < argc; ++i) out.emplace_back(argv[i]);
        LocalFree(argv);
    }
    return out;
}

std::unique_ptr<OwnedProcess> startCmd(const std::wstring& script) {
    OwnedProcessOptions o;
    o.executable = systemCmdExe();
    o.arguments = {L"/c", script};
    auto p = OwnedProcess::start(o);
    EXPECT_TRUE(p.ok()) << (p.ok() ? "" : p.error().technicalDetail);
    return p.ok() ? std::move(p).value() : nullptr;
}

std::string readAll(OwnedProcess& p) {
    std::string out;
    char buf[4096];
    for (;;) {
        auto n = p.readStdout(buf, sizeof(buf));
        if (!n || n.value() == 0) break;
        out.append(buf, n.value());
    }
    return out;
}

// The ping.exe started by the script. The name matters: Windows reuses process ids, so long-lived unrelated processes
// whose real parent has exited can report the new cmd.exe as their parent.
std::vector<DWORD> pingChildPidsOf(DWORD parent) {
    std::vector<DWORD> out;
    UniqueHandle snap(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
    if (!snap) return out;
    PROCESSENTRY32W e{};
    e.dwSize = sizeof(e);
    for (BOOL ok = Process32FirstW(snap.get(), &e); ok; ok = Process32NextW(snap.get(), &e))
        if (e.th32ParentProcessID == parent && _wcsicmp(e.szExeFile, L"ping.exe") == 0) out.push_back(e.th32ProcessID);
    return out;
}

TEST(OwnedProcessQuoting, RoundTripsThroughCommandLineToArgvW) {
    const std::vector<std::wstring> cases = {
        L"simple",
        L"with space",
        L"",
        L"has\"quote",
        L"\"",
        L"trailing\\",
        L"trailing space \\",
        L"back\\\\\"quote",
        L"two\\\\",
        L"C:\\Program Files\\Some App\\",
        L"\\\\server\\share name\\",
        L"tab\there",
        L"new\nline",
        L"a\\b\\c",
        L"--flag=value with space",
        L"\u00fcn\u00efc\u00f6d\u00e9 \u65e5\u672c\u8a9e \U0001F600",
        L"ends\\ ",
        L"\"\"\"",
        L"\\\"\\\"",
    };
    const std::filesystem::path exe = L"C:\\Program Files\\Ludoris Test\\helper tool.exe";
    // Every case alone and all of them together.
    for (const auto& c : cases) {
        const auto argv = parseWithWindows(buildCommandLine(exe, {c}));
        ASSERT_EQ(argv.size(), 2u) << "case: " << toUtf8(c);
        EXPECT_EQ(argv[0], exe.wstring());
        EXPECT_EQ(argv[1], c) << "case: " << toUtf8(c);
    }
    const auto argv = parseWithWindows(buildCommandLine(exe, cases));
    ASSERT_EQ(argv.size(), cases.size() + 1);
    for (std::size_t i = 0; i < cases.size(); ++i) EXPECT_EQ(argv[i + 1], cases[i]) << "index " << i;
}

TEST(OwnedProcessQuoting, SimpleArgumentsAreLeftAlone) {
    EXPECT_EQ(quoteCommandLineArgument(L"--process_id"), L"--process_id");
    EXPECT_EQ(quoteCommandLineArgument(L"1234"), L"1234");
    EXPECT_EQ(quoteCommandLineArgument(L""), L"\"\"");
    EXPECT_EQ(quoteCommandLineArgument(L"a b"), L"\"a b\"");
    EXPECT_EQ(quoteCommandLineArgument(L"a b\\"), L"\"a b\\\\\"");
}

TEST(ByteRingBufferTest, KeepsTheMostRecentBytes) {
    ByteRingBuffer ring(8);
    ring.append("abc", 3);
    EXPECT_EQ(ring.snapshot(), "abc");
    ring.append("defgh", 5);
    EXPECT_EQ(ring.snapshot(), "abcdefgh");
    ring.append("ij", 2);
    EXPECT_EQ(ring.snapshot(), "cdefghij");
    EXPECT_EQ(ring.discarded(), 2u);
    ring.append("0123456789ABCDEF", 16);   // larger than the capacity
    EXPECT_EQ(ring.snapshot(), "89ABCDEF");
    EXPECT_EQ(ring.size(), 8u);
    EXPECT_EQ(ring.totalAppended(), 8u + 2u + 16u);
}

TEST(DecodeProcessTextTest, HandlesNarrowAndUtf16) {
    EXPECT_EQ(decodeProcessText("plain\r\n"), "plain\r\n");
    EXPECT_EQ(decodeProcessText("\xEF\xBB\xBF" "bom"), "bom");
    const std::string utf16("\xFF\xFE" "e\0r\0r\0", 8);
    EXPECT_EQ(decodeProcessText(utf16), "err");
    const std::string noBom("e\0r\0r\0", 6);
    EXPECT_EQ(decodeProcessText(noBom), "err");
}

TEST(OwnedProcessTest, StdoutArrivesThroughAPipeAsNarrowText) {
    auto p = startCmd(L"echo hello pipe");
    ASSERT_TRUE(p);
    EXPECT_EQ(readAll(*p), "hello pipe\r\n");
    auto code = p->wait(std::chrono::seconds(10));
    ASSERT_TRUE(code.ok());
    EXPECT_EQ(code.value(), 0u);
}

TEST(OwnedProcessTest, ExitCodeIsReported) {
    auto p = startCmd(L"exit 7");
    ASSERT_TRUE(p);
    auto code = p->wait(std::chrono::seconds(10));
    ASSERT_TRUE(code.ok());
    EXPECT_EQ(code.value(), 7u);
    EXPECT_EQ(p->exitCode().value(), 7u);
    EXPECT_FALSE(p->running());
}

TEST(OwnedProcessTest, StderrTailIsCappedAtSixtyFourKiB) {
    // About 250 KB on stderr, ending with a marker: only the newest 64 KiB may be kept.
    auto p = startCmd(L"(for /L %i in (1,1,6000) do @echo 0123456789012345678901234567890123456789 1>&2) & echo FINAL-MARKER 1>&2");
    ASSERT_TRUE(p);
    (void)readAll(*p);
    ASSERT_TRUE(p->wait(std::chrono::seconds(60)).ok());
    ASSERT_TRUE(p->waitStderrDrained(std::chrono::seconds(10)));
    const std::string tail = p->stderrTail();
    EXPECT_LE(tail.size(), kMaxStderrBytes);
    EXPECT_GT(tail.size(), kMaxStderrBytes - 128);
    EXPECT_NE(tail.find("FINAL-MARKER"), std::string::npos);
    EXPECT_GT(p->stderrBytesTotal(), 200'000u);
    EXPECT_GT(p->stderrBytesDiscarded(), 100'000u);
}

TEST(OwnedProcessTest, WaitTimesOutThenTerminateEndsIt) {
    auto p = startCmd(L"ping -n 60 127.0.0.1 >nul");
    ASSERT_TRUE(p);
    auto w = p->wait(std::chrono::milliseconds(200));
    ASSERT_FALSE(w.ok());
    EXPECT_EQ(w.error().code, ErrorCode::Timeout);
    EXPECT_TRUE(p->running());
    ASSERT_TRUE(p->terminate(9).ok());
    auto code = p->wait(std::chrono::seconds(10));
    ASSERT_TRUE(code.ok());
    EXPECT_EQ(code.value(), 9u);
    EXPECT_TRUE(p->terminate(9).ok());   // already gone: not an error
}

TEST(OwnedProcessTest, ClosingTheOwnerKillsTheWholeJob) {
    auto p = startCmd(L"ping -n 60 127.0.0.1 >nul");
    ASSERT_TRUE(p);
    // Wait for the grandchild (ping.exe) to exist.
    DWORD grandchild = 0;
    for (int i = 0; i < 100 && grandchild == 0; ++i) {
        const auto kids = pingChildPidsOf(p->pid());
        if (!kids.empty()) grandchild = kids.front();
        else Sleep(50);
    }
    ASSERT_NE(grandchild, 0u) << "the grandchild process never appeared";
    UniqueHandle gc(OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, grandchild));
    ASSERT_TRUE(gc);
    ASSERT_EQ(WaitForSingleObject(gc.get(), 0), static_cast<DWORD>(WAIT_TIMEOUT));
    p.reset();   // destructor: job kill
    EXPECT_EQ(WaitForSingleObject(gc.get(), 10'000), static_cast<DWORD>(WAIT_OBJECT_0)) << "the grandchild survived the owner";
}

TEST(OwnedProcessTest, KillJobEndsTheTree) {
    auto p = startCmd(L"ping -n 60 127.0.0.1 >nul");
    ASSERT_TRUE(p);
    DWORD grandchild = 0;
    for (int i = 0; i < 100 && grandchild == 0; ++i) {
        const auto kids = pingChildPidsOf(p->pid());
        if (!kids.empty()) grandchild = kids.front();
        else Sleep(50);
    }
    ASSERT_NE(grandchild, 0u);
    UniqueHandle gc(OpenProcess(SYNCHRONIZE, FALSE, grandchild));
    ASSERT_TRUE(gc);
    ASSERT_TRUE(p->killJob(5).ok());
    EXPECT_EQ(p->wait(std::chrono::seconds(10)).value(), 5u);
    EXPECT_EQ(WaitForSingleObject(gc.get(), 10'000), static_cast<DWORD>(WAIT_OBJECT_0));
}

TEST(OwnedProcessTest, OnlyTheListedHandlesAreInherited) {
    // A file opened with share mode 0 and an inheritable handle: if the child inherited it, reopening would fail with a
    // sharing violation after the parent closes its own copy.
    const auto path = std::filesystem::temp_directory_path() / (L"ludoris-inherit-" + std::to_wstring(GetCurrentProcessId()) + L".tmp");
    SECURITY_ATTRIBUTES inheritable{sizeof(inheritable), nullptr, TRUE};
    HANDLE leaky = CreateFileW(path.c_str(), GENERIC_WRITE, 0, &inheritable, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    ASSERT_NE(leaky, INVALID_HANDLE_VALUE);
    auto p = startCmd(L"ping -n 20 127.0.0.1 >nul");
    ASSERT_TRUE(p);
    CloseHandle(leaky);
    HANDLE reopened = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    const DWORD err = GetLastError();
    EXPECT_NE(reopened, INVALID_HANDLE_VALUE) << "the helper inherited a handle it was not given (Win32 error " << err << ")";
    if (reopened != INVALID_HANDLE_VALUE) CloseHandle(reopened);
    p.reset();
    std::error_code ec;
    std::filesystem::remove(path, ec);
}

TEST(OwnedProcessTest, PumpDeliversOutputAndEnd) {
    OwnedProcessOptions o;
    o.executable = systemCmdExe();
    o.arguments = {L"/c", L"echo one & echo two"};
    auto p = OwnedProcess::start(o);
    ASSERT_TRUE(p.ok());
    std::mutex m;
    std::string got;
    bool ended = false;
    std::condition_variable cv;
    ASSERT_TRUE(p.value()->startStdoutPump(
        [&](std::string_view s) {
            std::lock_guard<std::mutex> l(m);
            got.append(s);
        },
        [&] {
            std::lock_guard<std::mutex> l(m);
            ended = true;
            cv.notify_all();
        }).ok());
    std::unique_lock<std::mutex> l(m);
    ASSERT_TRUE(cv.wait_for(l, std::chrono::seconds(10), [&] { return ended; }));
    EXPECT_NE(got.find("one"), std::string::npos);
    EXPECT_NE(got.find("two"), std::string::npos);
}

TEST(OwnedProcessTest, RejectsRelativeAndMissingExecutables) {
    OwnedProcessOptions o;
    o.executable = L"cmd.exe";
    auto a = OwnedProcess::start(o);
    ASSERT_FALSE(a.ok());
    EXPECT_EQ(a.error().code, ErrorCode::InvalidArgument);
    o.executable = L"C:\\definitely\\not\\here\\nothing.exe";
    auto b = OwnedProcess::start(o);
    ASSERT_FALSE(b.ok());
    EXPECT_EQ(b.error().code, ErrorCode::NotFound);
}

TEST(OwnedProcessTest, ArgumentsWithSpacesAndQuotesReachTheChildIntact) {
    // cmd.exe echoes what follows /c; a path with a space survives when quoted by the rules above.
    OwnedProcessOptions o;
    o.executable = systemCmdExe();
    o.arguments = {L"/c", L"echo spaced value"};
    auto p = OwnedProcess::start(o);
    ASSERT_TRUE(p.ok());
    EXPECT_EQ(readAll(*p.value()), "spaced value\r\n");
}

}  // namespace
}  // namespace ludoris::capture
