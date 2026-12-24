#pragma once

#include "Types/Types.h"

#include <type_traits>

namespace GameEngine::Components
{

// Tier assigned by UpdateBudgetSystem from distance, view angle, priority bias, and per-group budgets.
// Higher enum values shed more CPU, animation, and AI work.
enum class UpdateTier : uint8
{
    Full = 0,
    Reduced = 1,
    Minimal = 2,
    Dormant = 3,
};

// Budget bucket that UpdateBudgetSystem ranks entities inside.
enum class UpdateBudgetGroup : uint8
{
    General = 0,
    Character = 1,
    Ai = 2,
    Audio = 3,
    Effects = 4,
    Count = 5,
};

// Computed output component written by UpdateBudgetSystem for entities carrying UpdateBudgetTarget.
// @ge-no-add  computed by UpdateBudgetSystem from UpdateBudgetTarget and active viewers
struct UpdatePriority
{
    // Normalized priority in [0, 1] after distance, offscreen penalty, and priority bias.
    float32 Score = 1.0f; // @ge-readonly
    // Zero-based rank inside the entity's group (0 = highest priority).
    uint32 GroupRank = 0u; // @ge-readonly
    // Assigned detail/update tier after budget caps and score thresholds.
    UpdateTier Tier = UpdateTier::Full; // @ge-readonly
    // Update divider for staggered consumers (1 = every frame, 0 = dormant).
    uint8 TickDivider = 1u; // @ge-readonly
    // True on frames where this entity should execute throttled work.
    bool DueThisFrame = true; // @ge-readonly
    uint8 Padding = 0u; // @ge-hidden
};

static_assert(std::is_trivially_copyable_v<UpdatePriority>,
              "UpdatePriority must be trivially copyable for ECS");
static_assert(std::is_standard_layout_v<UpdatePriority>,
              "UpdatePriority must be standard layout for ECS");

} // namespace GameEngine::Components
