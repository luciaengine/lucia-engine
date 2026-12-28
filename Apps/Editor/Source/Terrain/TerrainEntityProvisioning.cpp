#include "Terrain/TerrainEntityProvisioning.h"

#include "CBTTerrainECS/TerrainProvisioning.h"
#include "Components/Hierarchy.h"
#include "Components/Name.h"
#include "Components/TemplateGroundPlaceholder.h"
#include "Components/Terrain/Terrain.h"
#include "Components/Terrain/TerrainModifierEffects.h"
#include "Components/Terrain/TerrainModifierVolume.h"
#include "Components/Terrain/TerrainPlanetRelief.h"
#include "Components/Transform.h"
#include "Editor/Entities/EntityDisplayName.h"
#include "Editor/Hierarchy/HierarchyEnableState.h"
#include "Editor/Hierarchy/HierarchyOrdering.h"
#include "SceneView/SceneViewNoticeOverlay.h"
#include "Terrain/TerrainInView/TerrainInViewOverlay.h"
#include "TerrainECS/TerrainDefaultSurfaceRules.h"
#include "TerrainECS/TerrainEntityProvisioning.h"
#include "UndoRedo/DuplicateEntitiesCommand.h"
#include "UndoRedo/GenericEditUndo.h"
#include "UndoRedo/UndoRedoService.h"

#include "ECS/ECSTemplates.h"
#include "ECS/Entity.h"
#include "ECS/World.h"
#include "Logger/Logger.h"
#include "Types/StringUtils.h"

#include <algorithm>
#include <cstring>
#include <functional>
#include <memory>
#include <string_view>
#include <utility>
#include <vector>

namespace GameEngine::Editor
{
namespace
{
constexpr const char* kCreateTerrainLabel = "Create Terrain";
constexpr const char* kCreatePlanetLabel = "Create Planet";
constexpr const char* kAddReliefLabel = "Add Relief";
constexpr const char* kTurnOnLabel = "Turn on";

TerrainECS::TerrainProvisioningResult ProvisionTerrainAndPlaceRules(ECS::World& world, ECS::EntityHandle entity,
                                                                    const Components::Terrain& config,
                                                                    const Components::TerrainPlanetRelief& relief)
{
    TerrainECS::TerrainProvisioningResult provisioned = TerrainECS::ProvisionTerrainEntity(world, entity, config, relief);
    // Last, so the volume is complete before it takes a position in the hierarchy: below
    // everything already in the scene rather than wherever an unset order happens to sort.
    if (provisioned.NoiseVolume.IsValid())
        world.AddComponentImmediate(provisioned.NoiseVolume, NextHierarchyOrderAtBottom(&world));
    if (provisioned.SurfaceRulesVolume.IsValid())
        world.AddComponentImmediate(provisioned.SurfaceRulesVolume, NextHierarchyOrderAtBottom(&world));
    return provisioned;
}

// The entities the creation makes: the terrain, then the surface-rules volume when one was spawned.
// Empty when no entity was made. `outProvisioned` is false when the provisioning refused the preset.
std::vector<ECS::EntityHandle> AddTerrainEntities(ECS::World& world, const Components::Terrain& config,
                                                  const Components::TerrainPlanetRelief& relief, bool& outProvisioned)
{
    outProvisioned = false;
    const ECS::EntityHandle entity = world.CreateEntity();
    if (!entity.IsValid())
        return {};

    Components::Transform transform{};
    transform.SetIdentity();
    const bool isPlanar = config.Domain == Components::TerrainDomain::Planar;
    if (isPlanar)
    {
        // Place the planar seabed below Y = 0 so an ocean at sea level renders around the island and bays.
        const float seabedDepth = std::min(config.HeightScale * 0.14f, 36.0f);
        transform.Position.Y = -static_cast<float64>(seabedDepth);
    }
    const std::string_view text = isPlanar ? "Terrain" : "Planet";
    Components::Name name{};
    std::memcpy(name.value, text.data(), text.size());
    world.AddComponentImmediate(entity, transform);
    world.AddComponentImmediate(entity, name);
    world.AddComponentImmediate(entity, NextHierarchyOrderAtBottom(&world));

    std::vector<ECS::EntityHandle> created{entity};
    const TerrainECS::TerrainProvisioningResult provisioned = ProvisionTerrainAndPlaceRules(world, entity, config, relief);
    if (!provisioned.Error.empty())
    {
        // The presets are inside every limit the provisioning checks.
        Logger::Log::Error("Create Terrain: the terrain preset was refused: {}", provisioned.Error);
        return created;
    }
    if (provisioned.SurfaceRulesVolume.IsValid())
        created.push_back(provisioned.SurfaceRulesVolume);

    if (isPlanar)
    {
        // Replace the global Generated "Terrain Noise" volume with the curated alpine island modifier
        // so the seabed stays below Y = 0 and oceans render naturally around the island and bays.
        if (provisioned.NoiseVolume.IsValid())
            world.DestroyEntityImmediate(provisioned.NoiseVolume);

        const float seabedDepth = std::min(config.HeightScale * 0.14f, 36.0f);

        // Configure alpine island surface rules so the seabed/shoreline, sheltered green valleys,
        // dark charcoal-slate carved spurs, and summit snow dusting match the eroded mountain massif.
        // HeightMeters is measured above the terrain base (seabedY), so sea level Y = 0 sits at seabedDepth.
        if (provisioned.SurfaceRulesVolume.IsValid())
        {
            if (auto* rules = world.GetComponentForWrite<Components::TerrainSurfaceRulesEffect>(
                    provisioned.SurfaceRulesVolume))
            {
                rules->ProvisionedDefaults = false;
                rules->RuleCount = 4;

                // 0 · Alpine slate rock base so high gentle peaks never revert to green grass.
                rules->Rules[0] = Components::TerrainSurfaceRule{};
                rules->Rules[0].MaterialSlot = TerrainECS::kDefaultRockSlot;
                rules->Rules[0].Replace = true;
                rules->Rules[0].ConditionCount = 0;

                // 1 · Subtle sandy/pebble shoreline rim around ocean coastlines and shallow lagoons.
                rules->Rules[1] = Components::TerrainSurfaceRule{};
                rules->Rules[1].MaterialSlot = TerrainECS::kDefaultDirtSlot;
                rules->Rules[1].Replace = true;
                rules->Rules[1].ConditionCount = 1;
                rules->Rules[1].Conditions[0] = TerrainECS::HeightBandMeters(0.0f, seabedDepth + 1.8f, 2.2f);

                // 2 · Lush moss green grass strictly in sheltered lower valleys, saddles, and foothills.
                rules->Rules[2] = Components::TerrainSurfaceRule{};
                rules->Rules[2].MaterialSlot = TerrainECS::kDefaultGrassSlot;
                rules->Rules[2].Replace = true;
                rules->Rules[2].ConditionCount = 2;
                rules->Rules[2].Conditions[0] = TerrainECS::HeightBandMeters(
                    seabedDepth + 1.5f, seabedDepth + config.HeightScale * 0.14f, 6.0f);
                rules->Rules[2].Conditions[1] = TerrainECS::SlopeBand(0.0f, 24.0f, 10.0f);

                // 3 · Delicate crisp snow dusting restricted to the highest peaks and ridge crests.
                rules->Rules[3] = Components::TerrainSurfaceRule{};
                rules->Rules[3].MaterialSlot = TerrainECS::kDefaultSnowSlot;
                rules->Rules[3].Replace = true;
                rules->Rules[3].ConditionCount = 2;
                rules->Rules[3].Conditions[0] = TerrainECS::HeightBandMeters(
                    seabedDepth + config.HeightScale * 0.24f, TerrainECS::kDefaultHeightDomainMaxMeters,
                    config.HeightScale * 0.09f);
                rules->Rules[3].Conditions[1] = TerrainECS::SlopeBand(0.0f, 40.0f, 10.0f);
            }
        }

        const ECS::EntityHandle island = world.CreateEntity();
        if (island.IsValid())
        {
            const float minSide = std::min(config.SizeX, config.SizeZ);
            const float radius = minSide * 0.25f;
            const float centerZ = std::min(config.SizeZ * 0.24f, 340.0f);

            Components::Transform islandXf{};
            islandXf.SetIdentity();
            islandXf.Position.Z = static_cast<float64>(centerZ);

            constexpr std::string_view kIslandName = "Terrain Island";
            Components::Name islandName{};
            std::memcpy(islandName.value, kIslandName.data(), kIslandName.size());

            // Falloff extends outside Radius; keep Falloff at 0 and taper inward so the outer
            // shoreline stays ahead of the default camera at (0, 3, -10) with seabed below Y = 0.
            Components::TerrainModifierVolume volume{};
            volume.Shape = Components::TerrainVolumeShape::Circle;
            volume.Radius = radius;
            volume.Falloff = 0.0f;
            volume.FalloffInward = radius * 0.58f;
            volume.Weight = 1.0f;
            volume.Priority = 0.0f;

            Components::TerrainHeightOffsetEffect plateau{};
            plateau.StackOrder = 0;
            plateau.Blend = Components::TerrainModifierBlend::Add;
            plateau.Offset = config.HeightScale * 0.27f;

            // Sweeping 2-octave low-frequency macro massif with broad peaks and sunken basins
            // dipping below Y = 0; multi-ridge 3D macro erosion carves radiating V-valleys
            // without sign(sin) pinch seams while per-pixel detail adds fine feather-ribs.
            Components::TerrainNoiseEffect erodedRelief{};
            erodedRelief.StackOrder = 1;
            erodedRelief.Mode = Components::TerrainNoiseMode::Displace;
            erodedRelief.Blend = Components::TerrainModifierBlend::Add;
            erodedRelief.FeatureSize = std::max(radius * 1.45f, 96.0f);
            erodedRelief.Amplitude = config.HeightScale * 0.26f;
            erodedRelief.Octaves = 2u;
            erodedRelief.Seed = 17u;
            erodedRelief.Lacunarity = 2.0f;
            erodedRelief.Persistence = 0.35f;
            erodedRelief.ErosionStrength = 0.30f;
            erodedRelief.ErosionOctaves = 5u;
            erodedRelief.ErosionFrequency = 6.5f;
            erodedRelief.ErosionDetail = 0.62f;
            erodedRelief.ErosionGullyWeight = 0.58f;
            erodedRelief.ErosionEdgeRounding = 0.32f;
            erodedRelief.ErosionFade = 0.35f;

            world.AddComponentImmediate(island, islandXf);
            world.AddComponentImmediate(island, islandName);
            world.AddComponentImmediate(island, NextHierarchyOrderAtBottom(&world));
            world.AddComponentImmediate(island, volume);
            world.AddComponentImmediate(island, plateau);
            world.AddComponentImmediate(island, erodedRelief);
            created.push_back(island);
        }
    }
    else if (provisioned.NoiseVolume.IsValid())
    {
        created.push_back(provisioned.NoiseVolume);
    }

    outProvisioned = true;
    return created;
}

// Switches each template ground placeholder off through the entity switch, so the hierarchy shows it
// as off and one toggle switches it back on. Returns the placeholders that were on.
std::vector<ECS::EntityHandle> SwitchTemplateGroundOff(ECS::World& world, UndoRedoService* undo,
                                                       EditorChangeNotifications* notifications)
{
    std::vector<ECS::EntityHandle> wereOn;
    world.Query<ECS::Read<Components::TemplateGroundPlaceholder>>().IncludeDisabled().Each(
        [&](ECS::EntityHandle entity, const Components::TemplateGroundPlaceholder&) {
            if (ECS::Entity(&world, entity).IsEnabled())
                wereOn.push_back(entity);
        });
    CommitEntityEnabledToggle(world, undo, notifications, wereOn, false);
    return wereOn;
}

// The switched-off entities by name, as a list: "A", "A and B", "A, B and C".
std::string SwitchedOffNames(const ECS::World& world, const std::vector<ECS::EntityHandle>& switchedOff)
{
    std::vector<std::string> names;
    names.reserve(switchedOff.size());
    for (const ECS::EntityHandle entity : switchedOff)
        names.push_back(EntityDisplayName(world, entity));
    return Join(names, ", ", " and ");
}

// The notice's text: the switched-off entities by name, and why they are off.
std::string GroundOffNotice(const std::string& names, std::size_t count)
{
    return names + (count == 1 ? " is switched off so it does not cover the terrain."
                               : " are switched off so they do not cover the terrain.");
}

// The "Turn on" button's tooltip: names the entities as the notice does.
std::string TurnOnTooltip(const std::string& names)
{
    return "Switch " + names + " back on. The terrain stays.";
}

// The notice's "Turn on": switches `switchedOff` back on as its own undo step. It does nothing when the
// world of `handleRun` is gone or has started a new handle run (a scene change), because an old handle can
// then name another entity.
void TurnGroundBackOn(ECS::World& world, ECS::EntityHandleRun handleRun, UndoRedoService* undo,
                      EditorChangeNotifications* notifications, const std::vector<ECS::EntityHandle>& switchedOff)
{
    if (!ECS::World::IsEntityHandleRunLive(handleRun))
        return;
    CommitEntityEnabledToggle(world, undo, notifications, switchedOff, true);
}

// Makes the terrain and switches the template ground off, recording each part on `undo` when it is
// set. Returns the terrain entity, invalid if none was made.
ECS::EntityHandle AddTerrainAndSwitchGroundOff(ECS::World& world, UndoRedoService* undo,
                                               EditorChangeNotifications* notifications, const char* label,
                                               const Components::Terrain& config,
                                               const Components::TerrainPlanetRelief& relief,
                                               std::vector<ECS::EntityHandle>& outSwitchedOff)
{
    outSwitchedOff.clear();
    bool provisioned = false;
    const std::vector<ECS::EntityHandle> created = AddTerrainEntities(world, config, relief, provisioned);
    if (created.empty())
        return {};
    // Created before the command is built, so it is committed as already applied: undo removes the
    // entities, and the terrain's data with them; redo revives the same handles.
    if (undo)
        undo->CommitAlreadyApplied(
            std::make_unique<DuplicateEntitiesCommand>(label, NewEntitiesKind::Created, &world, notifications, created,
                                                       nullptr, nullptr));
    if (provisioned)
        outSwitchedOff = SwitchTemplateGroundOff(world, undo, notifications);
    return created.front();
}

} // namespace

std::string ProvisionTerrainEntity(ECS::World& world, ECS::EntityHandle entity,
                                   const Components::Terrain& config,
                                   const Components::TerrainPlanetRelief& relief)
{
    return std::move(ProvisionTerrainAndPlaceRules(world, entity, config, relief).Error);
}

ECS::EntityHandle CreateTerrainEntity(ECS::World& world, UndoRedoService* undo,
                                      EditorChangeNotifications* notifications, CBTTerrainECS::TerrainPreset preset)
{
    // The entity's name and the undo step's name both follow the preset's domain.
    const Components::Terrain config = CBTTerrainECS::MakeTerrainPreset(preset);
    const Components::TerrainPlanetRelief relief = CBTTerrainECS::MakePlanetReliefPreset(preset);
    const char* label = config.Domain == Components::TerrainDomain::Spherical ? kCreatePlanetLabel : kCreateTerrainLabel;
    std::vector<ECS::EntityHandle> switchedOff;
    if (!undo)
    {
        const ECS::EntityHandle created =
            AddTerrainAndSwitchGroundOff(world, nullptr, notifications, label, config, relief, switchedOff);
        FrameNewTerrainInView(world, created);
        return created;
    }

    ECS::EntityHandle terrain{};
    CommitGenericEdit(world, *undo, label, [&]() {
        terrain = AddTerrainAndSwitchGroundOff(world, undo, notifications, label, config, relief, switchedOff);
    });
    FrameNewTerrainInView(world, terrain);
    if (switchedOff.empty())
        return terrain;
    const std::string names = SwitchedOffNames(world, switchedOff);
    ShowSceneViewNoticeWithAction(GroundOffNotice(names, switchedOff.size()), kTurnOnLabel, TurnOnTooltip(names),
                                  [&world, handleRun = world.GetEntityHandleRun(),
                                   undo, notifications, switchedOff]() {
                                      TurnGroundBackOn(world, handleRun, undo, notifications, switchedOff);
                                  });
    return terrain;
}

ECS::EntityHandle CreateGeneratedNoiseVolume(ECS::World& world, UndoRedoService* undo,
                                             EditorChangeNotifications* notifications)
{
    const ECS::EntityHandle volume = TerrainECS::SpawnGeneratedNoiseVolume(world);
    if (!volume.IsValid())
        return volume;
    world.AddComponentImmediate(volume, NextHierarchyOrderAtBottom(&world));
    // Created before the command is built, so it is committed as already applied.
    if (undo)
        undo->CommitAlreadyApplied(std::make_unique<DuplicateEntitiesCommand>(
            kAddReliefLabel, NewEntitiesKind::Created, &world, notifications, std::vector<ECS::EntityHandle>{volume},
            nullptr, nullptr));
    return volume;
}

} // namespace GameEngine::Editor
