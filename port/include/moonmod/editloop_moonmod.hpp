#pragma once

// MoonMod town villagers (port/src/moonmod/editloop3_moonmod.cpp). ps2/include/editloop.hpp
// includes this under PORT, after VILLAGER_INFO.

class CNPCharacter;
struct VILLAGER_INFO;

/* Port-only: villagers a mod adds to a town (characters.register kind = "npc"). Retail fills at most 6 of the 10
   villager slots, so up to 4 more stand in the free ones, at a fixed place, whenever the town picks its villagers.
   name is a model in the town's chara folder (gedit/<town>/chara/<name>.chr; a mod may add a new one). A talk_event
   above 0 runs that native event; 0 publishes game.npc.talk instead. An empty name clears the entry. */
constexpr int CHRONICLE_MOD_VILLAGER_COUNT = 16; // registered across the towns; each town still fills only its free slots
bool SetChronicleModVillager(int index, int town_id, const char *name, const float *position, float rotation_y,
                             int talk_event);
/* Port-only: entry `index` is the town's own resident `name` (characters.register native = true). While a native
   villager of that name is in the town, the talk button on them reaches the mod (game.npc.talk) instead of their own
   chat; a story event of theirs still comes first. stand_in false: nothing stands in while they are away; true: the
   entry stands at its own position, as a mod villager, until they are back. Call after SetChronicleModVillager. */
void SetChronicleModVillagerNative(int index, bool native, bool stand_in);
bool ChronicleModVillagerIsNative(int index);
/* The mod villager entry whose native resident stands in villager slot `slot` (0-9), or -1. */
int ChronicleModVillagerHookInSlot(int slot);
/* The villager slot of entry `index`'s native resident, or -1 while they are not in the town. */
int ChronicleModVillagerNativeSlot(int index);
/* Port-only: the mod asks for the resident's own chat (characters.villager_chat); the next town frame that can, runs it.
   -1 cancels. */
void ChronicleRequestVillagerChat(int slot);
int ChronicleVillagerChatPending(); // the requested slot, or -1; does not consume it
int ChronicleTakeVillagerChat();
/* The mod villager entry standing in villager slot `slot` (0-9), or -1. */
int ChronicleModVillagerInSlot(int slot);
/* The villager slot mod villager entry `index` stands in, or -1 while it is not in the town. */
int ChronicleModVillagerSlot(int index);
int ChronicleModVillagerTalkEvent(int index);
void ResetChronicleModVillagersForTests();
/* editloop3.cpp hooks: fill free slots after the native pick, and put them in place after the native placement. */
void ChronicleAddModVillagers(VILLAGER_INFO *villagers, VILLAGER_INFO *restore);
void ChroniclePlaceModVillagers(CNPCharacter *characters, VILLAGER_INFO *villagers);
