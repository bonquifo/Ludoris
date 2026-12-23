// The Run-key value, against a throwaway key of this test's own; the real Run key is never touched.
#include "domain/uuid.h"
#include "platform/autostart.h"
#include "platform/uuid_gen.h"

#include <gtest/gtest.h>

#include <windows.h>

namespace {

using namespace ludoris;

struct TestKey {
    std::wstring path = L"Software\\LudorisTests\\" + [] {
        const std::string id = newId<SessionTag>().toString();
        return std::wstring(id.begin(), id.end());
    }();
    ~TestKey() {
        RegDeleteKeyW(HKEY_CURRENT_USER, path.c_str());
        RegDeleteKeyW(HKEY_CURRENT_USER, L"Software\\LudorisTests");   // only when empty
    }
};

TEST(Autostart, AddsAndRemovesOnlyItsOwnValue) {
    const TestKey key;
    const std::filesystem::path program = L"C:\\Program Folder\\ludoris.exe";
    EXPECT_FALSE(startsWithWindows(program, key.path.c_str()));
    ASSERT_TRUE(setStartWithWindows(true, program, key.path.c_str()).ok());
    EXPECT_TRUE(startsWithWindows(program, key.path.c_str()));
    wchar_t value[512]{};
    DWORD bytes = sizeof value;
    ASSERT_EQ(RegGetValueW(HKEY_CURRENT_USER, key.path.c_str(), L"Ludoris", RRF_RT_REG_SZ, nullptr, value, &bytes), ERROR_SUCCESS);
    EXPECT_STREQ(value, L"\"C:\\Program Folder\\ludoris.exe\" --background");
    EXPECT_FALSE(startsWithWindows(L"C:\\Elsewhere\\ludoris.exe", key.path.c_str()));
    ASSERT_TRUE(setStartWithWindows(false, program, key.path.c_str()).ok());
    EXPECT_FALSE(startsWithWindows(program, key.path.c_str()));
    EXPECT_TRUE(setStartWithWindows(false, program, key.path.c_str()).ok());   // already off
}

}  // namespace
