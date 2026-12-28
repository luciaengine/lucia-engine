// SPDX-License-Identifier: MIT

#include "Animation/VatCrowdSystem.h"

#include "ECS/World.h"

#include <algorithm>
#include <cmath>

namespace GameEngine::Animation
{
namespace
{

float SanitizeFinite(float value, float fallback = 0.0f) noexcept
{
    return std::isfinite(value) ? value : fallback;
}

float ComputeClipDuration(const Components::VatCrowd& crowd) noexcept
{
    const float fps = SanitizeFinite(crowd.fps, 30.0f);
    if (crowd.frameCount <= 1u || fps <= 0.0f)
        return 0.0f;
    return static_cast<float>(crowd.frameCount) / fps;
}

float WrapOrClampTime(float timeSec, float durationSec, bool looping) noexcept
{
    if (durationSec <= 0.0f)
        return 0.0f;
    if (looping)
    {
        float wrapped = std::fmod(timeSec, durationSec);
        if (wrapped < 0.0f)
            wrapped += durationSec;
        return wrapped;
    }
    return std::clamp(timeSec, 0.0f, durationSec);
}

} // namespace

Mathematics::Vector4 PackVatCustom0(const Components::VatCrowd& crowd, float currentTime) noexcept
{
    const float duration = ComputeClipDuration(crowd);
    const float safeTime = SanitizeFinite(currentTime, 0.0f);
    const float safeOffset = SanitizeFinite(crowd.timeOffset, 0.0f);
    const float resolvedPhase = duration > 0.0f
        ? WrapOrClampTime(safeTime + safeOffset, duration, crowd.looping)
        : (safeTime + safeOffset);
    const float playbackSpeed = crowd.playing ? SanitizeFinite(crowd.speed, 1.0f) : 0.0f;

    return Mathematics::Vector4(
        resolvedPhase,
        playbackSpeed,
        1.0f,
        static_cast<float>(crowd.clipIndex));
}

void VatCrowdSystem::Reset()
{
    m_States.clear();
    m_PackedCustom0.clear();
    m_FrameIndex = 0u;
}

void VatCrowdSystem::Update(ECS::World& world, float32 deltaTime)
{
    ++m_FrameIndex;
    const float safeDt = (std::isfinite(deltaTime) && deltaTime > 0.0f) ? deltaTime : 0.0f;

    world.Query<ECS::Read<Components::VatCrowd>>().Each(
        [&](ECS::EntityHandle entity, const Components::VatCrowd& crowd)
        {
            auto [it, inserted] = m_States.emplace(entity, EntityPlaybackState{
                .CurrentTime = 0.0f,
                .LastSeenFrame = m_FrameIndex,
            });
            it->second.LastSeenFrame = m_FrameIndex;

            const float duration = ComputeClipDuration(crowd);
            if (!inserted && crowd.playing && safeDt > 0.0f)
            {
                const float speed = SanitizeFinite(crowd.speed, 1.0f);
                const float nextTime = it->second.CurrentTime + safeDt * speed;
                it->second.CurrentTime = duration > 0.0f
                    ? WrapOrClampTime(nextTime, duration, crowd.looping)
                    : std::max(0.0f, nextTime);
            }
            else if (duration > 0.0f)
            {
                it->second.CurrentTime = WrapOrClampTime(it->second.CurrentTime, duration, crowd.looping);
            }

            m_PackedCustom0[entity] = PackVatCustom0(crowd, it->second.CurrentTime);
        });

    for (auto it = m_States.begin(); it != m_States.end();)
    {
        if (it->second.LastSeenFrame != m_FrameIndex)
        {
            m_PackedCustom0.erase(it->first);
            it = m_States.erase(it);
        }
        else
        {
            ++it;
        }
    }
}

float VatCrowdSystem::GetEntityTime(ECS::EntityHandle entity) const
{
    const auto it = m_States.find(entity);
    return (it != m_States.end()) ? it->second.CurrentTime : 0.0f;
}

bool VatCrowdSystem::TryGetPackedCustom0(ECS::EntityHandle entity, Mathematics::Vector4& outCustom0) const
{
    const auto it = m_PackedCustom0.find(entity);
    if (it == m_PackedCustom0.end())
        return false;
    outCustom0 = it->second;
    return true;
}

} // namespace GameEngine::Animation
