#pragma once

#include "Components/World/UpdatePriority.h"
#include "Types/Types.h"

#include <array>
#include <cstddef>

namespace GameEngine::Components
{

// Generic hardware capability tier used to pick default update budgets without embedding
// product-specific names in core engine code. Platform-specific repositories may map
// hardware models onto these tiers directly.
enum class UpdateDeviceTier : uint8
{
    Mobile = 0,
    HandheldLow = 1,
    Handheld = 2,
    CompactDesktop = 3,
    Desktop = 4,
};

// Per-group hard caps, score thresholds, and tick dividers consumed by UpdateBudgetSystem.
struct UpdateGroupBudget
{
    uint32 MaxFull = 16u;
    uint32 MaxReduced = 32u;
    uint32 MaxMinimal = 64u;
    uint8 ReducedTickDivider = 2u;
    uint8 MinimalTickDivider = 4u;
    float32 ReducedScoreThreshold = 0.50f;
    float32 MinimalScoreThreshold = 0.20f;
    float32 DormantScoreThreshold = 0.05f;
};

// World singleton holding per-group update budgets and the monotonic staggered-tick frame counter.
struct UpdateBudget
{
    static constexpr size_t kGroupCount = static_cast<size_t>(UpdateBudgetGroup::Count);

    std::array<UpdateGroupBudget, kGroupCount> Groups{};
    uint32 FrameCounter = 0u;

    static constexpr UpdateBudget Default()
    {
        return Desktop();
    }

    static constexpr UpdateBudget Mobile()
    {
        UpdateBudget budget{};
        budget.Groups[static_cast<size_t>(UpdateBudgetGroup::General)] = {8u, 16u, 32u, 2u, 4u};
        budget.Groups[static_cast<size_t>(UpdateBudgetGroup::Character)] = {4u, 8u, 16u, 2u, 4u};
        budget.Groups[static_cast<size_t>(UpdateBudgetGroup::Ai)] = {6u, 12u, 24u, 2u, 4u};
        budget.Groups[static_cast<size_t>(UpdateBudgetGroup::Audio)] = {6u, 12u, 24u, 2u, 4u};
        budget.Groups[static_cast<size_t>(UpdateBudgetGroup::Effects)] = {6u, 12u, 24u, 2u, 4u};
        return budget;
    }

    static constexpr UpdateBudget HandheldLow()
    {
        UpdateBudget budget{};
        budget.Groups[static_cast<size_t>(UpdateBudgetGroup::General)] = {10u, 20u, 40u, 2u, 4u};
        budget.Groups[static_cast<size_t>(UpdateBudgetGroup::Character)] = {6u, 12u, 24u, 2u, 4u};
        budget.Groups[static_cast<size_t>(UpdateBudgetGroup::Ai)] = {8u, 16u, 32u, 2u, 4u};
        budget.Groups[static_cast<size_t>(UpdateBudgetGroup::Audio)] = {8u, 16u, 28u, 2u, 4u};
        budget.Groups[static_cast<size_t>(UpdateBudgetGroup::Effects)] = {8u, 16u, 32u, 2u, 4u};
        return budget;
    }

    static constexpr UpdateBudget Handheld()
    {
        UpdateBudget budget{};
        budget.Groups[static_cast<size_t>(UpdateBudgetGroup::General)] = {12u, 24u, 48u, 2u, 4u};
        budget.Groups[static_cast<size_t>(UpdateBudgetGroup::Character)] = {8u, 16u, 32u, 2u, 4u};
        budget.Groups[static_cast<size_t>(UpdateBudgetGroup::Ai)] = {12u, 24u, 48u, 2u, 4u};
        budget.Groups[static_cast<size_t>(UpdateBudgetGroup::Audio)] = {8u, 16u, 32u, 2u, 4u};
        budget.Groups[static_cast<size_t>(UpdateBudgetGroup::Effects)] = {12u, 24u, 48u, 2u, 4u};
        return budget;
    }

    static constexpr UpdateBudget CompactDesktop()
    {
        UpdateBudget budget{};
        budget.Groups[static_cast<size_t>(UpdateBudgetGroup::General)] = {16u, 32u, 64u, 2u, 4u};
        budget.Groups[static_cast<size_t>(UpdateBudgetGroup::Character)] = {12u, 24u, 48u, 2u, 4u};
        budget.Groups[static_cast<size_t>(UpdateBudgetGroup::Ai)] = {16u, 32u, 64u, 2u, 4u};
        budget.Groups[static_cast<size_t>(UpdateBudgetGroup::Audio)] = {12u, 24u, 48u, 2u, 4u};
        budget.Groups[static_cast<size_t>(UpdateBudgetGroup::Effects)] = {16u, 32u, 64u, 2u, 4u};
        return budget;
    }

    static constexpr UpdateBudget Desktop()
    {
        UpdateBudget budget{};
        budget.Groups[static_cast<size_t>(UpdateBudgetGroup::General)] = {24u, 48u, 96u, 2u, 4u};
        budget.Groups[static_cast<size_t>(UpdateBudgetGroup::Character)] = {20u, 40u, 80u, 2u, 4u};
        budget.Groups[static_cast<size_t>(UpdateBudgetGroup::Ai)] = {24u, 48u, 96u, 2u, 4u};
        budget.Groups[static_cast<size_t>(UpdateBudgetGroup::Audio)] = {16u, 32u, 64u, 2u, 4u};
        budget.Groups[static_cast<size_t>(UpdateBudgetGroup::Effects)] = {24u, 48u, 96u, 2u, 4u};
        return budget;
    }

    static constexpr UpdateBudget ForTier(UpdateDeviceTier tier)
    {
        switch (tier)
        {
        case UpdateDeviceTier::Mobile:
            return Mobile();
        case UpdateDeviceTier::HandheldLow:
            return HandheldLow();
        case UpdateDeviceTier::Handheld:
            return Handheld();
        case UpdateDeviceTier::CompactDesktop:
            return CompactDesktop();
        case UpdateDeviceTier::Desktop:
            return Desktop();
        }
        return Desktop();
    }

    /// Selects the default budget preset matching the active runtime device.
    static UpdateBudget ForCurrentDevice();
};

} // namespace GameEngine::Components
