#include "Engine/World/UpdateBudgetSystem.h"

#include "Components/Rendering/Camera.h"
#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "ECS/Entity.h"
#include "ECS/Query.h"
#include "ECS/World.h"
#include "JobSystem/ParallelAlgorithms.h"
#include "Mathematics/Interpolation.h"
#include "Mathematics/Vector3.h"
#include "Mathematics/WorldPosition.h"
#include "Platform/DeviceScriptApi.h"
#include "Platform/Display.h"

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace GameEngine::Engine::WorldSystems
{

namespace
{

constexpr size_t kParallelScoreThreshold = 64u;
constexpr size_t kEntriesPerJob = 64u;
constexpr float64 kMinValidDistance = 1e-4;
constexpr float32 kMinMaxDistance = 0.001f;

size_t GroupIndex(Components::UpdateBudgetGroup group)
{
    const size_t raw = static_cast<size_t>(group);
    return raw < Components::UpdateBudget::kGroupCount ? raw : 0u;
}

Mathematics::Vector3 ExtractForward(const Mathematics::Matrix3x3& basis)
{
    const Mathematics::Vector3 raw{basis[2].x, basis[2].y, basis[2].z};
    const float32 lengthSq = raw.LengthSquared();
    if (lengthSq <= 1e-8f || !std::isfinite(lengthSq))
        return Mathematics::Vector3{0.0f, 0.0f, 1.0f};
    return raw * (1.0f / std::sqrt(lengthSq));
}

Components::UpdateTier EvaluateBudgetTier(uint32 rank, const Components::UpdateGroupBudget& budget)
{
    if (rank < budget.MaxFull)
        return Components::UpdateTier::Full;
    if (rank < budget.MaxFull + budget.MaxReduced)
        return Components::UpdateTier::Reduced;
    if (rank < budget.MaxFull + budget.MaxReduced + budget.MaxMinimal)
        return Components::UpdateTier::Minimal;
    return Components::UpdateTier::Dormant;
}

Components::UpdateTier EvaluateScoreTier(float32 score, const Components::UpdateGroupBudget& budget)
{
    if (score >= budget.ReducedScoreThreshold)
        return Components::UpdateTier::Full;
    if (score >= budget.MinimalScoreThreshold)
        return Components::UpdateTier::Reduced;
    if (score >= budget.DormantScoreThreshold)
        return Components::UpdateTier::Minimal;
    return Components::UpdateTier::Dormant;
}

uint8 DividerForTier(Components::UpdateTier tier, const Components::UpdateGroupBudget& budget)
{
    switch (tier)
    {
    case Components::UpdateTier::Full:
        return 1u;
    case Components::UpdateTier::Reduced:
        return std::max<uint8>(1u, budget.ReducedTickDivider);
    case Components::UpdateTier::Minimal:
        return std::max<uint8>(1u, budget.MinimalTickDivider);
    case Components::UpdateTier::Dormant:
        return 0u;
    }
    return 1u;
}

Components::UpdateTier SanitizeTier(Components::UpdateTier tier)
{
    switch (tier)
    {
    case Components::UpdateTier::Full:
    case Components::UpdateTier::Reduced:
    case Components::UpdateTier::Minimal:
    case Components::UpdateTier::Dormant:
        return tier;
    }
    return Components::UpdateTier::Full;
}

} // namespace
} // namespace GameEngine::Engine::WorldSystems

namespace GameEngine::Components
{

UpdateBudget UpdateBudget::ForCurrentDevice()
{
#if defined(GE_PLATFORM_MOBILE)
    return Mobile();
#elif defined(PLATFORM_STEAMDECK)
    return Handheld();
#else
    const Platform::DeviceModel model = Platform::Script::GetModel();
    if (model == Platform::DeviceModel::SteamDeck || Platform::IsSteamDeckSession())
        return Handheld();
    if (model == Platform::DeviceModel::SteamMachine)
        return CompactDesktop();
    return Desktop();
#endif
}

} // namespace GameEngine::Components

namespace GameEngine::Engine::WorldSystems
{

void UpdateBudgetSystem::Update(ECS::World& world, float32)
{
    Components::UpdateBudget* budget = world.GetSingleton<Components::UpdateBudget>();
    if (budget == nullptr)
    {
        world.SetSingleton(Components::UpdateBudget::ForCurrentDevice());
        budget = world.GetSingleton<Components::UpdateBudget>();
    }
    const uint32 frameCounter = budget->FrameCounter++;

    m_Viewers.clear();
    world
        .Query<ECS::Read<Components::Camera>, ECS::Read<Components::Transform>,
               ECS::Optional<Components::WorldTransform>>()
        .Without<ECS::Disabled, ECS::DisabledInHierarchy>()
        .Each(
            [this](const Components::Camera& camera, const Components::Transform& transform,
                   const Components::WorldTransform* worldTransform)
            {
                if (camera.WorldDrawingPaused)
                    return;
                const bool hasWorldPose = worldTransform != nullptr && worldTransform->HoldsPose(true);
                const Mathematics::WorldPosition pos =
                    hasWorldPose ? worldTransform->Position : transform.Position;
                const Mathematics::Matrix3x3& basis =
                    hasWorldPose ? worldTransform->Basis : transform.Basis;
                m_Viewers.push_back(Viewer{pos, ExtractForward(basis)});
            });

    m_Missing.clear();
    world.Query<ECS::Read<Components::UpdateBudgetTarget>>()
        .Without<Components::UpdatePriority>()
        .Each([this](ECS::EntityHandle entity, const Components::UpdateBudgetTarget&)
              { m_Missing.push_back(entity); });
    for (const ECS::EntityHandle entity : m_Missing)
        world.AddComponentImmediate(entity, Components::UpdatePriority{});

    m_Entries.clear();
    for (auto& bucket : m_Buckets)
        bucket.clear();

    world
        .Query<ECS::Read<Components::UpdateBudgetTarget>, ECS::Read<Components::UpdatePriority>,
               ECS::Read<Components::Transform>, ECS::Optional<Components::WorldTransform>>()
        .Without<ECS::Disabled, ECS::DisabledInHierarchy>()
        .Each(
            [this](ECS::EntityHandle entity, const Components::UpdateBudgetTarget& target,
                   const Components::UpdatePriority&, const Components::Transform& transform,
                   const Components::WorldTransform* worldTransform)
            {
                const bool hasWorldPose = worldTransform != nullptr && worldTransform->HoldsPose(true);
                const Mathematics::WorldPosition pos =
                    hasWorldPose ? worldTransform->Position : transform.Position;
                const size_t entryIndex = m_Entries.size();
                m_Entries.push_back(Entry{entity, target, pos, 1.0f, 1.0f});
                m_Buckets[GroupIndex(target.Group)].push_back(entryIndex);
            });

    if (m_Entries.empty())
        return;

    const bool hasViewers = !m_Viewers.empty();
    auto scoreRange = [this, hasViewers](size_t begin, size_t end)
    {
        for (size_t index = begin; index < end; ++index)
        {
            Entry& entry = m_Entries[index];
            float32 bestViewerScore = hasViewers ? 0.0f : 1.0f;
            if (hasViewers)
            {
                const float64 maxDistance = static_cast<float64>(std::max(kMinMaxDistance, entry.Target.MaxDistance));
                const float32 offscreenPenalty = Math::Clamp01(entry.Target.OffscreenPenalty);
                for (const Viewer& viewer : m_Viewers)
                {
                    const Mathematics::Vector3F64 offset = entry.Position.ExactOffsetFrom(viewer.Position);
                    const float64 distSq =
                        offset.X * offset.X + offset.Y * offset.Y + offset.Z * offset.Z;
                    const float64 distance = std::sqrt(distSq);
                    float32 score = Math::Clamp01(
                        1.0f - static_cast<float32>(distance / maxDistance));
                    if (score > 0.0f && distance > kMinValidDistance && !entry.Target.KeepImportantOffscreen)
                    {
                        const float64 invDist = 1.0 / distance;
                        const float64 forwardDot =
                            (offset.X * static_cast<float64>(viewer.Forward.x) +
                             offset.Y * static_cast<float64>(viewer.Forward.y) +
                             offset.Z * static_cast<float64>(viewer.Forward.z)) *
                            invDist;
                        if (forwardDot < 0.0)
                        {
                            score *= 1.0f - offscreenPenalty * static_cast<float32>(-forwardDot);
                        }
                    }
                    if (score > bestViewerScore)
                        bestViewerScore = score;
                }
            }
            const float32 bias = std::isfinite(entry.Target.PriorityBias) ? entry.Target.PriorityBias : 0.0f;
            entry.SortScore = bestViewerScore + bias;
            entry.ClampedScore = Math::Clamp01(entry.SortScore);
        }
    };

    if (m_Entries.size() >= kParallelScoreThreshold)
    {
        JobSystem::ParallelFor(world.GetJobSystem(), m_Entries.size(), scoreRange, kEntriesPerJob);
    }
    else
    {
        scoreRange(0u, m_Entries.size());
    }

    for (size_t groupIdx = 0u; groupIdx < m_Buckets.size(); ++groupIdx)
    {
        std::vector<size_t>& bucket = m_Buckets[groupIdx];
        if (bucket.empty())
            continue;

        std::sort(bucket.begin(), bucket.end(),
                  [this](size_t leftIndex, size_t rightIndex)
                  {
                      const Entry& left = m_Entries[leftIndex];
                      const Entry& right = m_Entries[rightIndex];
                      if (left.SortScore != right.SortScore)
                          return left.SortScore > right.SortScore;
                      return left.Entity.Index < right.Entity.Index;
                  });

        const Components::UpdateGroupBudget& groupBudget = budget->Groups[groupIdx];
        for (size_t rank = 0u; rank < bucket.size(); ++rank)
        {
            const Entry& entry = m_Entries[bucket[rank]];
            Components::UpdateTier tier = Components::UpdateTier::Full;
            if (entry.Target.OverrideEnabled)
            {
                tier = SanitizeTier(entry.Target.ForcedTier);
            }
            else
            {
                const Components::UpdateTier budgetTier =
                    EvaluateBudgetTier(static_cast<uint32>(rank), groupBudget);
                tier = budgetTier;
                if (hasViewers)
                {
                    const Components::UpdateTier scoreTier =
                        EvaluateScoreTier(entry.SortScore, groupBudget);
                    if (static_cast<uint8>(scoreTier) > static_cast<uint8>(tier))
                        tier = scoreTier;
                }
            }

            const uint8 divider = DividerForTier(tier, groupBudget);
            const bool due =
                tier != Components::UpdateTier::Dormant &&
                ((frameCounter + entry.Entity.Index) % static_cast<uint32>(divider)) == 0u;

            if (Components::UpdatePriority* out =
                    world.GetComponentForWrite<Components::UpdatePriority>(entry.Entity))
            {
                out->Score = entry.ClampedScore;
                out->GroupRank = static_cast<uint32>(rank);
                out->Tier = tier;
                out->TickDivider = divider;
                out->DueThisFrame = due;
            }
        }
    }
}

} // namespace GameEngine::Engine::WorldSystems
