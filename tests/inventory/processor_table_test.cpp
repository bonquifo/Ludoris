// The shipped processor table and the matching of a processor to its row. Rows written here are SYNTHETIC.
#include "inventory/processor_table.h"

#include <gtest/gtest.h>

namespace ludoris::inventory {
namespace {

const std::string kHead =
    "# generated: 2026-01-01\n"
    "vendor,model,family,codename,microarchitecture,launch,socket,cores,threads,p_cores,e_cores,ccds,base_ghz,boost_ghz,"
    "l2_mb,l3_mb,x3d,rated_power_w,turbo_power_w,max_temp_c,memory_type,memory_mts,memory_channels,pcie_gen,pcie_lanes,"
    "igpu,unlocked,source\n";
const std::string kRow = "AMD,Ryzen 9 9950X,Ryzen,Granite Ridge,Zen 5,Q3 2024,AM5,16,32,,,2,4.3,5.7,16,64,0,170,,,DDR5,5600,2,5,28,Radeon Graphics,1,Sheet\n";

CpuInfo cpu(const std::string& brand, const std::string& vendor, int family, int model) {
    CpuInfo c;
    c.brand = brand;
    c.vendor = vendor;
    c.family = family;
    c.model = model;
    return c;
}

TEST(ProcessorTable, TheShippedTableReadsWholeAndCoversBothVendors) {
    const auto table = loadProcessorTable(std::filesystem::path(LUDORIS_REPO_ROOT) / "data" / "processors.csv");
    ASSERT_EQ(table.problem, "");
    EXPECT_FALSE(table.generated.empty());
    EXPECT_GT(table.rows.size(), 3000u);
    for (const char* name : {"ryzen 9 9950x", "ryzen 7 7800x3d", "core i9-14900k", "core i5-6600k", "core ultra 9 285k",
                             "ryzen threadripper pro 7995wx", "xeon w9-3495x", "xeon e5-2690 v2", "core i7-920",
                             "core 2 quad q6600", "fx-8350", "core i9-7980xe", "core i9-10980xe"}) {
        CpuInfo c;
        c.brand = name;
        EXPECT_TRUE(matchProcessor(table, c).spec) << name;
    }
    // A row whose name the normaliser would change could never be matched.
    for (const auto& row : table.rows) {
        std::string name = row.model;
        for (auto& ch : name) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        EXPECT_EQ(processorModelName(row.model), name) << row.model;
    }
}

TEST(ProcessorTable, OnlyAJunctionLimitIsAMaximumTemperature) {
    const auto table = loadProcessorTable(std::filesystem::path(LUDORIS_REPO_ROOT) / "data" / "processors.csv");
    const auto limit = [&](const char* name) {
        CpuInfo c;
        c.brand = name;
        const auto match = matchProcessor(table, c);
        return match.spec ? match.spec->maxTempC : std::optional<int>(-1);
    };
    EXPECT_EQ(limit("ryzen 9 9950x"), 95);
    EXPECT_EQ(limit("core i9-14900k"), 100);
    EXPECT_FALSE(limit("core i7-4790k"));   // only a case temperature is published
}

TEST(ProcessorTable, BrandStringsOfEveryNamingStyleBecomeTheModelName) {
    const std::pair<const char*, const char*> cases[] = {
        {"AMD Ryzen 9 9950X 16-Core Processor            ", "ryzen 9 9950x"},
        {"AMD Ryzen 7 8700G w/ Radeon 780M Graphics", "ryzen 7 8700g"},
        {"AMD Ryzen 5 3400G with Radeon Vega Graphics", "ryzen 5 3400g"},
        {"AMD Ryzen Threadripper PRO 7995WX 96-Cores", "ryzen threadripper pro 7995wx"},
        {"13th Gen Intel(R) Core(TM) i9-13900K", "core i9-13900k"},
        {"Intel(R) Core(TM) i7-8700K CPU @ 3.70GHz", "core i7-8700k"},
        {"Intel(R) Core(TM) Ultra 9 285K", "core ultra 9 285k"},
        {"Intel(R) Xeon(R) W-2295 CPU @ 3.00GHz", "xeon w-2295"},
        {"Intel(R) Xeon(R) w9-3495X", "xeon w9-3495x"},
        {"Intel(R) Xeon(R) CPU E5-1650 0 @ 3.20GHz", "xeon e5-1650"},
        {"Intel(R) Xeon(R) CPU E5-2690 v2 @ 3.00GHz", "xeon e5-2690 v2"},
        {"Intel(R) Core(TM) i7 CPU         920  @ 2.67GHz", "core i7-920"},
        {"Intel(R) Core(TM)2 Quad CPU    Q6600  @ 2.40GHz", "core 2 quad q6600"},
        {"AMD FX(tm)-8350 Eight-Core Processor", "fx-8350"},
        {"AMD A10-7850K Radeon R7, 12 Compute Cores 4C+8G", "a10-7850k"},
        {"AMD A6-3650 APU with Radeon(tm) HD Graphics", "a6-3650"},
    };
    for (const auto& [brand, name] : cases) EXPECT_EQ(processorModelName(brand), name) << brand;
}

TEST(ProcessorTable, OnlyTheExactModelMatches) {
    const auto table = parseProcessorTable(kHead + kRow);
    ASSERT_EQ(table.problem, "");
    EXPECT_EQ(table.generated, "2026-01-01");
    const auto match = matchProcessor(table, cpu("AMD Ryzen 9 9950X 16-Core Processor", "AuthenticAMD", 0x1A, 0x44));
    ASSERT_TRUE(match.spec);
    EXPECT_EQ(match.spec->boostGhz, 5.7);
    EXPECT_EQ(match.spec->ratedPowerW, 170);
    EXPECT_FALSE(match.spec->turboPowerW);
    for (const char* near : {"AMD Ryzen 9 9950X3D 16-Core Processor", "AMD Ryzen 9 9950 16-Core Processor", "AMD Ryzen 9 9900X", ""}) {
        const auto none = matchProcessor(table, cpu(near, "AuthenticAMD", 0x1A, 0x44));
        EXPECT_FALSE(none.spec) << near;
        EXPECT_NE(none.reason, "");
    }
}

TEST(ProcessorTable, AnIdentificationNumberThatContradictsTheNameIsRefused) {
    const auto table = parseProcessorTable(kHead + kRow);
    const auto other = matchProcessor(table, cpu("AMD Ryzen 9 9950X 16-Core Processor", "AuthenticAMD", 0x19, 0x21));
    EXPECT_FALSE(other.spec);
    EXPECT_NE(other.reason.find("identification number"), std::string::npos);
    // A number the architecture table does not list contradicts nothing.
    EXPECT_TRUE(matchProcessor(table, cpu("AMD Ryzen 9 9950X 16-Core Processor", "AuthenticAMD", 0x1A, 0xF0)).spec);
}

TEST(ProcessorTable, SharedIdentificationNumbersAreAccepted) {
    const auto table = parseProcessorTable(
        kHead + "Intel,Core i5-13400,Core,Alder Lake,Alder Lake,Q1 2023,LGA 1700,10,16,6,4,,2.5,4.6,9.5,20,0,65,,,DDR5,4800,2,5,20,,0,Sheet\n");
    ASSERT_EQ(table.problem, "");
    EXPECT_TRUE(matchProcessor(table, cpu("13th Gen Intel(R) Core(TM) i5-13400", "GenuineIntel", 6, 0xBF)).spec);
}

TEST(ProcessorTable, OneBadRowRefusesTheWholeFile) {
    std::string slow = kRow;
    slow.replace(slow.find("4.3,5.7"), 7, "4.3,9.9");
    std::string short_ = "AMD,Ryzen 5 1,Ryzen\n";
    for (const auto& text : {kHead + kRow + slow, kHead + kRow + short_, kHead + kRow + kRow, std::string("a,b\n1,2\n"), kHead, std::string()}) {
        const auto table = parseProcessorTable(text);
        EXPECT_TRUE(table.rows.empty()) << text.substr(0, 40);
        EXPECT_NE(table.problem, "");
        EXPECT_FALSE(matchProcessor(table, cpu("AMD Ryzen 9 9950X", "AuthenticAMD", 0x1A, 0x44)).spec);
    }
    EXPECT_NE(loadProcessorTable("no-such-file.csv").problem.find("missing"), std::string::npos);
}

TEST(ProcessorTable, LinesEndingInCarriageReturnsReadTheSame) {
    std::string text = kHead + kRow;
    for (auto at = text.find('\n'); at != std::string::npos; at = text.find('\n', at + 2)) text.insert(at, "\r");
    EXPECT_EQ(parseProcessorTable(text).rows.size(), 1u);
}

}  // namespace
}  // namespace ludoris::inventory
