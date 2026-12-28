#pragma once

#include "AI/SmartObjectRegistry.h"
#include "Mathematics/Vector3.h"
#include "Types/Types.h"

#include <array>
#include <type_traits>

namespace GameEngine::Components
{

/// Trivially copyable authoring config for one typed interaction slot on an AiSmartObjectComponent.
struct AiSmartObjectSlotConfig
{
    static constexpr uint32 kMaxTags = 4u;

    uint32 SlotType = 0u;
    Mathematics::Vector3 LocalOffset{0.0f, 0.0f, 0.0f};
    Mathematics::Vector3 LocalFacing{0.0f, 0.0f, 1.0f};
    /// Required StringId tags an actor must possess to use this slot.
    std::array<uint64, kMaxTags> InteractionTags{};
    uint8 TagCount = 0u;
    float32 EntryCooldownSeconds = 0.0f;
    float32 ReservationTimeoutSeconds = 10.0f;
    float32 MaxUseDurationSeconds = 0.0f;
    float32 Priority = 0.0f;
};

/// Declares an entity as a world interaction object managed by AIECS::AiSmartObjectSystem.
/// Removed or destroyed entities are unregistered deterministically via RegisterAiWorldHooks.
struct AiSmartObjectComponent
{
    static constexpr uint32 kMaxSlots = 8u;
    static constexpr uint32 kMaxObjectTags = 4u;

    std::array<AiSmartObjectSlotConfig, kMaxSlots> Slots{};
    uint8 SlotCount = 0u;
    std::array<uint64, kMaxObjectTags> ObjectTags{};
    uint8 ObjectTagCount = 0u;
    bool Enabled = true;

    // Runtime registration fields maintained by AiSmartObjectSystem.
    uint64 RuntimeObjectId = 0u;
    uint64 RegisteredWorldId = 0u;
};

/// Tracks an actor's smart object capability tags and active slot reservation for automatic cleanup on destruction.
struct AiSmartObjectAgentComponent
{
    static constexpr uint32 kMaxActorTags = 8u;

    std::array<uint64, kMaxActorTags> ActorTags{};
    uint8 TagCount = 0u;
    AI::SmartObjectSlotHandle ClaimedSlot;
    bool UsingSlot = false;
};

static_assert(std::is_trivially_copyable_v<AiSmartObjectSlotConfig>);
static_assert(std::is_trivially_copyable_v<AiSmartObjectComponent>);
static_assert(std::is_trivially_copyable_v<AiSmartObjectAgentComponent>);

} // namespace GameEngine::Components
