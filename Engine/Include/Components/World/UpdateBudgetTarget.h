#pragma once

#include "Components/World/UpdatePriority.h"
#include "Types/Types.h"

#include <type_traits>

namespace GameEngine::Components
{

// Authoring input declaring that an entity participates in centralized update-budget ranking.
// Gameplay systems raise PriorityBias for bosses, quest targets, or active speakers instead of
// registering callbacks or overriding distance cliffs directly.
struct UpdateBudgetTarget
{
    // @ge-tooltip Budget group used when ranking this entity against peers.
    UpdateBudgetGroup Group = UpdateBudgetGroup::General;
    // @ge-tooltip Disable offscreen penalty so important entities stay responsive behind the camera.
    bool KeepImportantOffscreen = false;
    // @ge-tooltip Force a fixed tier regardless of distance, visibility, or group budgets.
    bool OverrideEnabled = false;
    // @ge-tooltip Tier used when OverrideEnabled is active.
    UpdateTier ForcedTier = UpdateTier::Full;
    // @ge-tooltip Additive priority offset applied before ranking (higher values promote the entity).
    float32 PriorityBias = 0.0f;
    // @ge-tooltip Distance in meters at which the distance priority term reaches zero.
    float32 MaxDistance = 150.0f; // @ge-range 1 10000
    // @ge-tooltip Fractional attenuation applied when the entity sits behind every active camera.
    float32 OffscreenPenalty = 0.35f; // @ge-range 0 1
};

static_assert(std::is_trivially_copyable_v<UpdateBudgetTarget>,
              "UpdateBudgetTarget must be trivially copyable for ECS");
static_assert(std::is_standard_layout_v<UpdateBudgetTarget>,
              "UpdateBudgetTarget must be standard layout for ECS");

} // namespace GameEngine::Components
