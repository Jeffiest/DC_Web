// The engine ops the Enhanced port asked for (plan/ENGINE_OPS.md E1, E2, E5, E6/E14, E12, E15, E22, E23, E24 and the
// player.weapon_runtime_* trio). The adapter forwards every call here (EngineOpsCall); the game units reach the state
// through the hooks in game_hooks.hpp, which all answer "retail" while no mod has set anything.
#include "moonmod/engine_ops.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <span>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "moonmod/game_hooks.hpp"
#include "moonmod/runtime.hpp"

#include "dngstatusdata.hpp"
#include "dun/gameloop.hpp"
#include "gamemode.hpp"
#include "itemdata.hpp"
#include "main.hpp"
#include "menu_dungeon.hpp"
#include "save/save_slots.hpp"
#include "savedata.hpp"
#include "stockitem.hpp"
#include "userstatus.hpp"
#include "weaponelement.hpp"

using namespace dc::game;

namespace moonmod {
namespace {

ApiCallResult Invalid(std::string message) { return {ApiCallStatus::InvalidArgument, nullptr, std::move(message)}; }
ApiCallResult Failed(std::string message) { return {ApiCallStatus::Failed, nullptr, std::move(message)}; }

// One object argument (or none when allow_empty) whose fields are all in `allowed`.
bool ReadObject(const Json &args, std::initializer_list<std::string_view> allowed, bool allow_empty, const Json *&out,
                std::string &error) {
    out = nullptr;
    if (!args.is_array() || args.size() != 1 || !args[0].is_object()) {
        if (allow_empty && args.is_array() && args.empty()) return true;
        error = "expected one object argument";
        return false;
    }
    for (auto field = args[0].begin(); field != args[0].end(); ++field) {
        if (std::ranges::find(allowed, std::string_view(field.key())) == allowed.end()) {
            error = "unsupported field: " + field.key();
            return false;
        }
    }
    out = &args[0];
    return true;
}

bool ReadInt(const Json &object, const char *key, int minimum, int maximum, int &out) {
    const auto found = object.find(key);
    if (found == object.end() || !found->is_number_integer()) return false;
    const std::int64_t value = found->get<std::int64_t>();
    if (value < minimum || value > maximum) return false;
    out = static_cast<int>(value);
    return true;
}

bool ReadNumber(const Json &object, const char *key, double minimum, double maximum, double &out) {
    const auto found = object.find(key);
    if (found == object.end() || !found->is_number()) return false;
    const double value = found->get<double>();
    if (!std::isfinite(value) || value < minimum || value > maximum) return false;
    out = value;
    return true;
}

// ---- E1: render.fov_scale_set / _clear ------------------------------------------------------------------------

std::map<std::string, float> g_fov_scales;

float EffectiveFovScale() {
    double product = 1.0;
    for (const auto &[owner, scale] : g_fov_scales) product *= scale;
    return static_cast<float>(std::clamp(product, 0.5, 2.0));
}

ApiCallResult SetFovScale(std::string_view owner, const Json &args) {
    const Json *request = nullptr;
    std::string error;
    if (!ReadObject(args, {"scale"}, false, request, error)) return Invalid(error + " (expected {scale = 0.5..2})");
    double scale = 1.0;
    if (!ReadNumber(*request, "scale", 0.5, 2.0, scale)) return Invalid("scale must be a number from 0.5 to 2");
    if (!g_fov_scales.contains(std::string(owner)) && g_fov_scales.size() >= 64) return Failed("too many mods set a FOV scale");
    g_fov_scales[std::string(owner)] = static_cast<float>(scale);
    return {ApiCallStatus::Ok, {{"scale", scale}, {"effective", EffectiveFovScale()}}, {}};
}

ApiCallResult ClearFovScale(std::string_view owner, const Json &args) {
    if (!args.is_array() || !args.empty()) return Invalid("render.fov_scale_clear takes no arguments");
    const bool cleared = g_fov_scales.erase(std::string(owner)) != 0;
    return {ApiCallStatus::Ok, {{"cleared", cleared}, {"effective", EffectiveFovScale()}}, {}};
}

// ---- E2: audio.se_mute_set / _clear ---------------------------------------------------------------------------

struct SeMute {
    std::set<int> ids;
    bool          low_weapon_hp_beep = false;
    bool          attack_voices = false;
    bool          battle_bgm = false;
};
std::map<std::string, SeMute> g_se_mutes;

// SE_WARNING (sound_effect.h): the low-weapon-HP beep, played only by the dungeon loop's weapon warning.
constexpr int kLowWeaponHpBeepSe = 22;
// The 14 attack-voice sound effects Enhanced's "Disable Character Attack Sounds" zeroes (RS-09).
constexpr std::array<int, 14> kAttackVoiceSes = {68, 69, 70, 71, 83, 84, 98, 99, 113, 115, 128, 129, 130, 156};

std::set<int> g_muted_ses; // the union over every owner
bool          g_battle_bgm_off = false;

void RebuildSeMutes() {
    g_muted_ses.clear();
    g_battle_bgm_off = false;
    for (const auto &[owner, mute] : g_se_mutes) {
        g_muted_ses.insert(mute.ids.begin(), mute.ids.end());
        if (mute.low_weapon_hp_beep) g_muted_ses.insert(kLowWeaponHpBeepSe);
        if (mute.attack_voices) g_muted_ses.insert(kAttackVoiceSes.begin(), kAttackVoiceSes.end());
        g_battle_bgm_off = g_battle_bgm_off || mute.battle_bgm;
    }
}

ApiCallResult SetSeMute(std::string_view owner, const Json &args) {
    const Json *request = nullptr;
    std::string error;
    if (!ReadObject(args, {"ids", "group", "groups"}, false, request, error)) {
        return Invalid(error + " (expected {ids = {se ids}?, group = name?, groups = {names}?}; groups: low_weapon_hp_beep, attack_voices, battle_bgm)");
    }
    SeMute mute;
    if (const auto ids = request->find("ids"); ids != request->end()) {
        if (!ids->is_array() || ids->size() > 512) return Invalid("ids must be a list of at most 512 sound-effect numbers");
        for (const Json &id : *ids) {
            if (!id.is_number_integer() || id.get<std::int64_t>() < 0 || id.get<std::int64_t>() > 4095) {
                return Invalid("each id must be a sound-effect number from 0 to 4095");
            }
            mute.ids.insert(id.get<int>());
        }
    }
    std::vector<std::string> names;
    if (const auto group = request->find("group"); group != request->end()) {
        if (!group->is_string()) return Invalid("group must be a name");
        names.push_back(group->get<std::string>());
    }
    if (const auto groups = request->find("groups"); groups != request->end()) {
        if (!groups->is_array()) return Invalid("groups must be a list of names");
        for (const Json &name : *groups) {
            if (!name.is_string()) return Invalid("groups must be a list of names");
            names.push_back(name.get<std::string>());
        }
    }
    for (const std::string &name : names) {
        if (name == "low_weapon_hp_beep") mute.low_weapon_hp_beep = true;
        else if (name == "attack_voices") mute.attack_voices = true;
        else if (name == "battle_bgm") mute.battle_bgm = true;
        else return Invalid("unknown group '" + name + "' (low_weapon_hp_beep, attack_voices, battle_bgm)");
    }
    if (mute.ids.empty() && names.empty()) return Invalid("give ids, a group or groups");
    if (!g_se_mutes.contains(std::string(owner)) && g_se_mutes.size() >= 64) return Failed("too many mods mute sounds");
    g_se_mutes[std::string(owner)] = std::move(mute); // replaces this mod's whole set
    RebuildSeMutes();
    return {ApiCallStatus::Ok, {{"muted", g_muted_ses.size()}, {"battle_bgm", g_battle_bgm_off}}, {}};
}

ApiCallResult ClearSeMute(std::string_view owner, const Json &args) {
    if (!args.is_array() || (!args.empty() && !(args.size() == 1 && args[0].is_object() && args[0].empty()))) {
        return Invalid("audio.se_mute_clear takes no arguments");
    }
    const bool cleared = g_se_mutes.erase(std::string(owner)) != 0;
    RebuildSeMutes();
    return {ApiCallStatus::Ok, {{"cleared", cleared}, {"muted", g_muted_ses.size()}}, {}};
}

// ---- E22: player.caps_set / _clear ----------------------------------------------------------------------------

struct Caps {
    std::optional<int>   max_hp;
    std::optional<float> thirst;
    std::optional<int>   defense;
};
std::map<std::string, Caps> g_caps;

template <typename T>
std::optional<T> BestCap(std::optional<T> Caps::*field) {
    std::optional<T> best;
    for (const auto &[owner, caps] : g_caps) {
        if (caps.*field && (!best || *(caps.*field) > *best)) best = caps.*field;
    }
    return best;
}

ApiCallResult SetCaps(std::string_view owner, const Json &args) {
    const Json *request = nullptr;
    std::string error;
    if (!ReadObject(args, {"max_hp_cap", "thirst_cap", "defense_cap"}, false, request, error)) {
        return Invalid(error + " (expected {max_hp_cap = 1..999, thirst_cap = 90..500, defense_cap = 1..999})");
    }
    Caps caps;
    if (request->contains("max_hp_cap")) {
        int value = 0;
        if (!ReadInt(*request, "max_hp_cap", 1, 999, value)) return Invalid("max_hp_cap must be an integer from 1 to 999");
        caps.max_hp = value;
    }
    if (request->contains("thirst_cap")) {
        double value = 0;
        if (!ReadNumber(*request, "thirst_cap", 90.0, 500.0, value)) return Invalid("thirst_cap must be a number from 90 to 500");
        caps.thirst = static_cast<float>(value);
    }
    if (request->contains("defense_cap")) {
        int value = 0;
        if (!ReadInt(*request, "defense_cap", 1, 999, value)) return Invalid("defense_cap must be an integer from 1 to 999");
        caps.defense = value;
    }
    if (!caps.max_hp && !caps.thirst && !caps.defense) return Invalid("give at least one cap");
    if (!g_caps.contains(std::string(owner)) && g_caps.size() >= 64) return Failed("too many mods set stat caps");
    g_caps[std::string(owner)] = caps;
    return {ApiCallStatus::Ok,
            {{"max_hp_cap", BestCap(&Caps::max_hp).has_value() ? Json(*BestCap(&Caps::max_hp)) : Json(nullptr)},
             {"thirst_cap", BestCap(&Caps::thirst).has_value() ? Json(*BestCap(&Caps::thirst)) : Json(nullptr)},
             {"defense_cap", BestCap(&Caps::defense).has_value() ? Json(*BestCap(&Caps::defense)) : Json(nullptr)}},
            {}};
}

ApiCallResult ClearCaps(std::string_view owner, const Json &args) {
    if (!args.is_array() || !args.empty()) return Invalid("player.caps_clear takes no arguments");
    return {ApiCallStatus::Ok, {{"cleared", g_caps.erase(std::string(owner)) != 0}}, {}};
}

// ---- E6/E14: game.constants_set / _clear ----------------------------------------------------------------------

struct Constants {
    std::optional<double> lamb_wolf_threshold;  // Lamb's Sword model change (retail 0.2 of its durability)
    std::optional<double> lamb_human_threshold; // Lamb's Sword stat boost (retail 0.2)
    std::optional<double> funds_circle_multiplier; // total multiplier (retail 2.2)
    std::optional<double> trap_money_multiplier;   // the coefficient in gain = money * m + 10 (retail 1.2)
    std::optional<double> town_bgm_start_hour;
    std::optional<double> fishing_bite_radius;
    std::optional<double> xiao_fp_height;
    unsigned              typed = 0; // bit per field (index in kConstantNames): set by a typed op, not by game.constants_set
};
std::vector<std::pair<std::string, Constants>> g_constants; // one entry per mod that holds a constant

static constexpr std::array<std::pair<std::string_view, std::optional<double> Constants::*>, 7> kConstantFields = {{
    {"lamb_wolf_threshold", &Constants::lamb_wolf_threshold},
    {"lamb_human_threshold", &Constants::lamb_human_threshold},
    {"funds_circle_multiplier", &Constants::funds_circle_multiplier},
    {"trap_money_multiplier", &Constants::trap_money_multiplier},
    {"town_bgm_start_hour", &Constants::town_bgm_start_hour},
    {"fishing_bite_radius", &Constants::fishing_bite_radius},
    {"xiao_fp_height", &Constants::xiao_fp_height},
}};

// The winner for a constant is the holding mod that loads last (ModLoadRank, as the native claims in claims.md).
template <typename T>
std::optional<double> ConstantOf(std::optional<double> T::*field) {
    std::optional<double> result;
    int                   best = -1;
    for (const auto &[owner, constants] : g_constants) {
        if (!(constants.*field)) continue;
        if (const int rank = ChronicleModLoadRank(owner); rank > best) {
            best = rank;
            result = constants.*field;
        }
    }
    return result;
}

ApiCallResult ConstantsJson() {
    Json out = Json::object();
    const auto put = [&out](const char *name, std::optional<double> Constants::*field) {
        if (const auto value = ConstantOf(field)) out[name] = *value;
    };
    put("lamb_wolf_threshold", &Constants::lamb_wolf_threshold);
    put("lamb_human_threshold", &Constants::lamb_human_threshold);
    put("funds_circle_multiplier", &Constants::funds_circle_multiplier);
    put("trap_money_multiplier", &Constants::trap_money_multiplier);
    put("town_bgm_start_hour", &Constants::town_bgm_start_hour);
    put("fishing_bite_radius", &Constants::fishing_bite_radius);
    put("xiao_fp_height", &Constants::xiao_fp_height);
    return {ApiCallStatus::Ok, std::move(out), {}};
}

ApiCallResult SetConstants(std::string_view owner, const Json &args) {
    if (!args.is_array() || args.size() != 1 || !args[0].is_object()) return Invalid("expected one object of constants");
    struct Field {
        const char                      *name;
        std::optional<double> Constants::*member;
        double                           minimum;
        double                           maximum;
    };
    static constexpr std::array<Field, 7> fields = {{
        {"lamb_wolf_threshold", &Constants::lamb_wolf_threshold, 0.0, 1.0},
        {"lamb_human_threshold", &Constants::lamb_human_threshold, 0.0, 1.0},
        {"funds_circle_multiplier", &Constants::funds_circle_multiplier, 1.0, 10.0},
        {"trap_money_multiplier", &Constants::trap_money_multiplier, 0.0, 10.0},
        {"town_bgm_start_hour", &Constants::town_bgm_start_hour, 4.0, 23.0},
        {"fishing_bite_radius", &Constants::fishing_bite_radius, 0.1, 20.0},
        {"xiao_fp_height", &Constants::xiao_fp_height, 0.0, 40.0},
    }};
    Constants update;
    Json      ignored = Json::array(); // unknown or not-yet-bound keys are skipped, not fatal
    for (auto entry = args[0].begin(); entry != args[0].end(); ++entry) {
        const std::string &key = entry.key();
        const auto field = std::ranges::find_if(fields, [&key](const Field &candidate) { return key == candidate.name; });
        if (field == fields.end()) { ignored.push_back(key); continue; } // includes fog_gate_frames/step, ungaga_throw_rate (not bound)
        double value = 0.0;
        if (!ReadNumber(args[0], key.c_str(), field->minimum, field->maximum, value)) {
            return Invalid(key + " must be a number from " + std::to_string(field->minimum) + " to " + std::to_string(field->maximum));
        }
        update.*(field->member) = value;
    }
    if (args[0].empty()) return Invalid("give at least one constant");
    auto existing = std::ranges::find(g_constants, std::string(owner), &std::pair<std::string, Constants>::first);
    if (existing == g_constants.end()) {
        if (g_constants.size() >= 64) return Failed("too many mods set constants");
        g_constants.push_back({std::string(owner), Constants{}});
        existing = std::prev(g_constants.end());
    }
    for (std::size_t index = 0; index < fields.size(); ++index) { // merge: the fields given replace this mod's, the others stay
        const Field &field = fields[index];
        if (!(update.*(field.member))) continue;
        existing->second.*(field.member) = update.*(field.member);
        existing->second.typed &= ~(1u << index); // now the mod's own value: a typed op no longer owns it
    }
    ApiCallResult result = ConstantsJson();
    if (result.value.is_object()) result.value["ignored"] = std::move(ignored);
    return result;
}

ApiCallResult ClearConstants(std::string_view owner, const Json &args) {
    if (!args.is_array() || (!args.empty() && !(args.size() == 1 && args[0].is_object() && args[0].empty()))) {
        return Invalid("game.constants_clear takes no arguments");
    }
    std::erase_if(g_constants, [owner](const auto &entry) { return entry.first == owner; });
    return ConstantsJson();
}

// ---- E15: items.definition_set --------------------------------------------------------------------------------

struct ItemOverride {
    std::string owner;
    ITEM_DATA   original;
};
std::map<int, ItemOverride> g_item_overrides;

bool ReadItemNumber(const Json &id, int &item_no) {
    if (id.is_number_integer()) {
        const std::int64_t value = id.get<std::int64_t>();
        if (value < ITEM_ATTACH_START || value > ITEM_WEAPON_START) return false;
        item_no = static_cast<int>(value);
        return true;
    }
    constexpr std::string_view prefix = "chronicle:item:";
    if (id.is_string() && id.get_ref<const std::string &>().starts_with(prefix)) {
        const std::string number = id.get<std::string>().substr(prefix.size());
        if (number.empty() || number.size() > 4 || !std::ranges::all_of(number, [](unsigned char c) { return std::isdigit(c); })) {
            return false;
        }
        return ReadItemNumber(Json(std::stoi(number)), item_no);
    }
    return false;
}

ApiCallResult SetItemDefinition(std::string_view owner, const Json &args) {
    const Json *request = nullptr;
    std::string error;
    if (!ReadObject(args, {"id", "equippable", "stackable", "active_slot", "discardable", "sort"}, false, request, error)) {
        return Invalid(error + " (expected {id, equippable?, stackable?, active_slot?, discardable?, sort? = 0..8})");
    }
    int item_no = -1;
    if (!request->contains("id") || !ReadItemNumber((*request)["id"], item_no)) {
        return Invalid("id must be a built-in item number or chronicle:item:<number>");
    }
    ITEM_DATA *data = GetItemData(item_no);
    if (data == nullptr) return Failed("no built-in item has that id");
    for (const char *name : {"equippable", "stackable", "active_slot", "discardable"}) {
        if (request->contains(name) && !(*request)[name].is_boolean()) return Invalid(std::string(name) + " must be a boolean");
    }
    int sort = data->sort_key;
    const bool has_sort = request->contains("sort");
    if (has_sort && !ReadInt(*request, "sort", 0, ITEM_SORT_COUNT - 1, sort)) return Invalid("sort must be an integer from 0 to 8");
    if (has_sort && request->contains("active_slot")) return Invalid("give sort or active_slot, not both");
    if (const auto found = g_item_overrides.find(item_no); found != g_item_overrides.end() && found->second.owner != owner) {
        return Failed("another mod already changed this item's definition");
    }
    if (!g_item_overrides.contains(item_no)) g_item_overrides[item_no] = {std::string(owner), *data};

    ITEM_DATA next = *data;
    // Quick-use slots: equippable = may sit in one (not ITEM_STACK_NEVER); stackable = copies share a slot (MULTI).
    if (request->contains("equippable") || request->contains("stackable")) {
        const bool equippable = request->contains("equippable") ? (*request)["equippable"].get<bool>() : next.stack_kind != ITEM_STACK_NEVER;
        const bool stackable = request->contains("stackable") ? (*request)["stackable"].get<bool>() : next.stack_kind == ITEM_STACK_MULTI;
        next.stack_kind = !equippable ? ITEM_STACK_NEVER : stackable ? ITEM_STACK_MULTI : ITEM_STACK_SINGLE;
    }
    if (request->contains("discardable")) { // kind flag 0x10 keeps the item out of the discard and sell choices
        next.kind_flags = static_cast<s16>((*request)["discardable"].get<bool>() ? (next.kind_flags & ~0x10) : (next.kind_flags | 0x10));
    }
    if (request->contains("active_slot") && (*request)["active_slot"].get<bool>()) sort = ITEM_SORT_THROW; // the group the quick slots take
    next.sort_key = static_cast<s16>(sort);
    *data = next;
    return {ApiCallStatus::Ok,
            {{"id", "chronicle:item:" + std::to_string(item_no)}, {"item_no", item_no},
             {"equippable", next.stack_kind != ITEM_STACK_NEVER}, {"stackable", next.stack_kind == ITEM_STACK_MULTI},
             {"discardable", (next.kind_flags & 0x10) == 0}, {"sort", next.sort_key}, {"kind_flags", next.kind_flags},
             {"stack_kind", next.stack_kind}},
            {}};
}

void RestoreItemOverrides(std::string_view owner) {
    for (auto entry = g_item_overrides.begin(); entry != g_item_overrides.end();) {
        if (entry->second.owner == owner) {
            if (ITEM_DATA *data = GetItemData(entry->first)) *data = entry->second.original;
            entry = g_item_overrides.erase(entry);
        } else {
            ++entry;
        }
    }
}

// ---- E5 / E23: attachments and house storage ------------------------------------------------------------------

constexpr std::array<const char *, 4>  kAttachStatNames = {"attack", "endurance", "speed", "magic"};
constexpr std::array<const char *, 5>  kAttachElementNames = {"fire", "ice", "thunder", "wind", "holy"};
constexpr std::array<const char *, 10> kAttachSlayerNames = {"dino", "undead", "sea", "stone", "plant", "beast", "sky", "metal", "mimic", "mage"};
constexpr int                          kBagAttachSlots = 40;

Json AttachmentJson(const ATTACH_LIST &entry, int slot) {
    Json stats = Json::object();
    for (int i = 0; i < 4; ++i) stats[kAttachStatNames[i]] = entry.status[i];
    for (int i = 0; i < 5; ++i) stats[kAttachElementNames[i]] = entry.elem[i];
    for (int i = 0; i < 10; ++i) stats[kAttachSlayerNames[i]] = entry.vs_monster[i];
    Json bytes = Json::array();
    for (const std::byte byte : std::as_bytes(std::span(&entry, 1))) bytes.push_back(std::to_integer<int>(byte));
    return {{"slot", slot}, {"item_no", entry.item_no}, {"id", "chronicle:item:" + std::to_string(entry.item_no)},
            {"sphere_weapon_no", entry.sphere_weapon_no}, {"sphere_flags", entry.sphere_flags}, {"sphere_level", entry.sphere_level},
            {"stats", std::move(stats)}, {"bytes", std::move(bytes)}};
}

bool AttachmentSlotFree(const DNG_CONSUMABLE &slot) { return slot.id < ITEM_ATTACH_START; }

ApiCallResult GiveAttachment(const Json &args) {
    const Json *request = nullptr;
    std::string error;
    if (!ReadObject(args, {"id", "stats", "bytes", "sphere_weapon_no", "sphere_flags", "sphere_level"}, false, request, error)) {
        return Invalid(error + " (expected {id = 81..131, stats = {...} or bytes = {32 record bytes}})");
    }
    int item_no = -1;
    if (!request->contains("id") || !ReadItemNumber((*request)["id"], item_no) || item_no >= ITEM_DUNGEON_START) {
        return Invalid("id must be an attachment item number from 81 to 131");
    }
    if (request->contains("stats") == request->contains("bytes")) return Invalid("give stats or bytes");
    ATTACH_LIST record{};
    bool        abs_ignored = false;
    if (const auto bytes = request->find("bytes"); bytes != request->end()) {
        if (!bytes->is_array() || bytes->size() != sizeof(ATTACH_LIST)) return Invalid("bytes must be a list of 32 integers from 0 to 255");
        std::array<unsigned char, sizeof(ATTACH_LIST)> raw{};
        for (std::size_t i = 0; i < raw.size(); ++i) {
            const Json &byte = (*bytes)[i];
            if (!byte.is_number_integer() || byte.get<std::int64_t>() < 0 || byte.get<std::int64_t>() > 255) {
                return Invalid("bytes must be a list of 32 integers from 0 to 255");
            }
            raw[i] = static_cast<unsigned char>(byte.get<int>());
        }
        std::memcpy(&record, raw.data(), sizeof(record));
    } else {
        const Json &stats = (*request)["stats"];
        if (!stats.is_object()) return Invalid("stats must be an object");
        for (auto entry = stats.begin(); entry != stats.end(); ++entry) {
            const std::string &key = entry.key();
            if (key == "slayers") { // list of up to 16 values; the record holds 10 (one per WEAPON_DATA entry), extras are dropped
                if (!entry.value().is_array() || entry.value().size() > 16) return Invalid("slayers must be a list of up to 16 integers");
                for (std::size_t i = 0; i < entry.value().size(); ++i) {
                    const Json &v = entry.value()[i];
                    if (!v.is_number_integer() || v.get<std::int64_t>() < -128 || v.get<std::int64_t>() > 127) {
                        return Invalid("slayers values must be integers from -128 to 127");
                    }
                    if (i < 10) record.vs_monster[i] = static_cast<s8>(v.get<std::int64_t>());
                }
                continue;
            }
            if (key == "abs") { // the 32-byte record has no ABS field (it comes from the item table), so the value is accepted and ignored
                if (!entry.value().is_number_integer()) return Invalid("abs must be an integer");
                abs_ignored = true;
                continue;
            }
            if (!entry.value().is_number_integer()) return Invalid(key + " must be an integer");
            const std::int64_t value = entry.value().get<std::int64_t>();
            if (const auto stat = std::ranges::find(kAttachStatNames, key); stat != kAttachStatNames.end()) {
                if (value < -999 || value > 999) return Invalid(key + " must be from -999 to 999");
                record.status[stat - kAttachStatNames.begin()] = static_cast<s16>(value);
            } else if (const auto elem = std::ranges::find(kAttachElementNames, key); elem != kAttachElementNames.end()) {
                if (value < -128 || value > 127) return Invalid(key + " must be from -128 to 127");
                record.elem[elem - kAttachElementNames.begin()] = static_cast<s8>(value);
            } else if (const auto slayer = std::ranges::find(kAttachSlayerNames, key); slayer != kAttachSlayerNames.end()) {
                if (value < -128 || value > 127) return Invalid(key + " must be from -128 to 127");
                record.vs_monster[slayer - kAttachSlayerNames.begin()] = static_cast<s8>(value);
            } else {
                return Invalid("unknown attachment stat: " + key);
            }
        }
    }
    int extra = 0;
    if (request->contains("sphere_weapon_no")) {
        if (!ReadInt(*request, "sphere_weapon_no", -1, 32767, extra)) return Invalid("sphere_weapon_no must be an integer");
        record.sphere_weapon_no = static_cast<s16>(extra);
    }
    if (request->contains("sphere_flags")) {
        if (!ReadInt(*request, "sphere_flags", 0, 65535, extra)) return Invalid("sphere_flags must be an integer from 0 to 65535");
        record.sphere_flags = static_cast<s16>(extra);
    }
    if (request->contains("sphere_level")) {
        if (!ReadInt(*request, "sphere_level", 0, 99, extra)) return Invalid("sphere_level must be an integer from 0 to 99");
        record.sphere_level = static_cast<s8>(extra);
    }
    record.item_no = static_cast<s16>(item_no);
    CDngStatusData *status = SaveData == nullptr ? nullptr : SaveData->GetDngStatus();
    if (status == nullptr) return Failed("the game has no active save inventory");
    if (status->overflow_flag != 0) return Failed("the inventory is in overflow");
    for (int slot = 0; slot < kBagAttachSlots; ++slot) {
        if (!AttachmentSlotFree(status->consumable_items[slot])) continue;
        static_assert(sizeof(DNG_CONSUMABLE) == sizeof(ATTACH_LIST));
        std::memcpy(&status->consumable_items[slot], &record, sizeof(record)); // MoonFactory: items.attachment_give
        Json result = AttachmentJson(record, slot);
        if (abs_ignored) result["ignored"] = Json::array({"abs"});
        result["given"] = true;
        return {ApiCallStatus::Ok, std::move(result), {}};
    }
    return Failed("the attachment bag is full");
}

ApiCallResult AttachmentsBag(const Json &args) {
    if (!args.is_array() || !args.empty()) return Invalid("items.attachments_bag takes no arguments");
    CDngStatusData *status = SaveData == nullptr ? nullptr : SaveData->GetDngStatus();
    if (status == nullptr) return Failed("the game has no active save inventory");
    Json records = Json::array();
    for (int slot = 0; slot < kBagAttachSlots; ++slot) {
        ATTACH_LIST entry{};
        std::memcpy(&entry, &status->consumable_items[slot], sizeof(entry));
        if (entry.item_no >= ITEM_ATTACH_START && entry.item_no < ITEM_DUNGEON_START) records.push_back(AttachmentJson(entry, slot));
    }
    return {ApiCallStatus::Ok, {{"capacity", kBagAttachSlots}, {"count", records.size()}, {"attachments", std::move(records)}}, {}};
}

Json StoredWeaponJson(const WEAPON_HAVE &weapon, int slot) {
    Json elem = Json::array();
    for (int i = 0; i < 5; ++i) elem.push_back(static_cast<unsigned char>(weapon.elem[i]));
    return {{"slot", slot}, {"item_no", weapon.item_no}, {"id", "chronicle:weapon:" + std::to_string(weapon.item_no)},
            {"level", weapon.level}, {"attack", weapon.attack}, {"endurance", weapon.endurance}, {"speed", weapon.speed},
            {"magic", weapon.magic}, {"durability", weapon.durability}, {"durability_current", weapon.durability_f},
            {"elem", std::move(elem)}, {"best_elem", weapon.best_elem}};
}

ApiCallResult ReadStorage(const Json &args) {
    if (!args.is_array() || !args.empty()) return Invalid("items.storage takes no arguments");
    if (SaveData == nullptr) return Failed("the game has no active save data");
    const CStockItem &stock = *SaveData->GetStockItem();
    Json items = Json::array();
    Json weapons = Json::array();
    Json attachments = Json::array();
    for (int slot = 0; slot < 60; ++slot) {
        const int item_no = stock.dungeon_items[slot];
        if (item_no < ITEM_DUNGEON_START || item_no >= ITEM_WEAPON_START) continue;
        items.push_back({{"slot", slot}, {"item_no", item_no}, {"id", "chronicle:item:" + std::to_string(item_no)},
                         {"count", stock.dungeon_item_vols[slot]}});
    }
    for (int slot = 0; slot < 30; ++slot) {
        if (stock.weapons[slot].item_no >= ITEM_WEAPON_START) weapons.push_back(StoredWeaponJson(stock.weapons[slot], slot));
        if (stock.attachments[slot].item_no >= ITEM_ATTACH_START && stock.attachments[slot].item_no < ITEM_DUNGEON_START) {
            attachments.push_back(AttachmentJson(stock.attachments[slot], slot));
        }
    }
    return {ApiCallStatus::Ok,
            {{"item_slots", 60}, {"weapon_slots", 30}, {"items", std::move(items)}, {"weapons", std::move(weapons)},
             {"attachments", std::move(attachments)}},
            {}};
}

// ---- E12: weapons.element_set ---------------------------------------------------------------------------------

constexpr std::array<const char *, 6> kElementNames = {"fire", "ice", "thunder", "wind", "holy", "none"};

ApiCallResult SetWeaponElement(const Json &args) {
    const Json *request = nullptr;
    std::string error;
    if (!ReadObject(args, {"element"}, false, request, error)) return Invalid(error + " (expected {element = fire|ice|thunder|wind|holy|none})");
    const auto name = request->find("element");
    if (name == request->end() || !name->is_string()) return Invalid("element must be fire, ice, thunder, wind, holy or none");
    const auto element = std::ranges::find(kElementNames, name->get<std::string>());
    if (element == kElementNames.end()) return Invalid("element must be fire, ice, thunder, wind, holy or none");
    if (mode != GAME_MODE_DUNGEON || NowWeaponHave == nullptr) return Failed("weapons.element_set needs an active dungeon");
    const int previous = NowWeaponHave->best_elem;
    if (const char *refusal = SetActiveWeaponElement(static_cast<int>(element - kElementNames.begin()))) return Failed(refusal);
    const int now = NowWeaponHave->best_elem;
    return {ApiCallStatus::Ok,
            {{"element", now >= 0 && now < 6 ? Json(kElementNames[now]) : Json(nullptr)},
             {"previous", previous >= 0 && previous < 6 ? Json(kElementNames[previous]) : Json(nullptr)},
             {"changed", previous != now}},
            {}};
}

// ---- player.weapon_runtime_set / _clear / _get ----------------------------------------------------------------

struct WeaponRuntime {
    std::string owner;
    int         chara = -1;
    int         slot = -1;
    int         item_no = -1;
    int         attack = 0;
};
std::optional<WeaponRuntime> g_weapon_runtime;

WEAPON_HAVE *EquippedSavedWeapon(int &chara, int &slot) {
    CDngStatusData *status = SaveData == nullptr ? nullptr : SaveData->GetDngStatus();
    if (status == nullptr) return nullptr;
    chara = status->cur_chara;
    if (chara < 0 || chara >= 6) return nullptr;
    slot = status->equipped_weapon_slot[chara];
    return slot >= 0 && slot < 11 ? &status->chara_weapons[chara][slot] : nullptr;
}

ApiCallResult SetWeaponRuntime(std::string_view owner, const Json &args) {
    const Json *request = nullptr;
    std::string error;
    if (!ReadObject(args, {"attack"}, false, request, error)) return Invalid(error + " (expected {attack = 0..32767})");
    int attack = 0;
    if (!ReadInt(*request, "attack", 0, 32767, attack)) return Invalid("attack must be an integer from 0 to 32767");
    if (mode != GAME_MODE_DUNGEON || NowWeaponHave == nullptr) return Failed("player.weapon_runtime_set needs an active dungeon");
    int chara = -1, slot = -1;
    WEAPON_HAVE *saved = EquippedSavedWeapon(chara, slot);
    if (saved == nullptr) return Failed("no weapon is equipped");
    if (g_weapon_runtime && g_weapon_runtime->owner != owner) return Failed("another mod already holds the weapon's live attack");
    g_weapon_runtime = WeaponRuntime{std::string(owner), chara, slot, saved->item_no, attack};
    SetWeaponAttachStatus(NowWeaponHave); // recomputes, and the hook puts the value on top
    return {ApiCallStatus::Ok, {{"attack", NowWeaponHave->attack}, {"base_attack", saved->attack}}, {}};
}

ApiCallResult ClearWeaponRuntime(std::string_view owner, const Json &args) {
    if (!args.is_array() || !args.empty()) return Invalid("player.weapon_runtime_clear takes no arguments");
    const bool held = g_weapon_runtime && g_weapon_runtime->owner == owner;
    if (held) {
        g_weapon_runtime.reset();
        if (mode == GAME_MODE_DUNGEON && NowWeaponHave != nullptr) SetWeaponAttachStatus(NowWeaponHave);
    }
    return {ApiCallStatus::Ok, {{"cleared", held}}, {}};
}

ApiCallResult GetWeaponRuntime(const Json &args) {
    if (!args.is_array() || !args.empty()) return Invalid("player.weapon_runtime_get takes no arguments");
    if (mode != GAME_MODE_DUNGEON || NowWeaponHave == nullptr) return Failed("player.weapon_runtime_get needs an active dungeon");
    int chara = -1, slot = -1;
    WEAPON_HAVE *saved = EquippedSavedWeapon(chara, slot);
    if (saved == nullptr) return Failed("no weapon is equipped");
    int attachment_attack = 0;
    for (const ATTACH_LIST &attachment : saved->attach) {
        if (attachment.item_no >= ITEM_ATTACH_START) attachment_attack += attachment.status[0];
    }
    const auto element_name = [](int element) { return element >= 0 && element < 6 ? Json(kElementNames[element]) : Json(nullptr); };
    return {ApiCallStatus::Ok,
            {{"attack", NowWeaponHave->attack}, {"base_attack", saved->attack}, {"attachment_attack", attachment_attack},
             {"element", element_name(NowWeaponHave->best_elem)}, {"hud_element", element_name(saved->best_elem)},
             {"item_no", saved->item_no}, {"slot", slot}, {"overridden", g_weapon_runtime.has_value()}},
            {}};
}

constexpr std::array<std::string_view, 16> kPaths = {
    "render.fov_scale_set", "render.fov_scale_clear", "audio.se_mute_set", "audio.se_mute_clear", "items.attachment_give",
    "items.attachments_bag", "items.storage", "items.definition_set", "game.constants_set", "game.constants_clear",
    "weapons.element_set", "player.caps_set", "player.caps_clear", "player.weapon_runtime_set", "player.weapon_runtime_clear",
    "player.weapon_runtime_get"};

} // namespace

std::span<const std::string_view> EngineOpsPaths() { return std::span(kPaths); }

std::optional<ApiCallResult> EngineOpsCall(std::string_view mod_id, const ApiOperationSpec &operation, const Json &args) {
    const std::string_view path = operation.path;
    if (path == "render.fov_scale_set") return SetFovScale(mod_id, args);
    if (path == "render.fov_scale_clear") return ClearFovScale(mod_id, args);
    if (path == "audio.se_mute_set") return SetSeMute(mod_id, args);
    if (path == "audio.se_mute_clear") return ClearSeMute(mod_id, args);
    if (path == "items.attachment_give") return GiveAttachment(args);
    if (path == "items.attachments_bag") return AttachmentsBag(args);
    if (path == "items.storage") return ReadStorage(args);
    if (path == "items.definition_set") return SetItemDefinition(mod_id, args);
    if (path == "game.constants_set") return SetConstants(mod_id, args);
    if (path == "game.constants_clear") return ClearConstants(mod_id, args);
    if (path == "weapons.element_set") return SetWeaponElement(args);
    if (path == "player.caps_set") return SetCaps(mod_id, args);
    if (path == "player.caps_clear") return ClearCaps(mod_id, args);
    if (path == "player.weapon_runtime_set") return SetWeaponRuntime(mod_id, args);
    if (path == "player.weapon_runtime_clear") return ClearWeaponRuntime(mod_id, args);
    if (path == "player.weapon_runtime_get") return GetWeaponRuntime(args);
    return std::nullopt;
}

void EngineOpsOwnerUnloaded(std::string_view mod_id) {
    const std::string owner(mod_id);
    g_fov_scales.erase(owner);
    g_se_mutes.erase(owner);
    RebuildSeMutes();
    g_caps.erase(owner);
    std::erase_if(g_constants, [&owner](const auto &entry) { return entry.first == owner; });
    RestoreItemOverrides(mod_id);
    if (g_weapon_runtime && g_weapon_runtime->owner == owner) {
        g_weapon_runtime.reset();
        if (mode == GAME_MODE_DUNGEON && NowWeaponHave != nullptr) SetWeaponAttachStatus(NowWeaponHave);
    }
}

void EngineOpsReset() {
    g_fov_scales.clear();
    g_se_mutes.clear();
    RebuildSeMutes();
    g_caps.clear();
    g_constants.clear();
    for (auto &[item_no, override_] : g_item_overrides) {
        if (ITEM_DATA *data = GetItemData(item_no)) *data = override_.original;
    }
    g_item_overrides.clear();
    g_weapon_runtime.reset();
}

// ---- hooks the game units call --------------------------------------------------------------------------------

float  ChronicleRenderFovScale() { return EffectiveFovScale(); }
bool   ChronicleSeMuted(int se_no) { return !g_muted_ses.empty() && g_muted_ses.contains(se_no); }
bool   ChronicleBattleBgmOff() { return g_battle_bgm_off; }
int    ChronicleMaxHpCap(int retail) { return BestCap(&Caps::max_hp).value_or(retail); }
float  ChronicleGourdThirstLimit(float retail) { return BestCap(&Caps::thirst).value_or(retail); }
int    ChronicleDefenseCap(int retail) { return BestCap(&Caps::defense).value_or(retail); }
double ChronicleLambTransformThreshold(double retail) { return ConstantOf(&Constants::lamb_wolf_threshold).value_or(retail); }
float  ChronicleLambStatsThreshold(float retail) {
    return static_cast<float>(ConstantOf(&Constants::lamb_human_threshold).value_or(retail));
}
float ChronicleFundsCircleBonus(float retail) {
    // The later mod in load order wins; within one mod trap_money_multiplier beats funds_circle_multiplier.
    int   best = -1;
    float result = retail;
    for (const auto &[owner, constants] : g_constants) {
        if (!constants.trap_money_multiplier && !constants.funds_circle_multiplier) continue;
        const int rank = ChronicleModLoadRank(owner);
        if (rank <= best) continue;
        best = rank;
        result = constants.trap_money_multiplier ? static_cast<float>(*constants.trap_money_multiplier)
                                                 : static_cast<float>(*constants.funds_circle_multiplier - 1.0);
    }
    return result;
}
// A typed op's write: a value sets the mod's entry and marks it typed; nullopt clears it only when a typed op set it
// (a value the mod gave game.constants_set stays).
void ChronicleConstantWrite(std::string_view owner, std::string_view name, std::optional<double> value) {
    const auto field = std::ranges::find(kConstantFields, name, &decltype(kConstantFields)::value_type::first);
    if (field == kConstantFields.end()) return;
    const unsigned bit = 1u << (field - kConstantFields.begin());
    auto existing = std::ranges::find(g_constants, std::string(owner), &std::pair<std::string, Constants>::first);
    if (!value) {
        if (existing == g_constants.end() || (existing->second.typed & bit) == 0) return;
        existing->second.*(field->second) = std::nullopt;
        existing->second.typed &= ~bit;
        const Constants &c = existing->second;
        if (!c.lamb_wolf_threshold && !c.lamb_human_threshold && !c.funds_circle_multiplier && !c.trap_money_multiplier && !c.town_bgm_start_hour &&
            !c.fishing_bite_radius && !c.xiao_fp_height) {
            g_constants.erase(existing);
        }
        return;
    }
    if (existing == g_constants.end()) {
        if (g_constants.size() >= 64) return;
        g_constants.push_back({std::string(owner), Constants{}});
        existing = std::prev(g_constants.end());
    }
    existing->second.*(field->second) = value;
    existing->second.typed |= bit;
}
// The mod that loads after `owner` and holds `name`, or empty: a typed op of an earlier mod is refused then.
std::string ChronicleConstantLaterHolder(std::string_view owner, std::string_view name) {
    const auto field = std::ranges::find(kConstantFields, name, &decltype(kConstantFields)::value_type::first);
    if (field == kConstantFields.end()) return {};
    const int mine = ChronicleModLoadRank(owner);
    for (const auto &[holder, constants] : g_constants) {
        if (holder != owner && constants.*(field->second) && ChronicleModLoadRank(holder) > mine) return holder;
    }
    return {};
}
float ChronicleTownBgmSilentEnd(float retail) { return ChronicleTownBgmStartHour(retail); }
float ChronicleFishBiteDistance(float retail) { return ChronicleFishBiteRadius(retail); }
float ChronicleTownBgmStartHour(float retail) {
    return static_cast<float>(ConstantOf(&Constants::town_bgm_start_hour).value_or(retail));
}
float ChronicleFishBiteRadius(float retail) {
    return static_cast<float>(ConstantOf(&Constants::fishing_bite_radius).value_or(retail));
}
float ChronicleXiaoFpHeight(float retail) {
    return static_cast<float>(ConstantOf(&Constants::xiao_fp_height).value_or(retail));
}

int ChronicleWeaponRuntimeAttack(int chara, int slot, int item_no, int computed) {
    if (!g_weapon_runtime) return computed;
    if (g_weapon_runtime->chara != chara || g_weapon_runtime->slot != slot || g_weapon_runtime->item_no != item_no) {
        g_weapon_runtime.reset(); // the weapon changed: the live value goes with it
        return computed;
    }
    return g_weapon_runtime->attack;
}

void ChronicleWeaponRuntimeReset() { g_weapon_runtime.reset(); }

void MoonModNoteNativeItemUse(int item_no, int chara) {
    if (!SharedRuntime().Running()) return;
    SharedRuntime().QueueEvent("game.item_used", {{"id", "chronicle:item:" + std::to_string(item_no)}, {"item_no", item_no},
                                                  {"character", chara}, {"native", true}, {"frame", SharedRuntime().Frame()}});
}

} // namespace moonmod

namespace dc::game {

// game.save.written / game.save.loaded (E24): called by the native memory-card code once the file work succeeded.
void MoonModNoteSave(bool written, int file_no) {
    if (!written) moonmod::ChronicleSessionReset(); // another save is in: the old session's mod state goes
    if (!moonmod::SharedRuntime().Running()) return;
    moonmod::Json payload = {{"slot_id", nullptr}, {"slot_generation", nullptr}, {"autosave", false}};
    if (file_no == dc::save::kSaveSlotAutosave) {
        payload = {{"slot_id", "auto"}, {"slot_generation", nullptr}, {"autosave", true}}; // the engine's floor/town autosave
    } else if (file_no >= 0) {
        const std::uint64_t generation = dc::save::SaveSlotGeneration(file_no);
        if (generation != 0) payload = {{"slot_id", file_no + 1}, {"slot_generation", generation}, {"autosave", false}};
    }
    moonmod::SharedRuntime().QueueEvent(written ? "game.save.written" : "game.save.loaded", payload);
}

} // namespace dc::game
