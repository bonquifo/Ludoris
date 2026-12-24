// The second start of the desktop app, against names of this test's own.
#include "domain/uuid.h"
#include "platform/single_instance.h"
#include "platform/uuid_gen.h"

#include <gtest/gtest.h>

#include <windows.h>

namespace {

using namespace ludoris;

std::wstring folder() {
    const std::string id = newId<SessionTag>().toString();
    return L"C:\\LudorisTests\\" + std::wstring(id.begin(), id.end());
}

TEST(SingleInstance, ALaterStartFindsTheFirstAndAsksItToShow) {
    const std::wstring data = folder();
    const auto first = SingleInstance::claim(data);
    ASSERT_TRUE(first.first());
    EXPECT_EQ(WaitForSingleObject(first.showRequested(), 0), static_cast<DWORD>(WAIT_TIMEOUT));

    const auto second = SingleInstance::claim(data);
    EXPECT_FALSE(second.first());
    second.askToShow();
    EXPECT_EQ(WaitForSingleObject(first.showRequested(), 1000), WAIT_OBJECT_0);
    EXPECT_EQ(WaitForSingleObject(first.showRequested(), 0), static_cast<DWORD>(WAIT_TIMEOUT)) << "one request, one signal";
}

TEST(SingleInstance, ALaterStartPassesOnThePathItWasGiven) {
    const std::wstring data = folder();
    const auto first = SingleInstance::claim(data);
    EXPECT_EQ(first.takeRequestedPath(), L"");

    const std::wstring path = L"C:\\Games\\Jeu d\x2019\x00e9t\x00e9\\game.exe";
    {
        const auto second = SingleInstance::claim(data);
        second.askToShow(path);
    }   // the later start has already ended when the first one reads
    EXPECT_EQ(WaitForSingleObject(first.showRequested(), 1000), WAIT_OBJECT_0);
    EXPECT_EQ(first.takeRequestedPath(), path);
    EXPECT_EQ(first.takeRequestedPath(), L"") << "a path is handed over once";
}

TEST(SingleInstance, AStartWithoutAPathLeavesAWaitingOneAlone) {
    const std::wstring data = folder();
    const auto first = SingleInstance::claim(data);
    SingleInstance::claim(data).askToShow(L"C:\\Games\\a.exe");
    SingleInstance::claim(data).askToShow();
    EXPECT_EQ(first.takeRequestedPath(), L"C:\\Games\\a.exe");
}

TEST(SingleInstance, AnotherDataFolderIsItsOwnInstance) {
    const auto one = SingleInstance::claim(folder());
    const auto other = SingleInstance::claim(folder());
    EXPECT_TRUE(one.first());
    EXPECT_TRUE(other.first());
}

}  // namespace
