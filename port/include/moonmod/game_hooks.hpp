#pragma once

#include <optional>
#include <string>

/**
 * @file
 * The MoonFactory hooks the game's units call (port/src/game), defined by the adapter and its helpers in
 * port/src/moonmod. They live in the global moonmod namespace with the rest of MoonFactory.
 */

namespace dc::game {
class CCharacter;
class CDungeonMap;
class CMonstorUnit;
} // namespace dc::game

namespace moonmod {

using dc::game::CCharacter;
using dc::game::CDungeonMap;
using dc::game::CMonstorUnit;

// The player (player.tuning_set).
float ChroniclePlayerThirstDrainScale();
float ChroniclePlayerGaugeRefillScale();
float ChroniclePlayerDurabilityWearScale();
bool  ChroniclePlayerMonsterReveal();
bool  ChroniclePlayerMapReveal();
bool  ChroniclePlayerMapHidden();
bool  ChroniclePlayerMapWindow();
void  ChronicleChargedActionTick();
void  ChronicleShortcutDoorsTick();
void  ChronicleZoneGatesTick();
// While a floor's opening script runs: true once it has built the floor and a mod's arrival (dungeons.enter_floor /
// set_arrival with teleport) is to skip the rest of it (the stairs walk-in); the player is already where they arrive.
bool  ChronicleArrivalTeleport();
void  ChronicleWardenRoomTick();
// A weapon a mod styled (weapons.style_set): its name and colour for the menus, and its swing trail's glow.
// False when the weapon in that slot has no style (or a different weapon took the slot).
bool  ChronicleWeaponStyle(int chara, int slot, int item_no, const char **name, unsigned char rgb[3], unsigned char glow[3],
                           bool *has_glow);
// The card a mod gave a styled weapon (weapons.style_set badge/details): line n of the badge (part 0) or of the
// details (part 1), with its colour and size. False past the last line, or when the weapon has no card.
bool  ChronicleWeaponCardLine(int chara, int slot, int item_no, int part, int n, const char **text, unsigned char rgb[3],
                              float *scale);
// Mod moves (player.moves_set): the attack button starting one from a run, Toan's charge let go into one, and the
// move playing in the native action's place. Each returns true when a mod move took over.
// The active character's model was (re)loaded in a dungeon (LoadChara2): mod motions are appended to it.
void  ChroniclePlayerModelLoaded(int chara);
// A chest is about to load the character's chest-opening motions as a second set (numbered right after the native
// ones, where the mod motions sit): the mod motions come off until the chest is done.
void  ChroniclePlayerMotionsSuspend();
bool  ChroniclePlayerMoveOnAttack();
// player.tuning_set chain_cancel: attack pressed in the recovery of one of the mod's attack moves (a heavy, a
// finisher), its last blow chain_cancel steps past, ends the move so the native swing starts on this press. True
// when it did.
bool  ChroniclePlayerChainToAttack();
// L2 pressed this frame: a mod dodge move (trigger dodge or dodge_back) starts in place of the tuning dodge.
bool  ChroniclePlayerMoveOnDodge(bool pressed);
// R2 pressed this frame: a combo_finisher (after enough combo blows) or the heavy attack, if a mod set one.
bool  ChroniclePlayerMoveOnR2(bool pressed);
void  ChroniclePlayerSwingBlow(); // a native swing laid its hit (evades can cancel the recovery after it)
bool  ChroniclePlayerMoveOnChargeRelease(float held_seconds);
bool  ChroniclePlayerMovePlay();
// Enemy tints (entities.tint) held on for their frames; called once a dungeon frame.
void  ChronicleMonsterTintTick();
float ChroniclePlayerStatusDuration();
int   ChroniclePlayerStatusImmune();
float ChroniclePlayerSwapDelay();
float ChroniclePlayerDodgePower();
int   ChroniclePlayerDodgeInvincibleFrames();
int   ChroniclePlayerDodgeGauge();
bool  ChroniclePlayerDodgeHop();
// Whether the character playing now has a dodge move of a mod's (player.moves_set dodge, dodge_back). The
// tuning's dodge_power shove is for the characters without one, so a refused roll (an empty gauge) stays refused.
bool  ChroniclePlayerHasDodgeMove();
float ChroniclePlayerDodgeRun(); // player.tuning_set dodge_run: gauge a second a run drains (0 = no run)
bool  ChroniclePlayerLightness(); // player.tuning_set lightness: Speed sets the swing cost, not the refill
float ChroniclePlayerStamina(int chara); // player.tuning_set stamina: chara's refill in gauge a second (0 = the game's)
// What lightness makes the active weapon's swings cost, as a scale of the game's cost (1 without it).
float ChroniclePlayerSwingCostScale();
// A hit on the player (BtCheckDamageProc): the guard's rules (player.guard_rules_set) and the gauge's
// (player.gauge_rules_set) decide what it does, and game.player.hit is queued. With neither set, it is the game's.
struct ChroniclePlayerHit {
    int   kind = 0;         // 2 light, 3 heavy, 4 trap
    int   damage = 0;       // after the player's defence
    bool  guarding = false; // action_on 6
    bool  held = false;     // action 9
    float angle = 0.0f;     // degrees from the player's facing to the attacker
    float gauge = 100.0f;   // the action gauge before the hit
    int   monster = -1;     // the attacker's slot, or -1
};
struct ChroniclePlayerHitResult {
    bool  blocked = false;
    bool  parried = false;
    bool  broke = false;
    bool  poised = false;   // it landed, but the worn gear's poise took it: no stagger (gear.hpp, PoiseTakes)
    int   damage = 0;       // what gets through
    float gauge = 100.0f;   // the action gauge after the hit
};
ChroniclePlayerHitResult ChroniclePlayerHitResolve(const ChroniclePlayerHit &hit);
// After a landed hit set its recoil: recoil_scale, invincible_bonus_frames (player.tuning_set), a guard break's recoil.
void  ChroniclePlayerHitRecoil(bool broke);
// Hit feel (combat.feel_set): a blow of the player's landed on a monster (heavy: a heavy hit, or charged), the player
// was hurt (heavy: knocked back), or a critical began. Each starts the hit-stop, camera shake and rumble set for it.
void  ChronicleFeelPlayerHit(bool heavy);
void  ChronicleFeelPlayerHurt(bool heavy);
void  ChronicleFeelCritical();
// True while a hit-stop holds the dungeon still this frame (it is drawn, not stepped); counts the frame off.
bool  ChronicleHitStopHold();
// player.tuning_set input_buffer: a press refused now is kept `window` steps and tried again each step until a move
// takes it. Window 0 is the game's own (the press is tried on its frame only).
struct ChroniclePressBuffer {
    int  left = 0;
    bool Wanted(bool pressed, int window) {
        if (pressed) left = window + 1;
        if (left <= 0) return false;
        --left;
        return true;
    }
    void Taken() { left = 0; }
};
bool  ChroniclePlayerGuardWithoutLock(); // player.guard_rules_set without_lock: R1 guards with no lock-on target
// Once a dungeon tick, before the refill: counts the frames the guard has been up, and says whether the refill may
// run (gauge_rules_set refill_delay); ChroniclePlayerGaugeSeen takes the gauge after it.
bool  ChroniclePlayerGaugeTick();
void  ChroniclePlayerGaugeSeen();
// The attack button with no action running (idle) or during one: false when gauge_rules_set min_to_swing refuses the
// first swing; Started charges first_swing_cost once a native first swing has begun.
bool  ChroniclePlayerSwingAllowed(bool idle);
void  ChroniclePlayerSwingStarted(bool idle);
int   ChroniclePlayerExtraShots();
bool  ChroniclePlayerShotsPierce();
// player.tuning_set item_heal_lock: an HP-healing item (the item menu's, a quick slot's) is refused while a live,
// revealed enemy is within that distance of the active character. A mod's own items.use is not.
bool  ChronicleHealItemLocked();
// player.tuning_set lock_flick, lock_sight (read by the dungeon loop's lock-on, MoonModLockOnExtras) and soft_lock:
// ChronicleSoftLockTurn turns the player, not locked on, to the nearest enemy ahead as a native swing starts.
// combat.status_add haste: a hasted monster's scripted motions and moves play this much faster (1 when not hasted).
float ChronicleMonsterSpeedScale(int slot);
// The attack button pressed in a dungeon: an illusory wall (dungeons.set_shortcuts illusory) in front of the player,
// within reach, opens.
void  ChronicleWallStruck();
bool  ChronicleLockFlick();
bool  ChronicleLockSight();
// player.tuning_set lock_camera: the lock-on camera keeps the target framed beyond the player (the game lets it
// wander up to 90 degrees off before turning), close up as well as far.
bool  ChronicleLockCamera();
void  ChronicleSoftLockTurn();
// A mod move's shots (player.moves_set, a hit with shot = true): where they leave from (false: the weapon's tip, as
// before), the look each slot of the player's shots takes as it is spawned, and a burst where one lands.
bool  ChronicleMoveShotOrigin(float *world);
void  ChroniclePlayerShotSpawned(int slot);
bool  ChroniclePlayerShotLook(int slot, int &cell, float &size);
void  ChroniclePlayerShotLanded(int slot, const float *where);
bool  ChroniclePlayerFirstPersonAllowed();
float ChroniclePlayerReachScale();
bool  ConsumeChronicleFatalGuard(int character);
void  ChronicleNativeItemPickedUp(int item_no, int count, int character, int slot);
// The companion: its weapon's base attack, and a blow on a monster slot (no formulas; reported to mods).
int   ChronicleCompanionBaseAttack(int character);
void  ChronicleCompanionStrike(int slot, int amount, int character);
// A hostile companion (an invader) was hurt by the player: game.companion.struck {character, damage, hp, max_hp, killed}.
void  ChronicleCompanionStruck(int character, int damage, int hp, int max_hp, bool killed);
// Free back floors (dungeons.set_backrooms): the stairs' key window becomes a panel; true when it took over.
bool  ChronicleBackroomAsk();
// A fixed floor's gate pressed at (its marker's name): true when a mod's story-exit panel opened in place of the lock.
bool  ChronicleStoryExitAsk(const char *marker);
// A mod turned the dungeon entrance's floor menu off (dungeons.set_floor_select): the entrance goes straight in.
bool  ChronicleFloorSelectOff();
// A mod asked for town and dungeon to be gone between with no loading card (dungeons.set_quick_passage).
bool  ChronicleQuickPassage();
// Quick passage's cut (O2 C0): the mode switch between a town and a dungeon marks the arrival, and the arriving
// mode's init takes the mark once and starts with the picture clear instead of fading in from black.
void  ChronicleMarkWalkArrival(bool walked);
bool  ChronicleTakeWalkArrival();
// A dungeon entered by walking through its town's door: the opening script's stairs walk-in is skipped once the floor is
// built (Begin at the dungeon's init; Skip is true once, in the opening script, after the floor is built).
void  ChronicleDungeonWalkInBegin(bool walked);
bool  ChronicleDungeonWalkInSkip();
// L3: the dungeon was gone back to as it was left, not built (no generating/generated): game.dungeon.resumed.
void  ChronicleDungeonResumed();
// L4: a town's dungeon built unseen as the town loads (dun DunPrebuild): no save, no held picture let go, no Vigil
// arrival taken; generating/generated carry prebuild = true. WalkInDone: the walk-in was skipped (the floor stands).
void  ChronicleDungeonPrebuild(bool on);
bool  ChronicleDungeonPrebuilding();
bool  ChronicleDungeonWalkInDone();
// The arriving place fades itself in more than once (its init, its start script, an arrival event): every Ed fade in
// while the picture is held, and the first one within ten seconds of a walk arrival, take one frame. True once.
bool  ChronicleWalkArrivalFade();
// The held picture (O2 C0): with quick passage on, a jump between a town and a dungeon keeps the last picture on screen
// (presentation drops the frames drawn meanwhile) until the place walked into is ready: a town once its init is done,
// a dungeon once its floor is built, then a few frames more. At most ten seconds.
void  ChronicleMapJumped(int map_no);
// A jump from one town to another (the open world's road), or from a dungeon floor to another of the same dungeon (a
// story floor through its smoke), holds the picture as well (with quick passage on); the arriving mode's start reads
// the mark (true) and starts with the picture clear. The floor's hold lets go once the party plays on the new floor.
bool  ChronicleTakeRoadJump();
// A mod's roads (world.set_roads): a town's gate asks the mod (game.town.road, ChronicleTownRoad) instead of opening
// the world map.
bool  ChronicleTownRoads();
void  ChronicleTownRoad(int town_map);
void  ChronicleWalkPlaceReady();
bool  ChronicleHoldingPicture();
// Frames until the held picture goes (1: this is its last frame), or -1 while it isn't going yet.
int   ChronicleHeldReleaseIn();
// Connected worlds (O2 C1): the arena world a town's or dungeon's init carves into, so each place loaded stays in
// memory beside the others; 0 (the shared world) unless quick passage is on. A town's is 100 + its map, a
// dungeon's its map (200 + n).
int   ChronicleConnectedWorld(int map_no);
bool  ChronicleQuickPassageOn();
// A dungeon event program has ended: a mod that started it (dungeons.play_event) hears game.dungeon.event_ended.
void  ChronicleEventEnded(int program);
// The player acts at a free back floor's entrance: a panel asks whether to go down (no item needed). True when it opened.
bool  ChronicleBackroomEntranceAsk();
void  RestoreBackroomKey();
float ApplyChroniclePlayerDamageFormula(float damage, int character, int weapon_id);

// game.return_to_title: true once, on the frame after a mod asked to go back to the title screen. The main loop leaves
// the town or dungeon as it does for the pause menu's Quit.
bool ChronicleTakeReturnToTitle();

// MoonFactory engine ops (combat group): dungeons.fountain_heal_set (the fountain gives no HP), dungeons.bone_door_rule_set
// (a key-locked shortcut door opens to Square), dungeons.funds_circle_multiplier_set (the money circles' factors; the
// game's are 1.2 and 0.2).
bool  ChronicleFountainHealOff();
bool  ChronicleBoneDoorSquare();
// dungeons.battle_bgm_rule_set: true while the battle-BGM crossfade is skipped on non-last floors (RS-08).
bool  ChronicleBattleBgmCrossfadeSkip();
// Lamb's Sword thresholds (PW-13), shared with the items branch's game.constants_set lamb_wolf_threshold (the model change,
// retail 0.2 of its durability; menu_misc.cpp MenuWeaponSpSet and dun/gameloop.cpp SwordDmgCheck1) and lamb_human_threshold
// (the stat boost, retail 0.2). MERGE POINT: the items branch defines these two getters; ChronicleLambThresholdsSet is the
// combat branch's stand-in (no constants_set here) and goes away on merge.
double ChronicleLambTransformThreshold(double retail);
float  ChronicleLambStatsThreshold(float retail);
void   ChronicleLambThresholdsSet(std::optional<double> wolf, std::optional<double> human);
float ChronicleCircleFundsUp();
float ChronicleCircleFundsDown();
// dungeons.clown_rewards_set: replaces the clown's two offers (GetPieroItem) when a mod set them.
void  ChronicleClownRewards(int *big, int *small);
// game.dungeon.clown / game.dungeon.left_by_escape / game.player.charge events.
void  ChronicleClownAppeared(CDungeonMap *map);
void  ChronicleLeftByEscape(const char *via);
void  ChroniclePlayerChargeFlash(int level);
void  ChroniclePlayerChargeRelease(int level); // the charge let go: released = true, orb_ids = the orbs it fired
// ui.message_box: true while a mod's message is up (the game's own message hides meanwhile); its text; one frame drawn.
bool  ChronicleMessageBoxUp();
bool  ChronicleMessageBoxText(std::string &text);
void  ChronicleMessageBoxShown();

// The menus and the town.
bool TakeManagerMenuOpenRequest();
void ChronicleModVillagerTalked(int index);
int  ChronicleTownMotionRemap(CCharacter *character, int motion_no);
void DrawChronicleDungeonBadges();

// The floor builder.
void RecordChronicleChestValue(CDungeonMap *map, int slot, int item);
void CollectChronicleChestValue(CDungeonMap *map, int slot);
void ChroniclePrepareFloorGeneration(bool);
void ChronicleFloorGenerated(bool back_floor, int seed, int rooms);
void ChronicleFloorEventsBuilt(CDungeonMap *map);
void ChronicleChestOpened(CDungeonMap *map, int slot);
// dungeons.set_exits: true (and game.dungeon.town_refused for mods) when a mod keeps the party from leaving for town
// this way ("menu": the Escape menu, "gate": the exit gate's continue/leave window, which then answers continue).
bool ChronicleTownExitRefused(const char *via);
int  ChronicleScriptFloorLevel(int dungeon_id, int floor);


// The monsters.
void  ChronicleMonsterModelLoaded(CMonstorUnit *unit, int slot, int native_model_no);
void  ChronicleMonsterActorCreated(CMonstorUnit *unit, int slot);
void  ChronicleMonsterRun(CMonstorUnit *unit, int slot, int program);
// True once for a monster in its native idle loop when a script override was installed since the loop started: the
// game starts its idle program again, so the override takes it over now rather than after its next hit.
bool  ChronicleMonsterRunAgain(CMonstorUnit *unit, int slot);
bool  ChronicleMonsterActorIsModOwned(CMonstorUnit *unit, int slot);
// A boss a mod placed with an arena origin (characters.spawn arena_origin): its script works in its arena's
// coordinates, centred on the world origin, and this is where that origin lies on the floor.
bool  ChronicleMonsterScriptOrigin(CMonstorUnit *unit, int slot, float origin[3], bool *grounded = nullptr);
// A grounded boss's script still flies: the height it last asked for, which it reads back as its own.
float *ChronicleMonsterScriptHeight(CMonstorUnit *unit, int slot);
// Such a boss asks for its defeat scene once its life is gone, and that scene can't run away from its arena: it
// fades out instead, and ChronicleMonsterDefeatFading holds its script while it does.
void  ChronicleMonsterDefeatScene(CMonstorUnit *unit, int slot);
bool  ChronicleMonsterDefeatFading(CMonstorUnit *unit, int slot);
// A critical's target (player.moves_set trigger critical) is held while its pair motion plays: each step
// ChronicleMonsterHeld counts the hold down, 1 while it lasts (its script paused), 2 on the step it ends (its idle
// program starts afresh), 0 when not held. ChronicleMonsterIsHeld: held now (a blow doesn't run its flinch).
// ChronicleMonsterHoldReset: a slot spawned afresh (-1: every slot).
int   ChronicleMonsterHeld(CMonstorUnit *unit, int slot);
bool  ChronicleMonsterIsHeld(int slot);
void  ChronicleMonsterHoldReset(int slot);
// A boss's cast (characters.spawn arena_slot) names its members by the slots they hold in their own arena: the slot
// here of the member of `slot`'s cast that holds `native` there (`native` itself outside a cast), or -1; and the
// arena slot `slot` holds (its own slot outside a cast).
int   ChronicleMonsterCastSlot(CMonstorUnit *unit, int slot, int native);
int   ChronicleMonsterCastNumber(CMonstorUnit *unit, int slot);
// The bank of shared script integers (SET/GET_GLOBAL_INT) a cast's member uses, or -1 for the floor's own.
int   ChronicleMonsterGlobalBank(CMonstorUnit *unit, int slot);
// A monster's hit on the player (its attack's owner, or the slot a shot it fired carries) times its
// entities.set_stats damage_scale.
int   ChronicleMonsterHitDamage(int damage, int owner, int monster_no);
// entities.set_stats hit_reach: game units added to each body sphere of the monster in `slot` when a blow is checked.
float ChronicleMonsterHitReach(CMonstorUnit *unit, int slot);
// entities.set_stats hit_share: each body sphere of the monster in `slot` takes its best character's share of a blow.
bool  ChronicleMonsterHitShare(CMonstorUnit *unit, int slot);
// entities.set_stats vulnerable: blows land on the monster in `slot` through its own script's invincibility (MUTEKI),
// and a body sphere no hero's blow hurts takes them whole.
bool  ChronicleMonsterVulnerable(CMonstorUnit *unit, int slot);
void  ChronicleMonstersCleared(CMonstorUnit *unit);
void  QueueChronicleMonsterDamageResult(CMonstorUnit *unit, int slot, int result);
int   TakeChronicleMonsterDamageResult(CMonstorUnit *unit, int slot);
float ApplyChronicleCombatDamageFormula(float damage, int weapon_id, int native_model_id, int character_id,
                                        int target_hp, int target_max_hp);
int   ChronicleNativeMonsterModelId(CMonstorUnit *unit, int slot);
void  QueueChronicleMonsterHit(CMonstorUnit *unit, int slot, int attacker, int weapon_id, int damage, int element);
void  ChronicleMonsterDefeated(CMonstorUnit *unit, int slot, bool scripted);
bool  ChronicleTryEnemyVarietySurvival(CMonstorUnit *unit, int slot, int &damage);

// Engine ops of the Enhanced port (plan/ENGINE_OPS.md). Each takes the retail value or answers "unchanged" when no mod set it.
float  ChronicleRenderFovScale();                          // render.fov_scale_set: x scale of the view matrix (1 = retail)
bool   ChronicleSeMuted(int se_no);                        // audio.se_mute_set: SndSePlay drops this sound effect
bool   ChronicleBattleBgmOff();                            // audio.se_mute_set group battle_bgm
int    ChronicleMaxHpCap(int retail);                      // player.caps_set max_hp_cap (a Fruit of Eden's limit)
float  ChronicleGourdThirstLimit(float retail);            // player.caps_set thirst_cap (a Gourd works while max water <= this)
int    ChronicleDefenseCap(int retail);                    // player.caps_set defense_cap
double ChronicleLambTransformThreshold(double retail);     // game.constants_set lamb_wolf_threshold
float  ChronicleLambStatsThreshold(float retail);          // game.constants_set lamb_human_threshold
float  ChronicleFundsCircleBonus(float retail);            // game.constants_set funds_circle_multiplier (as a bonus: multiplier - 1)
float  ChronicleTownBgmStartHour(float retail);            // game.constants_set town_bgm_start_hour
float  ChronicleFishBiteRadius(float retail);              // game.constants_set fishing_bite_radius
float  ChronicleXiaoFpHeight(float retail);                // game.constants_set xiao_fp_height
float  ChronicleTownEyeHeight(float retail);               // the town first-person camera's height for the walking character
int    ChronicleWeaponRuntimeAttack(int chara, int slot, int item_no, int computed); // player.weapon_runtime_set
void   MoonModNoteNativeItemUse(int item_no, int chara);   // the item menu used an item: game.item_used native = true

} // namespace moonmod

namespace dc::game {

/**
 * The native save was written (written = true, SaveToMc) or a save was loaded (LoadFromMc): queues
 * game.save.written / game.save.loaded with {slot_id (file_no + 1), slot_generation}; a negative file_no
 * (the autosave) reports both as null. Called by memorycardaccess.cpp after the file work succeeded.
 */
void MoonModNoteSave(bool written, int file_no);

/**
 * buildEventData's chest count with a mod's bonus applied (dungeonmap_moonmod.cpp).
 */
int DngChestTarget(CDungeonMap *map, int retail_target);

/**
 * A floor added by game.dungeons.register with its own map pack, or nullptr.
 */
const char *ChronicleModFloorMap(int dungeon, int floor);

/**
 * The walk's swing motion with the player's tuning applied (gameloop_moonmod.cpp).
 */
void MoonModTuneSwingMotion();

/**
 * A mod move's shot (player.moves_set, a hit with shot = true): `count` shots fanned `spread` radians apart, from the
 * slingshot's tip (Xiao) or the weapon hand, toward the locked-on target or along `heading`. Returns the shots fired.
 */
int MoonModSpawnPlayerShots(float heading, float speed, int damage, int count, float spread);

} // namespace dc::game
