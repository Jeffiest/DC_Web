// E17-E21: the town ops of the Enhanced port (talk override and options, the Allies menu, ally rules, the clock areas,
// fishing). Each case exercises the op's validation and the state the game's hooks read.
#include <gtest/gtest.h>

#include <cstdio>
#include <memory>
#include <string>
#include <string_view>

#include "dialog/framework.hpp"
#include "editloop.hpp"
#include "fish.hpp"
#include "main.hpp"
#include "mainselect.hpp"
#include "moonmod/chronicle_adapter.hpp"
#include "moonmod/game_hooks.hpp"
#include "moonmod/runtime.hpp"
#include "savedata.hpp"

namespace dc::game {}
using namespace dc::game;

namespace dialog = dc::dialog;

namespace {

using moonmod::ApiCallStatus;
using moonmod::Json;

struct TownOpsFixture : ::testing::Test {
    moonmod::RuntimeConfig config;
    std::unique_ptr<CSaveData> save;
    CSaveData *previous_save = nullptr;
    VILLAGER_INFO villagers[16] = {};
    VILLAGER_INFO *previous_villagers = nullptr;
    s32 previous_mode = 0;
    int previous_map = 0;

    void SetUp() override {
        moonmod::ResetChronicleCharactersForTests();
        moonmod::SetChronicleTownWalkerForTests(0);
        previous_villagers = EdEventInfo.villagers;
        EdEventInfo.villagers = villagers;
        previous_save = SaveData;
        previous_mode = mode;
        previous_map = MapNo;
        save = std::make_unique<CSaveData>();
        save->Initialize();
        SaveData = save.get();
        moonmod::ConfigureChronicleApi(config);
        dialog::Shutdown();
        dialog::Init();
        dialog::SetTextMeasurer([](std::string_view text) { return 10.0f * static_cast<float>(text.size()); });
        dialog::SetLayoutConfig(dialog::LayoutConfig{});
        dialog::SetTokenContext(dialog::TokenContext{});
        dialog::SetInterceptAllNpcs(false);
        LanguageCode = 2;
    }
    void TearDown() override {
        moonmod::ResetChronicleCharactersForTests();
        moonmod::SetChronicleTownWalkerForTests(0);
        dialog::Shutdown();
        SaveData = previous_save;
        EdEventInfo.villagers = previous_villagers;
        mode = previous_mode;
        MapNo = previous_map;
    }
    moonmod::ApiCallResult Call(const char *mod, const char *path, Json request) {
        const moonmod::ApiOperationSpec *operation = moonmod::FindApiOperation(path);
        EXPECT_NE(operation, nullptr) << path;
        return config.api_handler(mod, *operation, Json::array({std::move(request)}));
    }
};

} // namespace

TEST_F(TownOpsFixture, EveryOpIsListedAndSupported) {
    for (const char *path : {"characters.villager_chat", "characters.talk_override", "characters.talk_option_add", "party.town_menu_rule_set",
                             "party.town_ally_rules_set", "world.clock_areas_set", "fishing.points_add", "fishing.weights_set",
                             "fishing.points_multiplier_set", "fishing.visible_set", "fishing.bite_distance_set",
                             "world.town_bgm_silent_end_set"}) {
        EXPECT_NE(moonmod::FindApiOperation(path), nullptr) << path;
        EXPECT_TRUE(std::ranges::any_of(config.api_capabilities, [path](const moonmod::ApiCapability &c) { return c.path == path && c.supported; }))
            << path;
    }
}

TEST_F(TownOpsFixture, TalkOverrideValidatesAndAppliesToTheTalkInProgress) {
    EXPECT_EQ(Call("a", "characters.talk_override", {{"area", 0}, {"npc", 12592}}).status, ApiCallStatus::InvalidArgument);
    EXPECT_EQ(Call("a", "characters.talk_override", {{"area", 100}, {"npc", 1}, {"text", "x"}}).status, ApiCallStatus::InvalidArgument);
    ASSERT_EQ(Call("a", "characters.talk_override", {{"area", 0}, {"npc", 12592}, {"text", "Hello, Xiao."}}).status, ApiCallStatus::Ok);
    // A second mod may not take the same resident.
    EXPECT_EQ(Call("b", "characters.talk_override", {{"area", 0}, {"npc", 12592}, {"text", "no"}}).status, ApiCallStatus::Failed);

    // Talking to p01a (12592 = "01") in Norune: the greeting about to be shown takes the words, then they are gone from the pending slot.
    std::string text;
    moonmod::ChronicleVillagerTalkStarted(0, 3, 1, "p01a");
    EXPECT_FALSE(moonmod::ChronicleTakeTalkOverride(text)); // not before the greeting
    moonmod::ChronicleVillagerTalkShown();
    ASSERT_TRUE(moonmod::ChronicleTakeTalkOverride(text));
    EXPECT_EQ(text, "Hello, Xiao.");
    EXPECT_FALSE(moonmod::ChronicleTakeTalkOverride(text));
    // The same words stay for the next talk (sticky); another resident has none.
    moonmod::ChronicleVillagerTalkStarted(0, 3, 1, "p01a");
    moonmod::ChronicleVillagerTalkShown();
    EXPECT_TRUE(moonmod::ChronicleTakeTalkOverride(text));
    moonmod::ChronicleVillagerTalkStarted(0, 4, 2, "p02a");
    moonmod::ChronicleVillagerTalkShown();
    EXPECT_FALSE(moonmod::ChronicleTakeTalkOverride(text));

    // once: gone after one talk; a model stem names the resident too; empty text clears.
    ASSERT_EQ(Call("a", "characters.talk_override", {{"area", 0}, {"npc", "p02a"}, {"text", "Once."}, {"once", true}}).status, ApiCallStatus::Ok);
    moonmod::ChronicleVillagerTalkStarted(0, 4, 2, "p02a");
    moonmod::ChronicleVillagerTalkShown();
    EXPECT_TRUE(moonmod::ChronicleTakeTalkOverride(text));
    moonmod::ChronicleVillagerTalkStarted(0, 4, 2, "p02a");
    moonmod::ChronicleVillagerTalkShown();
    EXPECT_FALSE(moonmod::ChronicleTakeTalkOverride(text));
    ASSERT_EQ(Call("a", "characters.talk_override", {{"area", 0}, {"npc", 12592}, {"text", ""}}).status, ApiCallStatus::Ok);
    moonmod::ChronicleVillagerTalkStarted(0, 3, 1, "p01a");
    moonmod::ChronicleVillagerTalkShown();
    EXPECT_FALSE(moonmod::ChronicleTakeTalkOverride(text));

    // Brownboo and Yellow Drops name a resident by the villager table entry.
    ASSERT_EQ(Call("a", "characters.talk_override", {{"area", 14}, {"npc", 5}, {"text", "Fish."}}).status, ApiCallStatus::Ok);
    moonmod::ChronicleVillagerTalkStarted(14, 2, 5, "p66a");
    moonmod::ChronicleVillagerTalkShown();
    EXPECT_TRUE(moonmod::ChronicleTakeTalkOverride(text));
}

TEST_F(TownOpsFixture, TalkOverrideIsReleasedWhenTheModUnloads) {
    ASSERT_EQ(Call("a", "characters.talk_override", {{"area", 0}, {"npc", 12592}, {"text", "x"}}).status, ApiCallStatus::Ok);
    config.api_owner_unloaded("a");
    std::string text;
    moonmod::ChronicleVillagerTalkStarted(0, 3, 1, "p01a");
    moonmod::ChronicleVillagerTalkShown();
    EXPECT_FALSE(moonmod::ChronicleTakeTalkOverride(text));
}

TEST_F(TownOpsFixture, TalkOptionsJoinAResidentsMenuAndHonourTheirSelectors) {
    EXPECT_EQ(Call("a", "characters.talk_option_add", {{"area", 0}}).status, ApiCallStatus::InvalidArgument);
    EXPECT_EQ(Call("a", "characters.talk_option_add", {{"area", 0}, {"label", "x"}, {"npcs", "p01a"}}).status, ApiCallStatus::InvalidArgument);
    ASSERT_EQ(Call("a", "characters.talk_option_add", {{"area", 0}, {"label", "Do you have any sidequests?"}, {"except_npcs", {12848}}}).status,
              ApiCallStatus::Ok);
    std::snprintf(EdEventInfo.villagers[1].name, sizeof EdEventInfo.villagers[1].name, "p01a");
    std::snprintf(EdEventInfo.villagers[2].name, sizeof EdEventInfo.villagers[2].name, "p02a"); // 12848: excluded
    dialog::NpcContext ctx;
    ctx.map_no = 0;
    ctx.npc_id = 1;
    ctx.host_plays_original = true;
    ASSERT_TRUE(dialog::TryInterceptOpen(ctx, {}));
    const dialog::ActiveView *view = dialog::GetActiveView();
    ASSERT_NE(view, nullptr);
    EXPECT_TRUE(std::ranges::any_of(view->choices, [](const dialog::ChoiceItem &c) { return c.fallback_label == "Do you have any sidequests?"; }));
    dialog::ForceCloseSession();
    ctx.npc_id = 2;
    EXPECT_FALSE(dialog::TryInterceptOpen(ctx, {}));
    ctx.npc_id = 1;
    ctx.map_no = 1; // another area has none
    EXPECT_FALSE(dialog::TryInterceptOpen(ctx, {}));
}

TEST_F(TownOpsFixture, TownMenuSwitchesTheWalkerForRecruitedAlliesOutsideBlockedMaps) {
    mode = GAME_MODE_EDIT;
    MapNo = 14; // Brownboo
    EXPECT_FALSE(moonmod::ChronicleTownMenuSelect(1)); // no rule: the game's error beep
    EXPECT_EQ(Call("a", "party.town_menu_rule_set", {{"allow", true}, {"block_areas", {4}}, {"reset_on_map_change", true}}).status, ApiCallStatus::Ok);
    EXPECT_EQ(Call("a", "party.town_menu_rule_set", {{"allow", true}, {"block_areas", {100}}}).status, ApiCallStatus::InvalidArgument);
    SaveData->GetDngStatus()->max_hp[1] = 60;
    SaveData->GetDngStatus()->max_hp[2] = 0; // not recruited
    EXPECT_TRUE(moonmod::ChronicleTownMenuSelect(1));
    EXPECT_FALSE(moonmod::ChronicleTownMenuSelect(2));
    MapNo = 4; // the factory
    EXPECT_FALSE(moonmod::ChronicleTownMenuSelect(1));
    // Taken back: the beep again.
    MapNo = 14;
    ASSERT_EQ(Call("a", "party.town_menu_rule_set", {{"allow", false}}).status, ApiCallStatus::Ok);
    EXPECT_FALSE(moonmod::ChronicleTownMenuSelect(1));
}

TEST_F(TownOpsFixture, AllyRulesApplyOnlyWhileAnAllyWalks) {
    mode = GAME_MODE_EDIT;
    MapNo = 3;
    EXPECT_EQ(Call("a", "party.town_ally_rules_set", {{"house_doors", "sideways"}}).status, ApiCallStatus::InvalidArgument);
    EXPECT_EQ(Call("a", "party.town_ally_rules_set", {{"xiao_fp_height", 0}}).status, ApiCallStatus::InvalidArgument);
    ASSERT_EQ(Call("a", "party.town_ally_rules_set",
                   {{"stairs", false}, {"event_points", false}, {"fishing", false}, {"house_doors", "complete_or_parts"},
                    {"xiao_fp_height", 5.0}, {"fade_events", false}, {"skip_event_init_maps", {11, 14}},
                    {"event_blocks", {{{"map", 3}, {"interior", "i04h01"}, {"program", 77}}, {{"map", 3}, {"program", 5}, {"flag", 12}, {"flag_value", false}}}}}).status,
              ApiCallStatus::Ok);
    // Toan walks: retail.
    EXPECT_TRUE(moonmod::ChronicleTownAllyAllows(moonmod::kTownAllyStairs));
    EXPECT_TRUE(moonmod::ChronicleTownAllyAllows(moonmod::kTownAllyEventPoints));
    EXPECT_FALSE(moonmod::ChronicleTownAllyDoorsLimited());
    EXPECT_FLOAT_EQ(moonmod::ChronicleTownEyeHeight(14.0f), 14.0f);
    EXPECT_FALSE(moonmod::ChronicleTownEventBlocked(77, "i04h01"));
    EXPECT_FALSE(moonmod::ChronicleTownAllySkipsEventInit(14));
    // Xiao walks.
    moonmod::SetChronicleTownWalkerForTests(1);
    EXPECT_FALSE(moonmod::ChronicleTownAllyAllows(moonmod::kTownAllyStairs));
    EXPECT_FALSE(moonmod::ChronicleTownAllyAllows(moonmod::kTownAllyEventPoints));
    EXPECT_FALSE(moonmod::ChronicleTownAllyAllows(moonmod::kTownAllyFadeEvents));
    EXPECT_TRUE(moonmod::ChronicleTownAllyDoorsLimited());
    EXPECT_FALSE(moonmod::ChronicleTownAllyDoorOpen(false, false));
    EXPECT_TRUE(moonmod::ChronicleTownAllyDoorOpen(false, true));
    EXPECT_TRUE(moonmod::ChronicleTownAllyDoorOpen(true, false));
    EXPECT_FLOAT_EQ(moonmod::ChronicleTownEyeHeight(14.0f), 5.0f);
    EXPECT_TRUE(moonmod::ChronicleTownAllySkipsEventInit(14));
    EXPECT_FALSE(moonmod::ChronicleTownAllySkipsEventInit(3));
    EXPECT_TRUE(moonmod::ChronicleTownEventBlocked(77, "i04h01"));
    EXPECT_FALSE(moonmod::ChronicleTownEventBlocked(77, "i04h02")); // another interior
    EXPECT_FALSE(moonmod::ChronicleTownEventBlocked(78, "i04h01"));
    // The conditional block: while story flag 12 is off.
    EXPECT_TRUE(moonmod::ChronicleTownEventBlocked(5, ""));
    SaveData->SetGameFlag(12, 1);
    EXPECT_FALSE(moonmod::ChronicleTownEventBlocked(5, ""));
    MapNo = 2;
    EXPECT_FALSE(moonmod::ChronicleTownEventBlocked(77, "i04h01")); // another map
    // Taken back with {}.
    ASSERT_EQ(Call("a", "party.town_ally_rules_set", Json::object()).status, ApiCallStatus::Ok);
    EXPECT_TRUE(moonmod::ChronicleTownAllyAllows(moonmod::kTownAllyStairs));
}

TEST_F(TownOpsFixture, ClockAreasAndTownMusic) {
    EXPECT_EQ(Call("a", "world.clock_areas_set", {{"areas", {100}}}).status, ApiCallStatus::InvalidArgument);
    EXPECT_EQ(Call("a", "world.clock_areas_set", {{"area", 23}}).status, ApiCallStatus::InvalidArgument);
    EXPECT_FALSE(moonmod::ChronicleClockRunsInArea(23));
    ASSERT_EQ(Call("a", "world.clock_areas_set", {{"areas", {23, 38, 40}}, {"fixed_lighting", true}, {"light_time", 6.0}, {"full_bgm", true}}).status,
              ApiCallStatus::Ok);
    EXPECT_TRUE(moonmod::ChronicleClockRunsInArea(23));
    EXPECT_TRUE(moonmod::ChronicleClockRunsInArea(40));
    EXPECT_FALSE(moonmod::ChronicleClockRunsInArea(0));
    MapNo = 38;
    EXPECT_FLOAT_EQ(moonmod::ChronicleClockLightTime(3.0f), 6.0f);
    EXPECT_TRUE(moonmod::ChronicleClockFullBgm(38));
    MapNo = 0;
    EXPECT_FLOAT_EQ(moonmod::ChronicleClockLightTime(3.0f), 3.0f);
    config.api_owner_unloaded("a");
    EXPECT_FALSE(moonmod::ChronicleClockRunsInArea(23));

    EXPECT_FLOAT_EQ(moonmod::ChronicleTownBgmSilentEnd(11.0f), 11.0f);
    EXPECT_EQ(Call("a", "world.town_bgm_silent_end_set", {{"hour", 2}}).status, ApiCallStatus::InvalidArgument);
    ASSERT_EQ(Call("a", "world.town_bgm_silent_end_set", {{"hour", 9.0}}).status, ApiCallStatus::Ok);
    EXPECT_FLOAT_EQ(moonmod::ChronicleTownBgmSilentEnd(11.0f), 9.0f);
    config.api_owner_unloaded("a");
    EXPECT_FLOAT_EQ(moonmod::ChronicleTownBgmSilentEnd(11.0f), 11.0f);
}

TEST_F(TownOpsFixture, FishingOps) {
    EXPECT_EQ(Call("a", "fishing.points_add", {{"amount", 10000}}).status, ApiCallStatus::InvalidArgument);
    const int before = SaveData->GetFishingPoint();
    const auto added = Call("a", "fishing.points_add", {{"amount", 70}});
    ASSERT_EQ(added.status, ApiCallStatus::Ok);
    EXPECT_EQ(added.value.at("points").get<int>(), before + 70);

    EXPECT_EQ(moonmod::ChronicleFishPoints(2, 40), 40);
    ASSERT_EQ(Call("a", "fishing.weights_set", {{"multiplier", 3}, {"except", {5, 17}}}).status, ApiCallStatus::Ok);
    EXPECT_EQ(moonmod::ChronicleFishPoints(2, 40), 120);
    EXPECT_EQ(moonmod::ChronicleFishPoints(5, 40), 40);
    EXPECT_EQ(moonmod::ChronicleFishPoints(17, 40), 40);
    EXPECT_EQ(Call("b", "fishing.points_multiplier_set", {{"multiplier", 2}}).status, ApiCallStatus::Failed); // taken
    ASSERT_EQ(Call("a", "fishing.points_multiplier_set", {{"multiplier", 1}}).status, ApiCallStatus::Ok);
    EXPECT_EQ(moonmod::ChronicleFishPoints(2, 40), 40);

    EXPECT_FALSE(moonmod::ChronicleFishVisible(19, 3));
    ASSERT_EQ(Call("a", "fishing.visible_set", {{"area", 19}, {"visible", true}}).status, ApiCallStatus::Ok);
    EXPECT_TRUE(moonmod::ChronicleFishVisible(19, 3));
    EXPECT_FALSE(moonmod::ChronicleFishVisible(0, 0));
    config.api_owner_unloaded("a");
    EXPECT_FALSE(moonmod::ChronicleFishVisible(19, 3));

    EXPECT_FLOAT_EQ(moonmod::ChronicleFishBiteDistance(1.0f), 1.0f);
    EXPECT_EQ(Call("a", "fishing.bite_distance_set", {{"distance", 100}}).status, ApiCallStatus::InvalidArgument);
    ASSERT_EQ(Call("a", "fishing.bite_distance_set", {{"distance", 2.0}}).status, ApiCallStatus::Ok);
    EXPECT_FLOAT_EQ(moonmod::ChronicleFishBiteDistance(1.0f), 2.0f);
    config.api_owner_unloaded("a");
    EXPECT_FLOAT_EQ(moonmod::ChronicleFishBiteDistance(1.0f), 1.0f);
}

// The typed town ops and game.constants_set are one storage (the constants): the last mod to write wins.
TEST_F(TownOpsFixture, TypedOpsShareTheConstantsStorage) {
    ASSERT_EQ(Call("a", "world.town_bgm_silent_end_set", {{"hour", 9.0}}).status, ApiCallStatus::Ok);
    EXPECT_FLOAT_EQ(moonmod::ChronicleTownBgmStartHour(11.0f), 9.0f);
    ASSERT_EQ(Call("b", "game.constants_set", {{"town_bgm_start_hour", 7.0}, {"fishing_bite_radius", 3.0}}).status, ApiCallStatus::Ok);
    EXPECT_FLOAT_EQ(moonmod::ChronicleTownBgmSilentEnd(11.0f), 7.0f);
    EXPECT_FLOAT_EQ(moonmod::ChronicleFishBiteDistance(1.0f), 3.0f);
    ASSERT_EQ(Call("a", "fishing.bite_distance_set", {{"distance", 2.0}}).status, ApiCallStatus::Ok);
    EXPECT_FLOAT_EQ(moonmod::ChronicleFishBiteRadius(1.0f), 3.0f); // b entered the constants after a: b wins while it holds one
    config.api_owner_unloaded("b");
    EXPECT_FLOAT_EQ(moonmod::ChronicleFishBiteRadius(1.0f), 2.0f); // a's typed op still stands
    ASSERT_EQ(Call("a", "party.town_ally_rules_set", {{"xiao_fp_height", 5.0}}).status, ApiCallStatus::Ok);
    EXPECT_FLOAT_EQ(moonmod::ChronicleXiaoFpHeight(14.0f), 5.0f);
    ASSERT_EQ(Call("a", "party.town_ally_rules_set", Json::object()).status, ApiCallStatus::Ok);
    EXPECT_FLOAT_EQ(moonmod::ChronicleXiaoFpHeight(14.0f), 14.0f);
    config.api_owner_unloaded("a");
    EXPECT_FLOAT_EQ(moonmod::ChronicleTownBgmStartHour(11.0f), 11.0f);
    EXPECT_FLOAT_EQ(moonmod::ChronicleFishBiteRadius(1.0f), 1.0f);
}

// The bite radius is the compare in BiteHook (PNACH 0x240364, taking the hook); EatFood (nibbling the bait) keeps 1.0.
TEST_F(TownOpsFixture, BiteRadiusIsInBiteHookNotEatFood) {
    auto fish = std::make_unique<CFish>();
    fish->food_radius = 1.0f;
    fish->food_kind = 0;
    for (float &affinity : fish->info.food_affinity) affinity = 100.0f; // the roll always passes
    fish->food_position[0] = 1.5f;
    fish->food_position[1] = fish->food_position[2] = 0.0f;
    float position[4] = {};
    fish->GetPosition(position);
    fish->food_position[0] = position[0] + 1.5f;
    fish->food_position[1] = position[1];
    fish->food_position[2] = position[2];
    EXPECT_EQ(fish->BiteHook(), 0);
    EXPECT_EQ(fish->EatFood(), 0);
    ASSERT_EQ(Call("a", "fishing.bite_distance_set", {{"distance", 2.0}}).status, ApiCallStatus::Ok);
    EXPECT_EQ(fish->BiteHook(), 1);
    EXPECT_EQ(fish->EatFood(), 0);
    config.api_owner_unloaded("a");
    EXPECT_EQ(fish->BiteHook(), 0);
}

TEST_F(TownOpsFixture, WorldGetHasANullAreaBeforeTheFirstDungeon) {
    mode = GAME_MODE_EDIT;
    MapNo = 0;
    SaveData->GetDngStatus()->cur_georama = -1; // a new game: no dungeon visited yet
    // world.get takes no arguments: an empty list.
    const moonmod::ApiOperationSpec *operation = moonmod::FindApiOperation("world.get");
    const auto result = config.api_handler("a", *operation, Json::array());
    ASSERT_EQ(result.status, ApiCallStatus::Ok) << result.message;
    EXPECT_TRUE(result.value.at("area_id").is_null());
    EXPECT_EQ(result.value.at("map_no").get<int>(), 0);
}
