#pragma once

#include "AI/PerceptionSystem.h"
#include "ECS/ECS.h"
#include "Mathematics/Vector3.h"
#include "Types/Types.h"

#include <type_traits>

namespace GameEngine::Components
{

/// Per-entity sight, hearing, and awareness state driven by AIECS::AiPerceptionSystem.
/// Entities with a WorldTransform can act as observers (IsObserver) and/or detectable targets (IsDetectable).
struct AiPerceptionComponent
{
    uint32 Team = 0u;
    float32 Visibility = 1.0f;
    bool IsObserver = true;
    bool IsDetectable = true;
    /// Optional override for the observer's forward direction (zero derives forward from WorldTransform +Z).
    Mathematics::Vector3 ForwardOverride{0.0f, 0.0f, 0.0f};
    /// Vertical offset added to WorldTransform position when evaluating sight and hearing.
    float32 EyeHeightOffset = 0.0f;
    /// Optional group entity with AiGroup whose RecordStore receives sighting and hearing memory updates.
    ECS::EntityHandle MemoryGroup;
    /// RecordStore::Sighting::Kind written for visual sightings.
    uint16 SightRecordKind = 1u;
    /// RecordStore::Sighting::Kind written for acoustic detections.
    uint16 HearingRecordKind = 2u;
    /// Tuning parameters for sight cone, hearing range, awareness gain, and decay.
    AI::PerceptionConfig Config;

    // Runtime output updated by AiPerceptionSystem.
    AI::AwarenessLevel Level = AI::AwarenessLevel::Unaware;
    float32 Awareness = 0.0f;
    float32 TimeSinceLastStimulus = 0.0f;
    float32 LastSightStrength = 0.0f;
    float32 LastHearingStrength = 0.0f;
    ECS::EntityHandle LastStimulusSource;
    Mathematics::Vector3 LastKnownPosition{0.0f, 0.0f, 0.0f};
    bool HasLineOfSight = false;
    bool HeardStimulusThisStep = false;
};

static_assert(std::is_trivially_copyable_v<AiPerceptionComponent>);

} // namespace GameEngine::Components
