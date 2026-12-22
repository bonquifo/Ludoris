#include "../../src/capture/process_watcher.h"

#include "../../src/platform/file_identity.h"
#include "../../src/platform/text.h"

#include <gtest/gtest.h>

#include <map>

using namespace ludoris;
using namespace ludoris::capture;

namespace {

class FakeSystem final : public IProcessSystem {
public:
    struct Proc {
        ProcessInfo info;
        std::string fileId;
        bool fileIdDenied = false;
        bool pinFails = false;
    };
    std::map<std::uint32_t, Proc> procs;
    int pins = 0;

    std::vector<std::uint32_t> enumerate() override {
        std::vector<std::uint32_t> v{0, 4};
        for (auto& [pid, p] : procs) v.push_back(pid);
        return v;
    }
    Result<ProcessInfo> inspect(std::uint32_t pid) override {
        auto it = procs.find(pid);
        if (it == procs.end()) return makeError(ErrorCode::NotFound, Subsystem::Capture, "none");
        return it->second.info;
    }
    Result<std::string> imageFileId(const std::filesystem::path& image) override {
        for (auto& [pid, p] : procs) {
            if (p.info.imagePath == image) {
                if (p.fileIdDenied) return makeError(ErrorCode::Denied, Subsystem::Capture, "no");
                return p.fileId;
            }
        }
        return makeError(ErrorCode::NotFound, Subsystem::Capture, "none");
    }
    Result<UniqueHandle> pin(std::uint32_t pid, std::int64_t creation) override {
        ++pins;
        auto it = procs.find(pid);
        if (it == procs.end() || it->second.pinFails || it->second.info.creationFiletime != creation)
            return makeError(ErrorCode::NotFound, Subsystem::Capture, "gone");
        return UniqueHandle(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    }
    void add(std::uint32_t pid, const char* path, const char* fileId, std::int64_t created = 100) {
        Proc p;
        p.info.pid = pid;
        p.info.creationFiletime = created;
        p.info.imagePath = path;
        p.fileId = fileId;
        procs[pid] = p;
    }
};

struct Fixture {
    FakeSystem* fake = nullptr;
    std::unique_ptr<ProcessWatcher> make(const char* name, const char* fileId) {
        auto sys = std::make_unique<FakeSystem>();
        fake = sys.get();
        return std::make_unique<ProcessWatcher>(WatchTarget{name, fileId}, std::move(sys));
    }
};

}  // namespace

TEST(ProcessWatcher, NoMatchWhenTargetNotRunning) {
    Fixture f;
    auto w = f.make("game.exe", "v:1");
    f.fake->add(10, "C:\\x\\other.exe", "v:9");
    EXPECT_EQ(w->scanOnce().outcome, ScanOutcome::NoMatch);
}

TEST(ProcessWatcher, BindsSingleVerifiedProcessAndPinsIdentity) {
    Fixture f;
    auto w = f.make("Game.EXE", "v:1");
    f.fake->add(10, "C:\\games\\game.exe", "v:1", 777);
    auto r = w->scanOnce();
    ASSERT_EQ(r.outcome, ScanOutcome::Bound);
    ASSERT_TRUE(r.bound);
    EXPECT_EQ(r.bound->identity.pid, 10u);
    EXPECT_EQ(r.bound->identity.creationFiletime, 777);
    EXPECT_EQ(r.bound->identity.imageFileId, "v:1");
    EXPECT_TRUE(r.bound->handle);
}

TEST(ProcessWatcher, SameNameDifferentFileIsReportedOnceAndNotBound) {
    Fixture f;
    auto w = f.make("game.exe", "v:1");
    f.fake->add(10, "D:\\copy\\game.exe", "v:2");
    auto first = w->scanOnce();
    EXPECT_EQ(first.outcome, ScanOutcome::NoMatch);
    ASSERT_EQ(first.events.size(), 1u);
    EXPECT_EQ(first.events[0].kind, "process_path_mismatch");
    EXPECT_TRUE(w->scanOnce().events.empty());   // each process is reported once
}

TEST(ProcessWatcher, TwoVerifiedProcessesAreAmbiguousAndNeverAutoPicked) {
    Fixture f;
    auto w = f.make("game.exe", "v:1");
    f.fake->add(10, "C:\\games\\game.exe", "v:1", 1);
    f.fake->add(11, "C:\\games\\game.exe", "v:1", 2);
    auto r = w->scanOnce();
    EXPECT_EQ(r.outcome, ScanOutcome::Ambiguous);
    EXPECT_FALSE(r.bound);
    EXPECT_EQ(r.candidates.size(), 2u);
    ASSERT_EQ(r.events.size(), 1u);
    EXPECT_EQ(r.events[0].kind, "ambiguous_process");
    EXPECT_EQ(f.fake->pins, 0);   // nothing was opened for pinning while ambiguous
}

TEST(ProcessWatcher, AttachByPidChoosesBetweenAmbiguousCandidates) {
    Fixture f;
    auto w = f.make("game.exe", "v:1");
    f.fake->add(10, "C:\\games\\game.exe", "v:1", 1);
    f.fake->add(11, "C:\\games\\game.exe", "v:1", 2);
    auto b = w->attach(11);
    ASSERT_TRUE(b);
    EXPECT_EQ(b.value().identity.pid, 11u);
}

TEST(ProcessWatcher, AttachRejectsWrongProgramAndUnknownPid) {
    Fixture f;
    auto w = f.make("game.exe", "v:1");
    f.fake->add(12, "C:\\other\\thing.exe", "v:5");
    auto wrong = w->attach(12);
    ASSERT_FALSE(wrong);
    EXPECT_EQ(wrong.error().code, ErrorCode::ValidationFailed);
    auto missing = w->attach(999);
    ASSERT_FALSE(missing);
    EXPECT_EQ(missing.error().code, ErrorCode::NotFound);
}

TEST(ProcessWatcher, DeniedImageIdentityIsReportedOnceWithoutRetryEvents) {
    Fixture f;
    auto w = f.make("game.exe", "v:1");
    f.fake->add(10, "C:\\games\\game.exe", "v:1");
    f.fake->procs[10].fileIdDenied = true;
    auto first = w->scanOnce();
    EXPECT_EQ(first.outcome, ScanOutcome::Denied);
    ASSERT_EQ(first.events.size(), 1u);
    EXPECT_EQ(first.events[0].kind, "process_access_denied");
    auto second = w->scanOnce();
    EXPECT_TRUE(second.events.empty());
}

TEST(ProcessWatcher, ExitedProcessIsNotACandidate) {
    Fixture f;
    auto w = f.make("game.exe", "v:1");
    f.fake->add(10, "C:\\games\\game.exe", "v:1");
    f.fake->procs[10].info.exited = true;
    EXPECT_EQ(w->scanOnce().outcome, ScanOutcome::NoMatch);
}

TEST(ProcessWatcher, ProcessVanishingBetweenScanAndPinIsNotBound) {
    Fixture f;
    auto w = f.make("game.exe", "v:1");
    f.fake->add(10, "C:\\games\\game.exe", "v:1");
    f.fake->procs[10].pinFails = true;
    EXPECT_EQ(w->scanOnce().outcome, ScanOutcome::NoMatch);
}

TEST(ProcessWatcher, SystemApiSeesOwnProcessWithMatchingImageIdentity) {
    wchar_t buf[MAX_PATH * 4];
    const DWORD n = GetModuleFileNameW(nullptr, buf, static_cast<DWORD>(std::size(buf)));
    ASSERT_GT(n, 0u);
    std::filesystem::path exe(std::wstring(buf, n));
    auto id = queryFileIdentity(exe);
    ASSERT_TRUE(id);
    ProcessWatcher w(WatchTarget{pathToUtf8(exe.filename()), id.value().idString()}, makeSystemProcessApi());
    // Own pid: attach must succeed and pin the real creation time.
    auto b = w.attach(GetCurrentProcessId());
    ASSERT_TRUE(b) << b.error().userMessage;
    EXPECT_EQ(b.value().identity.pid, GetCurrentProcessId());
    EXPECT_NE(b.value().identity.creationFiletime, 0);
    EXPECT_FALSE(processHasExited(b.value().handle.get()));
    // A wrong target identity is refused.
    ProcessWatcher wrong(WatchTarget{"x.exe", "0:0"}, makeSystemProcessApi());
    EXPECT_FALSE(wrong.attach(GetCurrentProcessId()));
}
