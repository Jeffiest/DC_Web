#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <memory>

#include "dun/gameloop.hpp"
#include "main.hpp"
#include "monstorunit.hpp"
#include "moonmod/chronicle_adapter.hpp"
#include "battlemenu.hpp"
#include "dungeonmap.hpp"
#include "hitvalue.hpp"
#include "moonmod/combat_formula.hpp"
#include "moonmod/dungeonmap_layout.hpp"
#include "moonmod/game_hooks.hpp"
#include "savedata.hpp"
#include "shot_effect_pack.hpp"

namespace dc::game {}
using namespace dc::game;

TEST(MoonModCombatApi, AppliesBoundedRankedSkillDamageBonuses) {
    const moonmod::Json bonuses = moonmod::Json::array({{{"rank", 2}, {"per_rank", 0.1}}});
    EXPECT_FLOAT_EQ(moonmod::ApplyCombatDamageBonuses(10.0f, bonuses), 12.0f);
    EXPECT_FLOAT_EQ(moonmod::ApplyCombatDamageBonuses(0.0f, bonuses), 0.0f);
    EXPECT_FLOAT_EQ(moonmod::ApplyCombatDamageBonuses(10.0f, moonmod::Json::object()), 10.0f);
    EXPECT_FLOAT_EQ(moonmod::ApplyCombatDamageBonuses(
                        10.0f, moonmod::Json::array({{{"rank", 100}, {"per_rank", 0.5}}})), 10.0f);
}


TEST(MoonModCombatApi, RegistersAndOrdersOwnerScopedDamageFormulas) {
    moonmod::ResetChronicleCombatFormulasForTests();
    moonmod::RuntimeConfig config;
    moonmod::ConfigureChronicleApi(config);
    const moonmod::ApiOperationSpec *operation = moonmod::FindApiOperation("combat.register_formula");
    ASSERT_NE(operation, nullptr);
    EXPECT_TRUE(std::ranges::any_of(config.api_capabilities, [](const moonmod::ApiCapability &capability) {
        return capability.path == "combat.register_formula" && capability.supported;
    }));
    EXPECT_FLOAT_EQ(moonmod::ApplyChronicleCombatDamageFormula(10.0f), 10.0f);

    const std::string owner = "test.moonmod.formula-probe";
    const moonmod::Json definition = {{{"id", "double"}, {"operation", "multiply"}, {"value", 2.0}, {"priority", 10}}};
    const moonmod::ApiCallResult registered = config.api_handler(owner, *operation, definition);
    ASSERT_EQ(registered.status, moonmod::ApiCallStatus::Ok) << registered.message;
    EXPECT_FALSE(registered.value.at("idempotent").get<bool>());
    EXPECT_EQ(registered.value.at("id"), owner + ":double");
    EXPECT_FLOAT_EQ(moonmod::ApplyChronicleCombatDamageFormula(10.0f), 20.0f);

    const moonmod::ApiCallResult repeated = config.api_handler(owner, *operation, definition);
    ASSERT_EQ(repeated.status, moonmod::ApiCallStatus::Ok) << repeated.message;
    EXPECT_TRUE(repeated.value.at("idempotent").get<bool>());
    // the same id with a new definition replaces it (a mod updates its own formula), then back
    const moonmod::ApiCallResult replaced = config.api_handler(
        owner, *operation, moonmod::Json::array({{{"id", "double"}, {"operation", "add"}, {"value", 1}}}));
    ASSERT_EQ(replaced.status, moonmod::ApiCallStatus::Ok) << replaced.message;
    EXPECT_FALSE(replaced.value.at("idempotent").get<bool>());
    EXPECT_FLOAT_EQ(moonmod::ApplyChronicleCombatDamageFormula(10.0f), 11.0f);
    ASSERT_EQ(config.api_handler(owner, *operation, definition).status, moonmod::ApiCallStatus::Ok);
    EXPECT_FLOAT_EQ(moonmod::ApplyChronicleCombatDamageFormula(10.0f), 20.0f);
    EXPECT_EQ(config.api_handler(owner, *operation,
                                 moonmod::Json::array({{{"id", "bad"}, {"operation", "multiply"}, {"value", 101}}})).status,
              moonmod::ApiCallStatus::InvalidArgument);

    const std::string earlier_owner = "test.moonmod.formula-earlier";
    const moonmod::Json earlier_formula = {{{"id", "bonus"}, {"operation", "add"}, {"value", 3.0}, {"priority", 5}}};
    ASSERT_EQ(config.api_handler(earlier_owner, *operation, earlier_formula).status, moonmod::ApiCallStatus::Ok);
    EXPECT_FLOAT_EQ(moonmod::ApplyChronicleCombatDamageFormula(10.0f), 26.0f);

    config.api_owner_unloaded(owner);
    EXPECT_FLOAT_EQ(moonmod::ApplyChronicleCombatDamageFormula(10.0f), 13.0f);
    config.api_owner_unloaded(earlier_owner);
    EXPECT_FLOAT_EQ(moonmod::ApplyChronicleCombatDamageFormula(10.0f), 10.0f);
    EXPECT_FLOAT_EQ(moonmod::ApplyChronicleCombatDamageFormula(0.0f), 0.0f);

    const std::string alpha_owner = "test.moonmod.formula-alpha";
    const std::string zeta_owner = "test.moonmod.formula-zeta";
    const moonmod::Json zeta_add = {{{"id", "add"}, {"operation", "add"}, {"value", 1.0}, {"priority", 3}}};
    const moonmod::Json alpha_multiply = {{{"id", "multiply"}, {"operation", "multiply"}, {"value", 2.0}, {"priority", 3}}};
    ASSERT_EQ(config.api_handler(zeta_owner, *operation, zeta_add).status, moonmod::ApiCallStatus::Ok);
    ASSERT_EQ(config.api_handler(alpha_owner, *operation, alpha_multiply).status, moonmod::ApiCallStatus::Ok);
    EXPECT_FLOAT_EQ(moonmod::ApplyChronicleCombatDamageFormula(10.0f), 21.0f);
    config.api_owner_unloaded(alpha_owner);
    EXPECT_FLOAT_EQ(moonmod::ApplyChronicleCombatDamageFormula(10.0f), 11.0f);
    config.api_owner_unloaded(zeta_owner);
    EXPECT_FLOAT_EQ(moonmod::ApplyChronicleCombatDamageFormula(10.0f), 10.0f);
    moonmod::ResetChronicleCombatFormulasForTests();
}

TEST(MoonModCombatApi, ReadsLiveDungeonMonsterHealthStatusAndEmptyCombatState) {
    CMonstorUnit *previous_unit = NowMonstorUnit;
    CSaveData *previous_save = SaveData;
    const s32 previous_mode = mode;
    const s32 previous_dungeon = selectMapNo;
    struct Restore {
        CMonstorUnit *value;
        CSaveData *save;
        s32 game_mode;
        s32 dungeon;
        ~Restore() {
            NowMonstorUnit = value;
            SaveData = save;
            mode = game_mode;
            selectMapNo = dungeon;
        }
    } restore{previous_unit, previous_save, previous_mode, previous_dungeon};

    moonmod::RuntimeConfig config;
    moonmod::ConfigureChronicleApi(config);
    const moonmod::ApiOperationSpec *operation = moonmod::FindApiOperation("combat.get");
    ASSERT_NE(operation, nullptr);
    EXPECT_TRUE(std::ranges::any_of(config.api_capabilities, [](const moonmod::ApiCapability &capability) {
        return capability.path == "combat.get" && capability.supported;
    }));

    auto unit = std::make_unique<CMonstorUnit>();
    NowMonstorUnit = unit.get();
    SaveData = nullptr;
    mode = GAME_MODE_TITLE;
    const moonmod::ApiCallResult no_dungeon = config.api_handler("test.moonmod.combat-probe", *operation,
                                                                 moonmod::Json::array());
    EXPECT_EQ(no_dungeon.status, moonmod::ApiCallStatus::Failed);

    auto save = std::make_unique<CSaveData>();
    save->Initialize();
    SaveData = save.get();
    SaveData->GetDngStatus()->cur_georama = 0;
    selectMapNo = 0;
    mode = GAME_MODE_DUNGEON;

    unit->monster[0].state = 2;
    unit->monster[0].hp = 45;
    unit->monster[0].max_hp = 80;
    unit->monster[0].attachment_kind = 3;
    unit->monster[0].name_no = 17;
    unit->monster[0].poison_timer = 11;
    unit->monster[0].slow_timer = 0;
    unit->monster[0].stop_timer = 4;
    unit->monster[0].revealed = 1;
    unit->monster[1].state = 1;
    unit->monster[1].hp = 90;
    unit->monster[1].max_hp = 90;
    unit->monster[2].state = 2;
    unit->monster[2].hp = 0;
    unit->monster[2].max_hp = 30;
    NowMonstorUnit = unit.get();

    const moonmod::ApiCallResult current = config.api_handler("test.moonmod.combat-probe", *operation,
                                                              moonmod::Json::array());
    ASSERT_EQ(current.status, moonmod::ApiCallStatus::Ok) << current.message;
    EXPECT_TRUE(current.value.at("in_combat").get<bool>());
    ASSERT_EQ(current.value.at("enemy_count").get<int>(), 1);
    ASSERT_EQ(current.value.at("enemies").size(), 1u);
    EXPECT_EQ(current.value["enemies"][0].at("id"), "chronicle:monster-slot:0");
    EXPECT_EQ(current.value["enemies"][0].at("hp"), 45);
    EXPECT_EQ(current.value["enemies"][0].at("max_hp"), 80);
    EXPECT_EQ(current.value["enemies"][0].at("family"), 3);
    EXPECT_EQ(current.value["enemies"][0].at("poison_frames"), 11);
    EXPECT_EQ(current.value["enemies"][0].at("stun_frames"), 4);

    unit->monster[0].hp = 0;
    const moonmod::ApiCallResult cleared = config.api_handler("test.moonmod.combat-probe", *operation,
                                                             moonmod::Json::array());
    ASSERT_EQ(cleared.status, moonmod::ApiCallStatus::Ok) << cleared.message;
    EXPECT_FALSE(cleared.value.at("in_combat").get<bool>());
    EXPECT_EQ(cleared.value.at("enemy_count").get<int>(), 0);
    EXPECT_TRUE(cleared.value.at("enemies").empty());

    const moonmod::ApiCallResult invalid = config.api_handler(
        "test.moonmod.combat-probe", *operation, moonmod::Json::array({moonmod::Json::object()}));
    EXPECT_EQ(invalid.status, moonmod::ApiCallStatus::InvalidArgument);
}

TEST(MoonModCombatApi, AppliesGenerationCheckedDamageAndQueuesNativeHitOrDeathEvents) {
    CMonstorUnit *previous_unit = NowMonstorUnit;
    CSaveData *previous_save = SaveData;
    const s32 previous_mode = mode;
    const s32 previous_dungeon = selectMapNo;
    struct Restore {
        CMonstorUnit *unit;
        CSaveData *save;
        s32 game_mode;
        s32 dungeon;
        ~Restore() {
            NowMonstorUnit = unit;
            SaveData = save;
            mode = game_mode;
            selectMapNo = dungeon;
        }
    } restore{previous_unit, previous_save, previous_mode, previous_dungeon};

    moonmod::ResetChronicleCharactersForTests();
    moonmod::RuntimeConfig config;
    moonmod::ConfigureChronicleApi(config);
    const moonmod::ApiOperationSpec *damage_operation = moonmod::FindApiOperation("combat.damage");
    const moonmod::ApiOperationSpec *heal_operation = moonmod::FindApiOperation("combat.heal");
    const moonmod::ApiOperationSpec *combat_operation = moonmod::FindApiOperation("combat.get");
    ASSERT_NE(damage_operation, nullptr);
    ASSERT_NE(heal_operation, nullptr);
    ASSERT_NE(combat_operation, nullptr);
    EXPECT_TRUE(std::ranges::any_of(config.api_capabilities, [](const moonmod::ApiCapability &capability) {
        return (capability.path == "combat.damage" || capability.path == "combat.heal") && capability.supported;
    }));

    auto unit = std::make_unique<CMonstorUnit>();
    NowMonstorUnit = unit.get();
    moonmod::ChronicleMonstersCleared(unit.get());
    unit->monster[0].state = 2;
    unit->monster[0].hp = 40;
    unit->monster[0].max_hp = 60;
    unit->monster[0].invincible_timer = 0;
    unit->monster[0].revealed = -1;
    unit->alive_count = 1;
    moonmod::ChronicleMonsterActorCreated(unit.get(), 0);

    SaveData = nullptr;
    mode = GAME_MODE_TITLE;
    const moonmod::ApiCallResult no_dungeon = config.api_handler(
        "test.moonmod.combat-probe", *damage_operation,
        moonmod::Json::array({moonmod::Json{{"entity", "chronicle:monster:0:1"}, {"amount", 5}}}));
    EXPECT_EQ(no_dungeon.status, moonmod::ApiCallStatus::Failed);

    auto save = std::make_unique<CSaveData>();
    save->Initialize();
    SaveData = save.get();
    SaveData->GetDngStatus()->cur_georama = 0;
    selectMapNo = 0;
    SaveData->GetDngStatus()->cur_floor = 3;
    mode = GAME_MODE_DUNGEON;

    const moonmod::ApiCallResult combat = config.api_handler(
        "test.moonmod.combat-probe", *combat_operation, moonmod::Json::array());
    ASSERT_EQ(combat.status, moonmod::ApiCallStatus::Ok) << combat.message;
    const std::string handle = combat.value.at("enemies")[0].at("entity_id").get<std::string>();
    const moonmod::Json damage_args = {{"entity", handle}, {"amount", 15}};
    const moonmod::ApiCallResult hit = config.api_handler(
        "test.moonmod.combat-probe", *damage_operation, moonmod::Json::array({damage_args}));
    ASSERT_EQ(hit.status, moonmod::ApiCallStatus::Ok) << hit.message;
    EXPECT_EQ(hit.value.at("hp_before"), 40);
    EXPECT_EQ(hit.value.at("hp_after"), 25);
    EXPECT_EQ(hit.value.at("damage"), 15);
    EXPECT_FALSE(hit.value.at("blocked").get<bool>());
    EXPECT_FALSE(hit.value.at("death_queued").get<bool>());
    EXPECT_EQ(unit->monster[0].last_attacker, -1);
    unit->current_monster = 0;
    EXPECT_EQ(unit->CheckDmg(), MonsterDamageResult::Hit);

    unit->monster[0].invincible_timer = 20;
    const moonmod::ApiCallResult blocked = config.api_handler(
        "test.moonmod.combat-probe", *damage_operation,
        moonmod::Json::array({moonmod::Json{{"entity", handle}, {"amount", 5}}}));
    ASSERT_EQ(blocked.status, moonmod::ApiCallStatus::Ok) << blocked.message;
    EXPECT_TRUE(blocked.value.at("blocked").get<bool>());
    EXPECT_EQ(unit->monster[0].hp, 25);

    // entities.set_stats vulnerable: the script's invincibility (MUTEKI) no longer turns the blow away
    const moonmod::ApiOperationSpec *stats_operation = moonmod::FindApiOperation("entities.set_stats");
    ASSERT_NE(stats_operation, nullptr);
    EXPECT_FALSE(moonmod::ChronicleMonsterVulnerable(unit.get(), 0));
    EXPECT_EQ(config.api_handler("test.moonmod.combat-probe", *stats_operation,
                                 moonmod::Json::array({moonmod::Json{{"entity", handle}, {"vulnerable", 1}}})).status,
              moonmod::ApiCallStatus::InvalidArgument);
    const moonmod::ApiCallResult made_vulnerable = config.api_handler(
        "test.moonmod.combat-probe", *stats_operation,
        moonmod::Json::array({moonmod::Json{{"entity", handle}, {"vulnerable", true}}}));
    ASSERT_EQ(made_vulnerable.status, moonmod::ApiCallStatus::Ok) << made_vulnerable.message;
    EXPECT_TRUE(made_vulnerable.value.at("current").at("vulnerable").get<bool>());
    EXPECT_TRUE(moonmod::ChronicleMonsterVulnerable(unit.get(), 0));
    const moonmod::ApiCallResult landed = config.api_handler(
        "test.moonmod.combat-probe", *damage_operation,
        moonmod::Json::array({moonmod::Json{{"entity", handle}, {"amount", 5}}}));
    ASSERT_EQ(landed.status, moonmod::ApiCallStatus::Ok) << landed.message;
    EXPECT_FALSE(landed.value.at("blocked").get<bool>());
    EXPECT_EQ(unit->monster[0].hp, 20);
    unit->monster[0].hp = 25;
    unit->monster[0].invincible_timer = 0;

    const moonmod::ApiCallResult healed = config.api_handler(
        "test.moonmod.combat-probe", *heal_operation,
        moonmod::Json::array({moonmod::Json{{"entity", handle}, {"amount", 100}}}));
    ASSERT_EQ(healed.status, moonmod::ApiCallStatus::Ok) << healed.message;
    EXPECT_EQ(healed.value.at("hp_before"), 25);
    EXPECT_EQ(healed.value.at("hp_after"), 60);
    EXPECT_EQ(healed.value.at("restored"), 35);

    moonmod::ChronicleMonsterActorCreated(unit.get(), 0);
    EXPECT_FALSE(moonmod::ChronicleMonsterVulnerable(unit.get(), 0)); // a new actor in the slot starts without it
    unit->monster[0].hp = 6;
    unit->alive_count = 1;
    const moonmod::ApiCallResult refreshed = config.api_handler(
        "test.moonmod.combat-probe", *combat_operation, moonmod::Json::array());
    ASSERT_EQ(refreshed.status, moonmod::ApiCallStatus::Ok) << refreshed.message;
    const std::string fresh_handle = refreshed.value.at("enemies")[0].at("entity_id").get<std::string>();
    ASSERT_EQ(config.api_handler("test.moonmod.combat-probe", *stats_operation,
                                 moonmod::Json::array({moonmod::Json{{"entity", fresh_handle}, {"vulnerable", true}}})).status,
              moonmod::ApiCallStatus::Ok);
    const moonmod::ApiCallResult stale = config.api_handler(
        "test.moonmod.combat-probe", *damage_operation,
        moonmod::Json::array({moonmod::Json{{"entity", handle}, {"amount", 2}}}));
    EXPECT_EQ(stale.status, moonmod::ApiCallStatus::Failed);

    const moonmod::ApiCallResult killed = config.api_handler(
        "test.moonmod.combat-probe", *damage_operation,
        moonmod::Json::array({moonmod::Json{{"entity", fresh_handle}, {"amount", 12}}}));
    ASSERT_EQ(killed.status, moonmod::ApiCallStatus::Ok) << killed.message;
    EXPECT_EQ(killed.value.at("hp_after"), 0);
    EXPECT_TRUE(killed.value.at("death_queued").get<bool>());
    EXPECT_EQ(unit->monster[0].last_attacker, -1);
    EXPECT_EQ(moonmod::TakeChronicleMonsterDamageResult(unit.get(), 0), static_cast<int>(MonsterDamageResult::Killed));

    const moonmod::ApiCallResult malformed = config.api_handler(
        "test.moonmod.combat-probe", *damage_operation,
        moonmod::Json::array({moonmod::Json{{"entity", fresh_handle}, {"amount", 0}}}));
    EXPECT_EQ(malformed.status, moonmod::ApiCallStatus::InvalidArgument);
    const moonmod::ApiCallResult stale_heal = config.api_handler(
        "test.moonmod.combat-probe", *heal_operation,
        moonmod::Json::array({moonmod::Json{{"entity", handle}, {"amount", 5}}}));
    EXPECT_EQ(stale_heal.status, moonmod::ApiCallStatus::Failed);
    EXPECT_TRUE(moonmod::ChronicleMonsterVulnerable(unit.get(), 0));
    moonmod::ChronicleMonstersCleared(unit.get());
    // a floor change clears it, so no later monster in the slot inherits it
    EXPECT_FALSE(moonmod::ChronicleMonsterVulnerable(unit.get(), 0));
    moonmod::ResetChronicleCharactersForTests();
}

TEST(MoonModCombatApi, ChargedFilterMatchesOnlyHitsThatKnowTheyWereCharged) {
    moonmod::CombatDamageFormulaRegistry registry;
    const auto add = [&registry](moonmod::Json formula) { return registry.Register("test.charged", moonmod::Json::array({formula})); };
    ASSERT_EQ(add({{"id", "fury"}, {"operation", "multiply"}, {"value", 1.3}, {"charged", true}}).status, moonmod::ApiCallStatus::Ok);
    ASSERT_EQ(add({{"id", "plain"}, {"operation", "add"}, {"value", 1.0}, {"charged", false}}).status, moonmod::ApiCallStatus::Ok);
    EXPECT_EQ(add({{"id", "bad"}, {"operation", "multiply"}, {"value", 1.0}, {"charged", 1}}).status, moonmod::ApiCallStatus::InvalidArgument);
    EXPECT_FLOAT_EQ(registry.Apply(10.0f, -1, -1, 0, 5, 10, 0, 1), 13.0f); // charged: x1.3 only
    EXPECT_FLOAT_EQ(registry.Apply(10.0f, -1, -1, 0, 5, 10, 0, 0), 11.0f); // plain: +1 only
    EXPECT_FLOAT_EQ(registry.Apply(10.0f), 10.0f);                         // unknown: neither
    // re-registering the same definition is idempotent; changing the filter replaces it
    EXPECT_EQ(add({{"id", "fury"}, {"operation", "multiply"}, {"value", 1.3}, {"charged", true}}).value["idempotent"], true);
    EXPECT_EQ(add({{"id", "fury"}, {"operation", "multiply"}, {"value", 1.3}, {"charged", false}}).value["idempotent"], false);

    // Chronicle: no charged move yet, so a real hit is plain.
    moonmod::ResetChronicleChargedForTests();
    EXPECT_FALSE(moonmod::ChronicleHitIsCharged());
}

TEST(MoonModCombatApi, OrbDamageSetChangesOnlyRubysLiveOrbs) {
    moonmod::RuntimeConfig config;
    moonmod::ConfigureChronicleApi(config);
    const moonmod::ApiOperationSpec *op = moonmod::FindApiOperation("combat.orb_damage_set");
    ASSERT_NE(op, nullptr);
    const int previous_mode = mode;
    CSHOT_EFFECT *previous = NowMainEffect;
    auto effect = std::make_unique<CSHOT_EFFECT>();
    std::memset(static_cast<void *>(effect.get()), 0, sizeof(CSHOT_EFFECT));
    effect->slot_count = 8;
    effect->active[0] = 1; effect->user_id[0] = CHARA_RUBY; effect->damage[0] = 10;
    effect->active[1] = 1; effect->user_id[1] = CHARA_TOAN;  effect->damage[1] = 10;
    effect->active[2] = 0; effect->user_id[2] = CHARA_RUBY; effect->damage[2] = 10;
    NowMainEffect = effect.get();
    mode = GAME_MODE_DUNGEON;
    const auto call = [&](const moonmod::Json &request) {
        return config.api_handler("test.orbs", *op, moonmod::Json::array({request}));
    };
    EXPECT_EQ(call({{"damage", -1}}).status, moonmod::ApiCallStatus::InvalidArgument);
    EXPECT_EQ(call({{"damage", 65536}}).status, moonmod::ApiCallStatus::InvalidArgument);
    const moonmod::ApiCallResult set = call({{"damage", 777}});
    ASSERT_EQ(set.status, moonmod::ApiCallStatus::Ok) << set.message;
    EXPECT_EQ(set.value.at("orbs"), 1);
    EXPECT_EQ(effect->damage[0], 777);
    EXPECT_EQ(effect->damage[1], 10);
    EXPECT_EQ(effect->damage[2], 10);
    mode = previous_mode;
    NowMainEffect = previous;
}

TEST(MoonModCombatApi, QueryAllListsDormantMonstersAndSetStatsRefusesPerField) {
    CMonstorUnit *previous_unit = NowMonstorUnit;
    CSaveData *previous_save = SaveData;
    const s32 previous_mode = mode, previous_dungeon = selectMapNo;
    moonmod::ResetChronicleCharactersForTests();
    moonmod::RuntimeConfig config;
    moonmod::ConfigureChronicleApi(config);
    const moonmod::ApiOperationSpec *query = moonmod::FindApiOperation("entities.query");
    const moonmod::ApiOperationSpec *stats = moonmod::FindApiOperation("entities.set_stats");
    ASSERT_NE(query, nullptr);
    ASSERT_NE(stats, nullptr);
    auto unit = std::make_unique<CMonstorUnit>();
    NowMonstorUnit = unit.get();
    moonmod::ChronicleMonstersCleared(unit.get());
    unit->monster[0].state = 2; unit->monster[0].hp = 40; unit->monster[0].max_hp = 40; unit->monster[0].revealed = -1;
    unit->monster[1].state = 1; unit->monster[1].hp = 30; unit->monster[1].max_hp = 30; // dormant
    unit->alive_count = 2;
    moonmod::ChronicleMonsterActorCreated(unit.get(), 0);
    moonmod::ChronicleMonsterActorCreated(unit.get(), 1);
    auto save = std::make_unique<CSaveData>();
    save->Initialize();
    SaveData = save.get();
    SaveData->GetDngStatus()->cur_georama = 0;
    selectMapNo = 0;
    SaveData->GetDngStatus()->cur_floor = 3;
    mode = GAME_MODE_DUNGEON;
    const auto run = [&](const moonmod::ApiOperationSpec &op, const moonmod::Json &request) {
        return config.api_handler("test.query-all", op, moonmod::Json::array({request}));
    };
    const moonmod::ApiCallResult awake = run(*query, moonmod::Json::object());
    ASSERT_EQ(awake.status, moonmod::ApiCallStatus::Ok) << awake.message;
    EXPECT_EQ(awake.value.at("entities").size(), 1u);
    const moonmod::ApiCallResult all = run(*query, {{"all", true}});
    ASSERT_EQ(all.status, moonmod::ApiCallStatus::Ok) << all.message;
    ASSERT_EQ(all.value.at("entities").size(), 2u);
    EXPECT_EQ(all.value.at("entities")[0].at("state"), 2);
    EXPECT_EQ(all.value.at("entities")[1].at("state"), 1);
    EXPECT_TRUE(all.value.at("entities")[1].contains("player_distance"));
    // the raw anger word is accepted; a bad field is refused alone and the good one still lands
    const std::string handle = all.value.at("entities")[1].at("entity_id").get<std::string>();
    const moonmod::ApiCallResult set = run(*stats, {{"entity", handle}, {"anger_frames", 5177344}, {"item_resist", 500}, {"gold_drop_chance", 40}});
    ASSERT_EQ(set.status, moonmod::ApiCallStatus::Ok) << set.message;
    EXPECT_EQ(unit->monster[1].anger_timer, 5177344);
    EXPECT_EQ(unit->monster[1].money_chance, 40);
    EXPECT_TRUE(set.value.at("refused").contains("item_resist"));
    mode = previous_mode; selectMapNo = previous_dungeon; SaveData = previous_save; NowMonstorUnit = previous_unit;
}

namespace {
struct CombatWorldFixture {
    CMonstorUnit *previous_unit = NowMonstorUnit;
    CSaveData *previous_save = SaveData;
    CHitValue *previous_hit = NowHitValue;
    dc::game::CDungeonMap *previous_map = NowDngMap;
    s32 previous_mode = mode, previous_dungeon = selectMapNo, previous_task = gameTask, previous_menu = BattleMenuFlag;
    s32 previous_event = BtEventMode;
    int previous_play = BtGameModeFlag;
    int previous_zone_count = DngZoneFloorCount, previous_zone_seed = DngZoneFloorSeed, previous_gates = DngZoneGateCount;
    DNG_ZONE_GATE previous_gate0 = DngZoneGateTable[0];
    std::unique_ptr<CMonstorUnit> unit = std::make_unique<CMonstorUnit>();
    std::unique_ptr<CSaveData> save = std::make_unique<CSaveData>();
    CombatWorldFixture() {
        moonmod::ResetChronicleCharactersForTests();
        NowMonstorUnit = unit.get();
        moonmod::ChronicleMonstersCleared(unit.get());
        save->Initialize();
        SaveData = save.get();
        SaveData->GetDngStatus()->cur_georama = 0;
        selectMapNo = 0;
        mode = GAME_MODE_DUNGEON;
    }
    ~CombatWorldFixture() {
        NowMonstorUnit = previous_unit; SaveData = previous_save; NowHitValue = previous_hit; NowDngMap = previous_map;
        mode = previous_mode; selectMapNo = previous_dungeon; gameTask = previous_task; BattleMenuFlag = previous_menu;
        BtEventMode = previous_event; BtGameModeFlag = previous_play;
        DngZoneFloorCount = previous_zone_count; DngZoneFloorSeed = previous_zone_seed; DngZoneGateCount = previous_gates;
        DngZoneGateTable[0] = previous_gate0;
    }
    void Live(int slot, int hp) {
        unit->monster[slot].state = 2; unit->monster[slot].hp = hp; unit->monster[slot].max_hp = hp; unit->monster[slot].revealed = -1;
        unit->alive_count = std::max(unit->alive_count, slot + 1);
        moonmod::ChronicleMonsterActorCreated(unit.get(), slot);
    }
    std::string Handle(moonmod::RuntimeConfig &config, int index) {
        const moonmod::ApiOperationSpec *query = moonmod::FindApiOperation("entities.query");
        const moonmod::ApiCallResult all = config.api_handler("test.fx", *query, moonmod::Json::array({{{"all", true}}}));
        return all.value.at("entities").at(index).at("entity_id").get<std::string>();
    }
};
} // namespace

TEST(MoonModCombatApi, WorldGetReportsMonstersLeftPausedAndMenuOpen) {
    CombatWorldFixture fx;
    moonmod::RuntimeConfig config;
    moonmod::ConfigureChronicleApi(config);
    const moonmod::ApiOperationSpec *world = moonmod::FindApiOperation("world.get");
    ASSERT_NE(world, nullptr);
    NowDngMap = &MainDungeonMap;
    fx.Live(0, 40);
    fx.Live(1, 40);
    const auto get = [&]() { return config.api_handler("test.world", *world, moonmod::Json::array()); };
    BattleMenuFlag = 0; BtEventMode = 0; BtGameModeFlag = BT_GAME_MODE_PLAY;
    gameTask = GAME_TASK_PLAY;
    moonmod::ApiCallResult r = get();
    ASSERT_EQ(r.status, moonmod::ApiCallStatus::Ok) << r.message;
    EXPECT_EQ(r.value.at("monsters_left"), fx.unit->GetMonstorNum());
    EXPECT_FALSE(r.value.at("paused").get<bool>());
    EXPECT_FALSE(r.value.at("menu_open").get<bool>());
    EXPECT_TRUE(r.value.at("hud_visible").get<bool>());
    gameTask = GAME_TASK_PAUSE;
    r = get();
    EXPECT_TRUE(r.value.at("paused").get<bool>());
    EXPECT_FALSE(r.value.at("hud_visible").get<bool>());
    gameTask = GAME_TASK_PLAY;
    BattleMenuFlag = 1;
    r = get();
    EXPECT_FALSE(r.value.at("paused").get<bool>());
    EXPECT_TRUE(r.value.at("menu_open").get<bool>());
    EXPECT_FALSE(r.value.at("hud_visible").get<bool>());
    BattleMenuFlag = 0;
    gameTask = GAME_TASK_MENU_OPEN;
    EXPECT_TRUE(get().value.at("menu_open").get<bool>());
}

TEST(MoonModCombatApi, DamageNumberShowsOverALiveEnemyAndRefusesBadCalls) {
    CombatWorldFixture fx;
    moonmod::RuntimeConfig config;
    moonmod::ConfigureChronicleApi(config);
    const moonmod::ApiOperationSpec *op = moonmod::FindApiOperation("effects.damage_number");
    ASSERT_NE(op, nullptr);
    fx.Live(0, 40);
    const std::string handle = fx.Handle(config, 0);
    const auto run = [&](const moonmod::Json &request) { return config.api_handler("test.dn", *op, moonmod::Json::array({request})); };
    EXPECT_EQ(run({{"entity", handle}}).status, moonmod::ApiCallStatus::InvalidArgument);
    EXPECT_EQ(run({{"entity", handle}, {"amount", 100000}}).status, moonmod::ApiCallStatus::InvalidArgument);
    EXPECT_EQ(run({{"entity", handle}, {"amount", -1}}).status, moonmod::ApiCallStatus::InvalidArgument);
    NowHitValue = nullptr;
    EXPECT_EQ(run({{"entity", handle}, {"amount", 5}}).status, moonmod::ApiCallStatus::Failed); // none loaded
    std::array<CHitValue, 32> numbers{};
    NowHitValue = numbers.data();
    EXPECT_EQ(run({{"entity", "bogus"}, {"amount", 5}}).status, moonmod::ApiCallStatus::Failed);
    const moonmod::ApiCallResult shown = run({{"entity", handle}, {"amount", 123}});
    ASSERT_EQ(shown.status, moonmod::ApiCallStatus::Ok) << shown.message;
    EXPECT_EQ(shown.value.at("amount"), 123);
    EXPECT_NE(numbers[0].active, 0);
    EXPECT_EQ(numbers[0].kind, HIT_VALUE_MONSTER);
    const moonmod::ApiCallResult zero = run({{"entity", handle}, {"amount", 0}});
    ASSERT_EQ(zero.status, moonmod::ApiCallStatus::Ok) << zero.message;
    EXPECT_EQ(numbers[1].kind, HIT_VALUE_ZERO);
    fx.unit->monster[0].hp = 0; // dead: refused
    EXPECT_EQ(run({{"entity", handle}, {"amount", 5}}).status, moonmod::ApiCallStatus::Failed);
}

TEST(MoonModCombatApi, SetStatsRefusesToMoveAGateKeyOntoAnEnemyThatAlreadyHoldsOne) {
    CombatWorldFixture fx;
    moonmod::RuntimeConfig config;
    moonmod::ConfigureChronicleApi(config);
    const moonmod::ApiOperationSpec *stats = moonmod::FindApiOperation("entities.set_stats");
    ASSERT_NE(stats, nullptr);
    fx.Live(0, 40);
    fx.Live(1, 40);
    fx.Live(2, 40);
    NowDngMap = &MainDungeonMap;
    DngZoneFloorCount = 2;
    DngZoneFloorSeed = NowDngMap->map_seed;
    DngZoneGateCount = 1;
    DngZoneGateTable[0].key_item = ITEM_BONE_KEY;
    DngZoneGateTable[0].zone = 1;
    DngZoneGateTable[0].locked = 1;
    fx.unit->monster[0].drop_item = ITEM_BONE_KEY;   // the key carrier (the champion)
    fx.unit->monster[1].drop_item = ITEM_BONE_KEY;   // already holds a gate key
    fx.unit->monster[2].drop_item = -1;
    const auto run = [&](int slot, int item) {
        return config.api_handler("test.key", *stats, moonmod::Json::array({{{"entity", fx.Handle(config, slot)}, {"drop_item", item}}}));
    };
    const moonmod::ApiCallResult refused = run(1, ITEM_BONE_KEY + 0);
    EXPECT_EQ(refused.status, moonmod::ApiCallStatus::Ok); // same item already there: no move
    fx.unit->monster[1].drop_item = ITEM_BONE_KEY;
    // a different key onto the holder
    DngZoneGateCount = 2;
    DngZoneGateTable[1] = DngZoneGateTable[0];
    DngZoneGateTable[1].key_item = ITEM_STONE_KEY;
    const moonmod::ApiCallResult blocked = run(1, ITEM_STONE_KEY);
    EXPECT_EQ(blocked.status, moonmod::ApiCallStatus::Failed);
    EXPECT_NE(blocked.message.find("key move refused"), std::string::npos) << blocked.message;
    EXPECT_EQ(fx.unit->monster[1].drop_item, ITEM_BONE_KEY); // nothing changed
    // onto a free enemy it lands
    const moonmod::ApiCallResult moved = run(2, ITEM_BONE_KEY);
    ASSERT_EQ(moved.status, moonmod::ApiCallStatus::Ok) << moved.message;
    EXPECT_EQ(fx.unit->monster[2].drop_item, ITEM_BONE_KEY);
    DngZoneGateCount = 0;
}
