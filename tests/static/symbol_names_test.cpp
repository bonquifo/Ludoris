// The cache of function names by address. The names are SYNTHETIC.
#include "inspection/gamecode/symbol_names.h"
#include "support/temp_dir.h"

#include <gtest/gtest.h>

#include <fstream>

namespace {

using namespace ludoris::inspection::gamecode;

TEST(SymbolNames, WrittenNamesAreReadBackForTheAskedAddresses) {
    ludoris::testing::TempDir dir("symbol-names");
    writeFunctionNames(dir.path(), "100-200", {{16, "A.First"}, {32, "B.Second"}});
    const auto names = readFunctionNames(dir.path(), "100-200", {32, 48});
    ASSERT_EQ(names.size(), 1u);
    EXPECT_EQ(names.at(32), "B.Second");
    EXPECT_TRUE(readFunctionNames(dir.path(), "100-201", {32}).empty());
}

TEST(SymbolNames, AKeyThatIsNotSizeAndTimeIsIgnored) {
    ludoris::testing::TempDir dir("symbol-key");
    writeFunctionNames(dir.path(), "..\\outside", {{1, "x"}});
    EXPECT_TRUE(readFunctionNames(dir.path(), "..\\outside", {1}).empty());
    EXPECT_TRUE(codeFileKey(dir.path() / "missing.dll").empty());
}

}  // namespace
