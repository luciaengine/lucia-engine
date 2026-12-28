#include "ShowcaseSceneSpawner.h"

#include "Components/Name.h"
#include "Components/Transform.h"
#include "ECS/Component/ComponentFactory.h"
#include "ECS/Component/ComponentRegistry.h"
#include "ECS/ECSTemplates.h"
#include "ECS/Entity.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector3.h"
#include "Mathematics/WorldPosition.h"

#include <array>
#include <cmath>
#include <numbers>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::SpecialtyShowcase
{
namespace
{

constexpr std::array<std::string_view, 13> kShowcaseComponentNames = {
    "SdfProceduralGeometry",
    "BotanicalGrowth",
    "HydrologyRiver",
    "VoxelWorldVolume",
    "ProcgenDungeon",
    "ProcgenCity",
    "ProcgenWorld",
    "FireSimulation",
    "FluidPhysics",
    "GarmentCloth",
    "ActiveRagdoll",
    "GameFeel",
    "StylizedRendering",
};

ECS::ComponentTypeId ResolveShowcaseComponentTypeId(std::string_view name)
{
    const std::string exact(name);
    if (const ECS::ComponentTypeId id = ECS::ComponentRegistry::GetComponentTypeId(exact); id != 0)
        return id;
    return ECS::ComponentRegistry::FindByName(name);
}

struct ResolvedShowcaseEntry
{
    std::string_view Name;
    ECS::ComponentTypeId TypeId = 0;
};

} // namespace

std::size_t SpawnLiveShowcaseRing(ECS::World& world, float radiusMeters)
{
    const float radius = (std::isfinite(radiusMeters) && radiusMeters >= 0.0f) ? radiusMeters : 10.0f;

    std::vector<ResolvedShowcaseEntry> available;
    available.reserve(kShowcaseComponentNames.size());
    for (const std::string_view name : kShowcaseComponentNames)
    {
        const ECS::ComponentTypeId typeId = ResolveShowcaseComponentTypeId(name);
        if (typeId == 0 || !ECS::ComponentFactory::Has(typeId))
            continue;
        available.push_back(ResolvedShowcaseEntry{name, typeId});
    }

    if (available.empty())
        return 0;

    constexpr float kTwoPi = 2.0f * std::numbers::pi_v<float>;
    const float countFloat = static_cast<float>(available.size());
    std::size_t spawned = 0;

    for (std::size_t i = 0; i < available.size(); ++i)
    {
        const ResolvedShowcaseEntry& entry = available[i];
        const float angle = kTwoPi * static_cast<float>(i) / countFloat;
        const Mathematics::Vector3 position(
            radius * std::cos(angle),
            0.0f,
            radius * std::sin(angle));

        const ECS::EntityHandle entity = world.CreateEntity();
        const std::string entityLabel = "Showcase_" + std::string(entry.Name);
        world.AddComponentImmediate<Components::Name>(entity, Components::MakeName(entityLabel));
        world.AddComponentImmediate<Components::Transform>(
            entity,
            Components::Transform::FromTRS(
                Mathematics::WorldPosition::FromVector3(position),
                Mathematics::Quaternion::Identity(),
                Mathematics::Vector3(1.0f, 1.0f, 1.0f)));

        if (!ECS::ComponentFactory::Create(world, entity, entry.TypeId))
        {
            world.DestroyEntityImmediate(entity);
            continue;
        }

        ++spawned;
    }

    return spawned;
}

} // namespace GameEngine::SpecialtyShowcase
