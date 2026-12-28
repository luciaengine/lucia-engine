// SPDX-License-Identifier: MIT

#pragma once

#include "Animation/VatCrowdComponent.h"

#include "ECS/ECS.h"
#include "ECS/Systems.h"
#include "Mathematics/Vector4.h"
#include "Types/Types.h"

#include <cstddef>
#include <unordered_map>

namespace GameEngine::Animation
{

// Packs per-instance VAT playback parameters into `inst.custom0` matching vat_crowd.glsl:
//   custom0.x = phaseOffset   (resolved clip playback time in seconds, finite)
//   custom0.y = playbackSpeed (speed when playing, 0.0 when paused)
//   custom0.z = blendWeight   (1.0)
//   custom0.w = clipIndex     (float-encoded clip index)
[[nodiscard]] Mathematics::Vector4 PackVatCustom0(const Components::VatCrowd& crowd, float currentTime) noexcept;

// ECS system ticking per-entity Components::VatCrowd playback time and caching packed
// GPU custom0 vectors ready for instanced rendering submission.
class VatCrowdSystem : public ECS::ISystem
{
public:
    const char* GetName() const override { return "VatCrowdSystem"; }
    bool RequiresExclusiveUpdate() const override { return true; }
    void Update(ECS::World& world, float32 deltaTime) override;

    void Reset();

    [[nodiscard]] float GetEntityTime(ECS::EntityHandle entity) const;
    [[nodiscard]] bool TryGetPackedCustom0(ECS::EntityHandle entity, Mathematics::Vector4& outCustom0) const;
    [[nodiscard]] std::size_t GetTrackedEntityCount() const noexcept { return m_States.size(); }
    [[nodiscard]] const std::unordered_map<ECS::EntityHandle, Mathematics::Vector4, ECS::EntityHandleHash>&
    GetPackedCustom0Map() const noexcept
    {
        return m_PackedCustom0;
    }

private:
    struct EntityPlaybackState
    {
        float CurrentTime = 0.0f;
        uint64 LastSeenFrame = 0u;
    };

    std::unordered_map<ECS::EntityHandle, EntityPlaybackState, ECS::EntityHandleHash> m_States;
    std::unordered_map<ECS::EntityHandle, Mathematics::Vector4, ECS::EntityHandleHash> m_PackedCustom0;
    uint64 m_FrameIndex = 0u;
};

} // namespace GameEngine::Animation
