// Anti-cheat and careful mode: the product list, what is seen at launch, the stored state and the plan. Services and
// processes are lists written here; the games are folders in a temporary directory with a copy of this test program.
#include "application/protection_policy.h"
#include "inspection/inspection_service.h"
#include "inspection/rules.h"
#include "platform/text.h"
#include "storage/profile_service.h"
#include "storage/repositories.h"
#include "support/temp_dir.h"

#include <gtest/gtest.h>

#include <windows.h>

#include <fstream>

namespace {

using namespace ludoris;
using namespace ludoris::application;
using ludoris::inspection::embeddedAntiCheatCatalog;

class Listings final : public SystemListings {
public:
    std::vector<ServiceEntry> serviceList;
    std::vector<ProcessEntry> processList;
    std::vector<ServiceEntry> services() const override { return serviceList; }
    std::vector<ProcessEntry> processes() const override { return processList; }
};

struct Env {
    ludoris::testing::TempDir dir{"protect"};
    std::unique_ptr<storage::Store> store;

    Env() {
        auto opened = storage::Store::open(dir.path() / "data");
        EXPECT_TRUE(opened);
        store = std::move(opened).value();
    }

    GameId game(const std::string& folder, const std::vector<std::string>& files = {}) {
        const auto root = dir.path() / folder;
        std::filesystem::create_directories(root);
        wchar_t buf[MAX_PATH * 4];
        const DWORD n = GetModuleFileNameW(nullptr, buf, static_cast<DWORD>(std::size(buf)));
        const auto exe = root / (folder + ".exe");
        std::filesystem::copy_file(std::filesystem::path(std::wstring(buf, n)), exe);
        for (const auto& file : files) {
            std::filesystem::create_directories((root / file).parent_path());
            std::ofstream(root / file) << "x";
        }
        storage::ProfileService profiles(*store);
        storage::AddGameRequest request;
        request.path = exe;
        request.consentToSavePath = true;
        const auto added = profiles.add(request);
        EXPECT_TRUE(added && added.value().profile);
        return added.value().profile->id;
    }

    void inspect(const GameId& id) {
        inspection::InspectionService inspector(*store);
        EXPECT_TRUE(inspector.inspect(id, {}));
    }
};

TEST(AntiCheatList, EveryFileRuleBelongsToAProductAndEveryProductRuleExists) {
    const auto& catalog = embeddedAntiCheatCatalog();
    ASSERT_GE(catalog.products.size(), 12u);
    EXPECT_EQ(inspection::embeddedRuleSet().rulesetVersion, catalog.minimumInspectionRuleset);
    std::size_t rules = 0;
    for (const auto& rule : inspection::embeddedRuleSet().rules) {
        if (rule.area != EvidenceArea::AntiCheat) continue;
        ++rules;
        EXPECT_NE(catalog.byRuleId(rule.ruleId), nullptr) << rule.ruleId;
    }
    std::size_t withRules = 0;
    for (const auto& product : catalog.products)
        if (!product.ruleId.empty()) ++withRules;
    EXPECT_EQ(rules, withRules);
}

TEST(AntiCheatList, MatchesServiceNamesOnly) {
    const auto found = inspection::antiCheatServices(embeddedAntiCheatCatalog(), {{L"easyanticheat_eos", false},
                                                                                  {L"vgk", true},
                                                                                  {L"EQU8_13", false},
                                                                                  {L"Spooler", true}});
    ASSERT_EQ(found.size(), 3u);
    EXPECT_EQ(found[0].productId, "eac");
    EXPECT_FALSE(found[0].running);
    EXPECT_EQ(found[1].productId, "vanguard");
    EXPECT_TRUE(found[1].running);
    EXPECT_EQ(found[2].productId, "equ8");
}

TEST(AntiCheatList, TheStarterCountsOnlyAsTheGamesParentAndOtherProgramsAsRunning) {
    const std::vector<ProcessEntry> processes = {{10, 4, L"start_protected_game.exe"},
                                                 {11, 10, L"game.exe"},
                                                 {12, 4, L"faceitclient.exe"},
                                                 {13, 4, L"notes.exe"}};
    const auto check = inspection::checkLaunch(embeddedAntiCheatCatalog(), processes, 11);
    EXPECT_EQ(check.starterProducts, std::vector<std::string>{"eac"});
    EXPECT_EQ(check.runningProducts, std::vector<std::string>{"faceit"});

    const auto other = inspection::checkLaunch(embeddedAntiCheatCatalog(), {{10, 4, L"start_protected_game.exe"}, {11, 4, L"game.exe"}}, 11);
    EXPECT_TRUE(other.starterProducts.empty());
}

TEST(Protection, ThePolicyTable) {
    GameProtection state;
    state.status = ProtectionStatus::NoneFound;
    auto plan = planProtection(state);
    EXPECT_FALSE(plan.careful);
    EXPECT_TRUE(plan.openThreads);
    EXPECT_TRUE(plan.readout);
    EXPECT_TRUE(plan.threadSkipReason.empty());

    // A system-wide client running: careful for this recording.
    plan = planProtection(state, {"faceit"});
    EXPECT_TRUE(plan.careful);
    EXPECT_FALSE(plan.openThreads);
    EXPECT_FALSE(plan.readout);
    EXPECT_NE(plan.reason.find("FACEIT Anti-Cheat is running"), std::string::npos);

    state.status = ProtectionStatus::Found;
    state.products = {{"eac", "Easy Anti-Cheat", true, false}};
    plan = planProtection(state);
    EXPECT_TRUE(plan.careful);
    EXPECT_FALSE(plan.openThreads);
    EXPECT_FALSE(plan.readout);
    EXPECT_EQ(protectionText(plan), "Careful mode: Easy Anti-Cheat found in the game folder. Off: thread details, in-game readout.");

    state.readoutAllowed = true;
    plan = planProtection(state);
    EXPECT_TRUE(plan.readout);
    EXPECT_FALSE(plan.openThreads) << "the choice covers the readout only";
    EXPECT_EQ(protectionText(plan), "Careful mode: Easy Anti-Cheat found in the game folder. Off: thread details.");

    state = {};
    state.unknownReason = "the game's files have not been checked for anti-cheat";
    plan = planProtection(state);
    EXPECT_TRUE(plan.careful);
    EXPECT_FALSE(plan.openThreads);
    EXPECT_FALSE(plan.readout);
}

TEST(Protection, UnknownUntilInspectedThenFoundOrNot) {
    Env env;
    const GameId plain = env.game("plain");
    const GameId guarded = env.game("guarded", {"EasyAntiCheat/settings.json", "start_protected_game.exe"});
    EXPECT_EQ(protectionState(*env.store, plain).status, ProtectionStatus::Unknown);
    EXPECT_FALSE(inspectionOutdated(*env.store, plain)) << "never inspected is not out of date";
    env.inspect(plain);
    env.inspect(guarded);
    EXPECT_EQ(protectionState(*env.store, plain).status, ProtectionStatus::NoneFound);
    const auto state = protectionState(*env.store, guarded);
    EXPECT_EQ(state.status, ProtectionStatus::Found);
    ASSERT_EQ(state.products.size(), 1u);
    EXPECT_EQ(state.products[0].id, "eac");
    EXPECT_TRUE(state.products[0].inGameFolder);
    auto g = env.store->lock();
    const auto rows = storage::protection::forGame(g.db(), guarded);
    ASSERT_TRUE(rows);
    ASSERT_EQ(rows.value().size(), 1u);
    EXPECT_EQ(rows.value()[0].source, "install_folder");
}

TEST(Protection, AnInspectionWithAShorterListDoesNotCountAsNoneFound) {
    Env env;
    const GameId game = env.game("older");
    env.inspect(game);
    {
        auto g = env.store->lock();
        ASSERT_TRUE(g.db().exec("UPDATE inspections SET capabilities_json = json_set(capabilities_json, '$.rulesetVersion', '1.1.0');"));
    }
    EXPECT_EQ(protectionState(*env.store, game).status, ProtectionStatus::Unknown);
    EXPECT_TRUE(inspectionOutdated(*env.store, game));
    EXPECT_EQ(refreshOutdatedInspections(*env.store), 1);
    EXPECT_EQ(protectionState(*env.store, game).status, ProtectionStatus::NoneFound);
    EXPECT_EQ(refreshOutdatedInspections(*env.store), 0);
}

TEST(Protection, AStarterAsTheParentIsRememberedForTheGameAndAClientOnlyForTheRecording) {
    Env env;
    const GameId game = env.game("launched");
    env.inspect(game);
    Listings listings;
    listings.processList = {{5, 1, L"faceitclient.exe"}, {20, 1, L"launched.exe"}};
    auto verdict = checkGameLaunch(*env.store, game, 20, listings);
    EXPECT_FALSE(verdict.threadSkipReason.empty());
    EXPECT_FALSE(verdict.readout);
    EXPECT_EQ(verdict.running, nlohmann::json::array({"FACEIT Anti-Cheat"}));
    EXPECT_EQ(protectionState(*env.store, game).status, ProtectionStatus::NoneFound);

    listings.processList = {{7, 1, L"launched_BE.exe"}, {20, 7, L"launched.exe"}};
    verdict = checkGameLaunch(*env.store, game, 20, listings);
    EXPECT_NE(verdict.threadSkipReason.find("started by BattlEye"), std::string::npos) << verdict.threadSkipReason;
    const auto state = protectionState(*env.store, game);
    EXPECT_EQ(state.status, ProtectionStatus::Found);
    ASSERT_EQ(state.products.size(), 1u);
    EXPECT_TRUE(state.products[0].startedGame);
    EXPECT_FALSE(state.products[0].inGameFolder);
}

}  // namespace
