#pragma once

/**
 * @file
 * The engine ops the Enhanced port asked for (plan/ENGINE_OPS.md): render.fov_scale_*, audio.se_mute_*,
 * items.attachment_give / attachments_bag / storage / definition_set, game.constants_*, weapons.element_set,
 * player.caps_*, player.weapon_runtime_*. The adapter hands them every call and every owner unload.
 */

#include <optional>
#include <string_view>

#include "moonmod/api.hpp"

namespace moonmod {

/**
 * Runs one of this file's ops; returns nullopt when operation is not one of them.
 */
std::optional<ApiCallResult> EngineOpsCall(std::string_view mod_id, const ApiOperationSpec &operation, const Json &args);

/**
 * Every capability path this file serves (for the adapter's capability ledger).
 */
std::span<const std::string_view> EngineOpsPaths();

/**
 * Releases everything a mod set through these ops (its FOV, mutes, constants, caps, item flags, weapon runtime).
 */
void EngineOpsOwnerUnloaded(std::string_view mod_id);

/**
 * Releases every owner's state (tests).
 */
void EngineOpsReset();

} // namespace moonmod
