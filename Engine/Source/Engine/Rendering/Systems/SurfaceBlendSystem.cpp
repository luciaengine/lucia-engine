#include "ECSModules/Rendering/Systems/SurfaceBlendSystem.h"

#include "Components/Animation/AnimatorRef.h"
#include "Components/Animation/SkeletonRef.h"
#include "Components/Rendering/ForestStand.h"
#include "Components/Rendering/LocalBounds.h"
#include "Components/Rendering/MeshGPUData.h"
#include "Components/Rendering/MeshRenderer.h"
#include "Components/Rendering/SkinnedMeshRenderer.h"
#include "Components/Rendering/SurfaceBlend.h"
#include "Components/Terrain/Terrain.h"
#include "Components/Transform.h"
#include "ECS/Component/ComponentRegistry.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "Engine/Rendering/ExternalProceduralProviders.h"
#include "Engine/Rendering/PostProcessSettings.h"
#include "Engine/Rendering/RenderServices.h"

#include <algorithm>
#include <cmath>

namespace GameEngine::Engine::Renderer
{
namespace
{

uint64 HashSettings(const SurfaceBlendSettings& s)
{
    uint64 h = 14695981039346656037ull;
    auto mixVal = [&](const auto& v) {
        const auto* p = reinterpret_cast<const uint8_t*>(&v);
        for (size_t i = 0; i < sizeof(v); ++i)
        {
            h ^= p[i];
            h *= 1099511628211ull;
        }
    };
    mixVal(s.Enabled);
    mixVal(s.BlendStrength);
    mixVal(s.BlendAllMeshesByDefault);
    mixVal(s.AutoBlendPlacedAssetsOnTerrain);
    mixVal(s.AutoBlendTerrain);
    mixVal(s.AutoBlendTreesAndFoliage);
    mixVal(s.AutoBlendRocksAndStaticProps);
    mixVal(s.ExcludeCharactersAndDynamicActors);
    mixVal(s.AutoTerrainPreset);
    mixVal(s.AutoLargeAssetPreset);
    mixVal(s.AutoSmallPropPreset);
    mixVal(s.AutoLargeAssetThresholdMeters);
    mixVal(s.PresetRadiusMeters);
    mixVal(s.PresetSoftness);
    mixVal(s.NoiseAmplitude);
    mixVal(s.NoiseScale);
    mixVal(s.UseWorldSpaceNoise);
    mixVal(s.DitheredBlend);
    mixVal(s.Quality);
    mixVal(s.DebugMode);
    return h;
}

struct WorldCacheEntry
{
    uint64 WorldId = 0;
    uint64 Epoch = 0;
    size_t Structure = 0;
    uint64 SettingsHash = 0;
    ECS::ChangeGate MeshGate{};
    ECS::ChangeGate SbGate{};
    bool Valid = false;
};

WorldCacheEntry& CacheForWorld(uint64 worldId)
{
    static thread_local std::vector<WorldCacheEntry> entries;
    for (auto& e : entries)
        if (e.WorldId == worldId)
            return e;
    entries.push_back({worldId});
    return entries.back();
}

float ResolveWorldBoundingRadius(const Components::WorldTransform& transform, const Components::LocalBounds* bounds)
{
    const glm::mat3& m = transform.Basis.GetGLM();
    const float sx = glm::length(m[0]);
    const float sy = glm::length(m[1]);
    const float sz = glm::length(m[2]);
    const float maxScale = std::max({sx, sy, sz, 1e-4f});
    if (bounds)
    {
        const float localR = std::max(bounds->Box.Radius(), 0.0f);
        if (localR > 0.0f)
            return localR * maxScale;
    }
    return 0.5f * maxScale;
}

bool HasDynamicPhysicsOrCharacterComponent(ECS::World& world, ECS::EntityHandle entity,
                                           ECS::ComponentTypeId characterControllerType,
                                           ECS::ComponentTypeId physicsBodyType)
{
    if (characterControllerType != 0u && world.HasComponent(entity, characterControllerType))
        return true;
    if (physicsBodyType != 0u && world.HasComponent(entity, physicsBodyType))
        return true;
    return false;
}

} // namespace

SurfaceBlendWorldState SurfaceBlendSystem::ResolveWorld(ECS::World& world, const SurfaceBlendSettings& settings)
{
    SurfaceBlendWorldState state{};

    // Pass 1: Detect terrains (supports multiple overlapping terrains with unique IDs).
    world.Query<ECS::Read<Components::Terrain>>()
        .Without<ECS::Disabled>()
        .Each([&](ECS::EntityHandle entity, const Components::Terrain&) {
            state.HasTerrain = true;
            ++state.TerrainEntityCount;
            const auto* explicitSb = world.GetComponent<Components::SurfaceBlend>(entity);
            if (explicitSb)
                state.HasExplicitSurfaceBlend = true;

            AutoBlendEntityHints hints{};
            hints.IsTerrain = true;
            const ResolvedEntitySurfaceBlend resolved =
                ResolveEntitySurfaceBlend(explicitSb, hints, settings, /*worldHasTerrain=*/true);
            const uint16_t surfId = DeterministicSurfaceBlendId(entity.Bits());
            const uint32_t packed =
                PackSurfaceBlendId(surfId, resolved.Preset, resolved.EffectiveGroupMask, resolved.CustomRadiusMeters);
            state.TerrainPackedIds.InsertOrAssign(entity.Bits(), packed);
            if (state.PrimaryTerrainPackedId == 0u && packed != 0u)
                state.PrimaryTerrainPackedId = packed;
            if (resolved.Preset != Components::SurfaceBlendPreset::None && resolved.EffectiveGroupMask != 0u)
            {
                state.HasActiveBlendEntities = true;
                ++state.ActiveEntityCount;
            }
        });

    // Check explicit SurfaceBlend components on any entity (including non-mesh/particle/terrain entities).
    const bool hasExplicitAny = world.Query<ECS::Read<Components::SurfaceBlend>>().Without<ECS::Disabled>().Count() > 0;
    if (hasExplicitAny)
        state.HasExplicitSurfaceBlend = true;

    const bool hasForest = world.Query<ECS::Read<Components::ForestStand>>().Without<ECS::Disabled>().Count() > 0;
    if (hasForest && settings.AutoBlendPlacedAssetsOnTerrain && settings.AutoBlendTreesAndFoliage && state.HasTerrain)
    {
        state.ForestDefaultPreset = static_cast<uint32_t>(settings.AutoLargeAssetPreset);
        state.ForestDefaultGroupMask = Components::SurfaceBlend::kEnvironmentGroupMask;
        state.HasActiveBlendEntities = true;
    }

    const bool shouldPopulateInstances =
        settings.IsEffectivelyActive() &&
        (state.HasExplicitSurfaceBlend || settings.BlendAllMeshesByDefault ||
         (settings.AutoBlendPlacedAssetsOnTerrain && state.HasTerrain) ||
         settings.DebugMode != Components::SurfaceBlendDebugMode::Off);
    if (!shouldPopulateInstances)
        return state;

    const auto characterControllerType = ECS::ComponentRegistry::FindByName("CharacterController");
    const auto physicsBodyType = ECS::ComponentRegistry::FindByName("PhysicsBody");

    // Pass 2: Resolve packed R32_UINT SurfaceBlendId per GPUScene instance slot.
    world.Query<ECS::Read<Components::MeshRenderer>, ECS::Read<Components::MeshGPUData>,
                ECS::Read<Components::WorldTransform>>()
        .Without<ECS::Disabled>()
        .Each([&](ECS::EntityHandle entity, const Components::MeshRenderer&,
                  const Components::MeshGPUData& meshGpu, const Components::WorldTransform& transform) {
            if (meshGpu.instanceIndex == 0xFFFFFFFFu)
                return;

            const auto* explicitSb = world.GetComponent<Components::SurfaceBlend>(entity);
            if (explicitSb && explicitSb->ExcludeFromAutoBlend && !explicitSb->Enabled)
            {
                if (meshGpu.instanceIndex >= state.InstancePackedIds.size())
                    state.InstancePackedIds.resize(static_cast<size_t>(meshGpu.instanceIndex) + 1u, 0u);
                state.InstancePackedIds[meshGpu.instanceIndex] =
                    PackSurfaceBlendId(DeterministicSurfaceBlendId(entity.Bits()), Components::SurfaceBlendPreset::None,
                                       0u, 0.0f);
                return;
            }

            AutoBlendEntityHints hints{};
            hints.IsTerrain = world.HasComponent<Components::Terrain>(entity);
            hints.IsTreeOrFoliage = world.HasComponent<Components::ForestStand>(entity);
            hints.IsSkinnedOrCharacter = world.HasComponent<Components::SkinnedMeshRenderer>(entity) ||
                                         world.HasComponent<Components::SkeletonRef>(entity) ||
                                         world.HasComponent<Components::AnimatorRef>(entity);
            hints.IsDynamicActor =
                HasDynamicPhysicsOrCharacterComponent(world, entity, characterControllerType, physicsBodyType);
            hints.WorldBoundingRadiusMeters =
                ResolveWorldBoundingRadius(transform, world.GetComponent<Components::LocalBounds>(entity));

            const bool useExplicit = explicitSb != nullptr &&
                                     !(explicitSb->ExcludeFromAutoBlend &&
                                       explicitSb->Preset == Components::SurfaceBlendPreset::None);
            ResolvedEntitySurfaceBlend resolved{};
            if (explicitSb && explicitSb->ExcludeFromAutoBlend && !explicitSb->Enabled)
            {
                resolved = {};
            }
            else if (explicitSb && explicitSb->ExcludeFromAutoBlend)
            {
                resolved = ResolveEntitySurfaceBlend(explicitSb, hints, settings, false);
            }
            else
            {
                resolved = ResolveEntitySurfaceBlend(useExplicit ? explicitSb : nullptr, hints, settings,
                                                     state.HasTerrain);
            }

            const uint16_t surfId = DeterministicSurfaceBlendId(entity.Bits());
            const uint32_t packed =
                PackSurfaceBlendId(surfId, resolved.Preset, resolved.EffectiveGroupMask, resolved.CustomRadiusMeters);

            if (meshGpu.instanceIndex >= state.InstancePackedIds.size())
                state.InstancePackedIds.resize(static_cast<size_t>(meshGpu.instanceIndex) + 1u, 0u);
            state.InstancePackedIds[meshGpu.instanceIndex] = packed;

            if (resolved.Preset != Components::SurfaceBlendPreset::None && resolved.EffectiveGroupMask != 0u)
            {
                state.HasActiveBlendEntities = true;
                ++state.ActiveEntityCount;
            }
        });

    // Pass 3: Resolve packed SurfaceBlendIds for procedural GPU instances (e.g. ProcThreeTree).
    std::vector<ExternalSurfaceBlendInstance> externalInstances;
    CollectExternalSurfaceBlendInstances(world, externalInstances);
    for (const ExternalSurfaceBlendInstance& ext : externalInstances)
    {
        if (!ext.Entity.IsValid() || !world.IsValid(ext.Entity) || ext.GpuInstanceIndex == 0xFFFFFFFFu)
            continue;
        const auto* explicitSb = world.GetComponent<Components::SurfaceBlend>(ext.Entity);
        if (explicitSb && explicitSb->ExcludeFromAutoBlend && !explicitSb->Enabled)
        {
            if (ext.GpuInstanceIndex >= state.InstancePackedIds.size())
                state.InstancePackedIds.resize(static_cast<size_t>(ext.GpuInstanceIndex) + 1u, 0u);
            state.InstancePackedIds[ext.GpuInstanceIndex] =
                PackSurfaceBlendId(DeterministicSurfaceBlendId(ext.Entity.Bits()),
                                   Components::SurfaceBlendPreset::None, 0u, 0.0f);
            continue;
        }
        AutoBlendEntityHints hints{};
        hints.IsTreeOrFoliage = ext.IsTreeOrFoliage;
        hints.WorldBoundingRadiusMeters = std::max(ext.WorldBoundingRadiusMeters, 0.1f);
        const bool useExplicit = explicitSb != nullptr &&
                                 !(explicitSb->ExcludeFromAutoBlend &&
                                   explicitSb->Preset == Components::SurfaceBlendPreset::None);
        ResolvedEntitySurfaceBlend resolved{};
        if (explicitSb && explicitSb->ExcludeFromAutoBlend)
            resolved = ResolveEntitySurfaceBlend(explicitSb, hints, settings, false);
        else
            resolved = ResolveEntitySurfaceBlend(useExplicit ? explicitSb : nullptr, hints, settings,
                                                 state.HasTerrain);
        const uint16_t surfId = DeterministicSurfaceBlendId(ext.Entity.Bits());
        const uint32_t packed =
            PackSurfaceBlendId(surfId, resolved.Preset, resolved.EffectiveGroupMask, resolved.CustomRadiusMeters);
        if (ext.GpuInstanceIndex >= state.InstancePackedIds.size())
            state.InstancePackedIds.resize(static_cast<size_t>(ext.GpuInstanceIndex) + 1u, 0u);
        state.InstancePackedIds[ext.GpuInstanceIndex] = packed;
        if (resolved.Preset != Components::SurfaceBlendPreset::None && resolved.EffectiveGroupMask != 0u)
        {
            state.HasActiveBlendEntities = true;
            ++state.ActiveEntityCount;
        }
    }

    return state;
}

void SurfaceBlendSystem::Update(ECS::World& world, float32)
{
    if (!m_Services)
        return;

    auto& feature = m_Services->EnsureFeature<SurfaceBlendFeature>();
    const PostProcessSettings worldPP = m_Services->GetWorldPostProcessSettings(world.GetWorldId());
    const SurfaceBlendSettings effective = feature.ResolveEffectiveSettings(worldPP);
    const uint64 worldId = world.GetWorldId();
    const uint64 epoch = world.GetEntityHandleEpoch();
    const size_t structure = world.GetStructuralChangeVersion();
    const uint64 settingsHash = HashSettings(effective);
    const auto version = world.GetGlobalSystemVersion();
    auto& cache = CacheForWorld(worldId);
    if (cache.Valid && cache.Epoch == epoch && cache.Structure == structure &&
        cache.SettingsHash == settingsHash && ECS::ChangeFilter::Enabled())
    {
        bool changed = false;
        auto qMesh = world.Query<ECS::Read<Components::MeshRenderer>, ECS::Read<Components::MeshGPUData>,
                                 ECS::Read<Components::WorldTransform>>();
        qMesh.Changed<Components::MeshRenderer, Components::MeshGPUData, Components::WorldTransform>(cache.MeshGate);
        qMesh.BatchEach([&changed](const Components::MeshRenderer*, const Components::MeshGPUData*,
                                   const Components::WorldTransform*, size_t) {
            changed = true;
        });
        if (!changed)
        {
            auto qSb = world.Query<ECS::Read<Components::SurfaceBlend>>();
            qSb.Changed<Components::SurfaceBlend>(cache.SbGate);
            qSb.BatchEach([&changed](const Components::SurfaceBlend*, size_t) {
                changed = true;
            });
        }
        if (!changed)
            return;
    }
    cache.Valid = true;
    cache.Epoch = epoch;
    cache.Structure = structure;
    cache.SettingsHash = settingsHash;
    cache.MeshGate.LastRunVersion = version;
    cache.SbGate.LastRunVersion = version;

    SurfaceBlendWorldState state = ResolveWorld(world, effective);
    feature.SyncWorldState(worldId, std::move(state));
}

} // namespace GameEngine::Engine::Renderer
