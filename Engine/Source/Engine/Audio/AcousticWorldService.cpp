#include "Engine/Audio/AcousticWorldService.h"

#include "Audio/AcousticScene.h"
#include "ECS/World.h"
#include "Mathematics/Interpolation.h"
#include "Types/FlatMap.h"

#include <algorithm>
#include <mutex>

namespace GameEngine::Audio
{

namespace
{

std::mutex& AcousticRegistryMutex()
{
    static std::mutex s_Mutex;
    return s_Mutex;
}

FlatMap<const ECS::World*, AcousticScene*>& WorldScenes()
{
    static FlatMap<const ECS::World*, AcousticScene*> s_Map;
    return s_Map;
}

FlatMap<const ECS::World*, FlatMap<uint64, SurfaceAudioProfile>>& WorldSurfaces()
{
    static FlatMap<const ECS::World*, FlatMap<uint64, SurfaceAudioProfile>> s_Map;
    return s_Map;
}

} // namespace

void AcousticWorldService::RegisterAcousticScene(ECS::World& world, AcousticScene* scene)
{
    std::lock_guard<std::mutex> lock(AcousticRegistryMutex());
    if (scene)
        WorldScenes().InsertOrAssign(&world, scene);
    else
        WorldScenes().Erase(&world);
}

void AcousticWorldService::UnregisterAcousticScene(ECS::World& world)
{
    std::lock_guard<std::mutex> lock(AcousticRegistryMutex());
    WorldScenes().Erase(&world);
}

AcousticScene* AcousticWorldService::FindAcousticScene(const ECS::World& world)
{
    std::lock_guard<std::mutex> lock(AcousticRegistryMutex());
    auto* found = WorldScenes().Find(&world);
    return found ? *found : nullptr;
}

void AcousticWorldService::SetEntitySurfaceProfile(ECS::World& world, ECS::EntityHandle entity,
                                                   const SurfaceAudioProfile& profile)
{
    if (!entity.IsValid())
        return;
    std::lock_guard<std::mutex> lock(AcousticRegistryMutex());
    WorldSurfaces().GetOrInsert(&world).InsertOrAssign(entity.Bits(), profile);
}

void AcousticWorldService::ClearEntitySurfaceProfile(ECS::World& world, ECS::EntityHandle entity)
{
    std::lock_guard<std::mutex> lock(AcousticRegistryMutex());
    if (auto* map = WorldSurfaces().Find(&world))
        map->Erase(entity.Bits());
}

bool AcousticWorldService::FindEntitySurfaceProfile(const ECS::World& world, ECS::EntityHandle entity,
                                                    SurfaceAudioProfile& outProfile)
{
    if (!entity.IsValid())
        return false;
    std::lock_guard<std::mutex> lock(AcousticRegistryMutex());
    const auto* map = WorldSurfaces().Find(&world);
    if (!map)
        return false;
    const auto* profile = map->Find(entity.Bits());
    if (!profile)
        return false;
    outProfile = *profile;
    return true;
}

void AcousticWorldService::ClearWorldSurfaceProfiles(ECS::World& world)
{
    std::lock_guard<std::mutex> lock(AcousticRegistryMutex());
    WorldSurfaces().Erase(&world);
}

SurfaceAudioProfile AcousticWorldService::InferSurfaceProfile(const Physics::PhysicsMaterial& material)
{
    SurfaceAudioProfile profile{};
    const float32 hardness = Math::Clamp01(0.25f + material.restitution * 0.70f);
    const float32 roughness = Math::Clamp01(material.friction * 0.85f);
    profile.Hardness = hardness;
    profile.Roughness = roughness;
    profile.Gain = 0.75f + 0.25f * hardness;
    profile.Pitch = 0.85f + 0.30f * hardness;
    profile.ResonanceHz = 180.0f + hardness * 520.0f;
    profile.DecaySeconds = 0.14f + hardness * 0.32f;
    if (hardness >= 0.70f)
        profile.SurfaceTag = "metal";
    else if (roughness >= 0.55f)
        profile.SurfaceTag = "stone";
    else
        profile.SurfaceTag = "wood";
    return profile;
}

} // namespace GameEngine::Audio
