#include "Inspectors/ThreeppFeatureInspectors.h"

#include "Assets/AssetManager.h"
#include "Assets/AssetRegistry.h"
#include "Components/Hierarchy.h"
#include "Components/Name.h"
#include "Components/Rendering/GaussianSplatRenderer.h"
#include "Components/Transform.h"
#include "Components/UI/UIDocument.h"
#include "Components/World/ConveyorBelt.h"
#include "Components/World/ConvexMeshCollider.h"
#include "Components/World/FlockAgent.h"
#include "Components/World/GranularEmitter.h"
#include "Components/World/RotorDownwash.h"
#include "Components/World/VesselWake.h"
#include "Core/Engine.h"
#include "DebugServer/SplatDemo/SplatDemoHandlers.h"
#include "DebugServer/SplatDemo/StormMeadowSceneBuilder.h"
#include "ECS/ECSTemplates.h"
#include "Editor/Entities/EditorComponentTraits.h"
#include "Editor/Entities/EditorECSHelpers.h"
#include "Engine/GaussianSplatting/SplatSurfaceBaker.h"
#include "Engine/Rendering/Systems/GaussianSplatExtractionSystem.h"
#include "GaussianSplatting/SplatRegionEditor.h"
#include "InspectorRegistry.h"
#include "Inspectors/InspectorDragHelpers.h"
#include "Inspectors/InspectorUIHelpers.h"
#include "Logger/Logger.h"
#include "PhysicsECS/Components/BoxColliderShape.h"
#include "PhysicsECS/Components/PhysicsBody.h"
#include "PhysicsECS/Components/PhysicsCollider.h"

#include <algorithm>
#include <limits>
#include <array>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace GameEngine
{
namespace
{

template<typename TComp>
void RegisterComponentTrait(const char* displayName, const char* category, const char* iconClass)
{
    Editor::EditorComponentTraits traits;
    traits.DisplayName = displayName;
    traits.InspectorCategory = category;
    traits.InspectorIconClass = iconClass;
    Editor::EditorComponentTraitsRegistry::Get().Register(ECS::GetComponentTypeId<TComp>(), std::move(traits));
}

template<typename TComp, typename TMutator>
void ApplyComponentEdit(ECS::World* world, ECS::EntityHandle entity,
                        Editor::EditorChangeNotifications* notifications,
                        TMutator&& mutator)
{
    if (!world || !entity.IsValid())
        return;
    const auto* cur = world->GetComponent<TComp>(entity);
    if (!cur)
        return;
    TComp updated = *cur;
    mutator(updated);
    Editor::CommitComponentUpdate(world, entity, notifications, updated);
}

const EnumEntry<Components::GaussianSplatSourceMode> kSplatSourceModes[] = {
    {Components::GaussianSplatSourceMode::Asset, "Asset (.ply/.sog)"},
    {Components::GaussianSplatSourceMode::Procedural, "Procedural (GPU)"},
};

const EnumEntry<Components::UIRenderMode> kUiRenderModes[] = {
    {Components::UIRenderMode::Overlay, "Overlay"},
    {Components::UIRenderMode::Fullscreen, "Fullscreen"},
};

const EnumEntry<Components::UIRenderSpace> kUiRenderSpaces[] = {
    {Components::UIRenderSpace::ScreenSpace, "Screen Space"},
    {Components::UIRenderSpace::WorldSpace, "World Space"},
};

} // namespace

void RegisterGaussianSplatRendererInspector()
{
    RegisterComponentTrait<Components::GaussianSplatRenderer>(
        "Gaussian Splat Renderer", "Rendering", "inspector-section-icon-mesh-renderer");

    using namespace InspectorDrag;
    using SplatComp = Components::GaussianSplatRenderer;

    InspectorRegistry::Get().RegisterComponentInspector<SplatComp>(
        [](const InspectorContext& ctx)
        {
            if (!ctx.Parent || !ctx.World || !ctx.Entity.IsValid())
                return;
            const auto* comp = ctx.World->GetComponent<SplatComp>(ctx.Entity);
            if (!comp)
            {
                InspectorUI::AddLine(ctx.Parent, "(GaussianSplatRenderer missing)");
                return;
            }
            ECS::World* w = ctx.World;
            ECS::EntityHandle e = ctx.Entity;
            Editor::EditorChangeNotifications* n = ctx.ChangeNotifications;

            if (auto* sourceModeField = InspectorUI::AddEnumRow(
                    ctx.Parent, "Source Mode", kSplatSourceModes, comp->SourceMode))
            {
                sourceModeField->SetOnValueChanged(
                    [w, e, n](Components::GaussianSplatSourceMode v)
                    { ApplyComponentEdit<SplatComp>(w, e, n, [v](SplatComp& u) { u.SourceMode = v; }); });
            }

            if (comp->SourceMode == Components::GaussianSplatSourceMode::Asset)
            {
                if (auto* pathField = InspectorUI::AddTextRow(
                        ctx.Parent, "Asset Path", std::string(comp->AssetPath),
                        "Path to a .ply or .sog 3D Gaussian Splatting cloud asset."))
                {
                    pathField->SetOnValueChanged(
                        [w, e, n](const std::string& v)
                        { ApplyComponentEdit<SplatComp>(w, e, n, [&v](SplatComp& u) { u.SetAssetPath(v); }); });
                }
            }
            else
            {
                if (auto* genField = InspectorUI::AddTextRow(
                        ctx.Parent, "Generator Shader", std::string(comp->ProceduralGeneratorShader),
                        "Compute shader package (.shaderpkg) generating procedural GPU splats."))
                {
                    genField->SetOnValueChanged(
                        [w, e, n](const std::string& v)
                        {
                            ApplyComponentEdit<SplatComp>(
                                w, e, n, [&v](SplatComp& u) { u.SetProceduralGeneratorShader(v); });
                        });
                }

                AddIntRowWithDrag(
                    ctx.Parent, "Splat Count", static_cast<int>(comp->ProceduralSplatCount), [](int) {},
                    [w, e, n](int v)
                    {
                        ApplyComponentEdit<SplatComp>(
                            w, e, n,
                            [v](SplatComp& u)
                            { u.ProceduralSplatCount = static_cast<uint32>(std::clamp(v, 1024, 6000000)); });
                    },
                    3000000, "Number of procedurally generated GPU Gaussian splats.")->SetRange(1024, 6000000);

                AddIntRowWithDrag(
                    ctx.Parent, "Procedural Seed", static_cast<int>(comp->ProceduralSeed), [](int) {},
                    [w, e, n](int v)
                    {
                        ApplyComponentEdit<SplatComp>(
                            w, e, n,
                            [v](SplatComp& u) { u.ProceduralSeed = static_cast<uint32>(std::max(v, 0)); });
                    },
                    1337, "Deterministic random seed for procedural splat generation.")->SetRange(0, std::numeric_limits<int>::max());
            }

            if (auto* modField = InspectorUI::AddTextRow(
                    ctx.Parent, "Modifier Shader", std::string(comp->ModifierShader),
                    "Optional per-frame GPU Splat Shader Modifier (.shaderpkg) for wind, dust, or custom deformation."))
            {
                modField->SetOnValueChanged(
                    [w, e, n](const std::string& v)
                    { ApplyComponentEdit<SplatComp>(w, e, n, [&v](SplatComp& u) { u.SetModifierShader(v); }); });
            }

            AddToggleRow(
                ctx.Parent, "Visible", comp->Visible,
                [w, e, n](bool v) { ApplyComponentEdit<SplatComp>(w, e, n, [v](SplatComp& u) { u.Visible = v; }); },
                "Toggle rendering of this Gaussian splat cloud.");

            AddFloatRowWithDrag(
                ctx.Parent, "Wind Strength", comp->WindStrength,
                [w, e](float v)
                {
                    if (!w || !w->IsValid(e))
                        return;
                    if (auto* live = w->GetComponentForWrite<SplatComp>(e))
                    {
                        live->WindStrength = std::clamp(v, 0.0f, 3.0f);
                        Editor::StormMeadowConfig cfg{};
                        cfg.SplatCount = live->ProceduralSplatCount;
                        cfg.Seed = live->ProceduralSeed;
                        cfg.WindStrength = live->WindStrength;
                        cfg.AnimationSpeed = live->AnimationSpeed;
                        cfg.AtmosphericFogStrength = live->AtmosphericFogStrength;
                        cfg.SunRimStrength = live->SunRimStrength;
                        cfg.DuneHeightScale = live->ModifierParam0;
                        cfg.DustIntensity = live->ModifierParam1;
                        Editor::UpdateStormMeadowParams(*w, cfg);
                    }
                },
                [w, e, n](float v)
                {
                    ApplyComponentEdit<SplatComp>(
                        w, e, n, [v](SplatComp& u) { u.WindStrength = std::clamp(v, 0.0f, 3.0f); });
                },
                1.0f, "Fierce gusts bend the grass and lift the dust. Applies immediately.", 0.0f, 3.0f);

            AddFloatRowWithDrag(
                ctx.Parent, "Animation Speed", comp->AnimationSpeed,
                [w, e](float v)
                {
                    if (w && w->IsValid(e))
                        if (auto* live = w->GetComponentForWrite<SplatComp>(e))
                            live->AnimationSpeed = std::clamp(v, 0.0f, 4.0f);
                },
                [w, e, n](float v)
                {
                    ApplyComponentEdit<SplatComp>(
                        w, e, n, [v](SplatComp& u) { u.AnimationSpeed = std::clamp(v, 0.0f, 4.0f); });
                },
                1.0f, "Time multiplier for Splat Shader Modifiers.", 0.0f, 4.0f);

            AddFloatRowWithDrag(
                ctx.Parent, "Atmospheric Fog", comp->AtmosphericFogStrength,
                [w, e](float v)
                {
                    if (w && w->IsValid(e))
                        if (auto* live = w->GetComponentForWrite<SplatComp>(e))
                            live->AtmosphericFogStrength = std::clamp(v, 0.0f, 2.0f);
                },
                [w, e, n](float v)
                {
                    ApplyComponentEdit<SplatComp>(
                        w, e, n, [v](SplatComp& u) { u.AtmosphericFogStrength = std::clamp(v, 0.0f, 2.0f); });
                },
                1.0f, "Aerial perspective haze blending splats into the horizon.", 0.0f, 2.0f);

            AddFloatRowWithDrag(
                ctx.Parent, "Sun Rim Light", comp->SunRimStrength,
                [w, e](float v)
                {
                    if (w && w->IsValid(e))
                        if (auto* live = w->GetComponentForWrite<SplatComp>(e))
                            live->SunRimStrength = std::clamp(v, 0.0f, 4.0f);
                },
                [w, e, n](float v)
                {
                    ApplyComponentEdit<SplatComp>(
                        w, e, n, [v](SplatComp& u) { u.SunRimStrength = std::clamp(v, 0.0f, 4.0f); });
                },
                1.0f, "Directional backlit rim scatter from the primary sun light.", 0.0f, 4.0f);

            AddFloatRowWithDrag(
                ctx.Parent, "Dune Height Scale", comp->ModifierParam0, [](float) {},
                [w, e, n](float v)
                {
                    ApplyComponentEdit<SplatComp>(
                        w, e, n, [v](SplatComp& u) { u.ModifierParam0 = std::clamp(v, 0.2f, 3.0f); });
                },
                1.0f, "Modifier parameter 0 (dune elevation scale in Storm Meadow).", 0.2f, 3.0f);

            AddFloatRowWithDrag(
                ctx.Parent, "Dust Intensity", comp->ModifierParam1,
                [w, e](float v)
                {
                    if (w && w->IsValid(e))
                        if (auto* live = w->GetComponentForWrite<SplatComp>(e))
                            live->ModifierParam1 = std::clamp(v, 0.0f, 3.0f);
                },
                [w, e, n](float v)
                {
                    ApplyComponentEdit<SplatComp>(
                        w, e, n, [v](SplatComp& u) { u.ModifierParam1 = std::clamp(v, 0.0f, 3.0f); });
                },
                1.0f, "Modifier parameter 1 (blowing dust and seed intensity in Storm Meadow).", 0.0f, 3.0f);

            AddFloatRowWithDrag(
                ctx.Parent, "Opacity Scale", comp->OpacityScale, [](float) {},
                [w, e, n](float v)
                {
                    ApplyComponentEdit<SplatComp>(
                        w, e, n, [v](SplatComp& u) { u.OpacityScale = std::clamp(v, 0.0f, 4.0f); });
                },
                1.0f, "Multiplier applied to per-splat opacity.", 0.0f, 4.0f);

            AddFloatRowWithDrag(
                ctx.Parent, "Near Z", comp->NearZ, [](float) {},
                [w, e, n](float v)
                {
                    ApplyComponentEdit<SplatComp>(
                        w, e, n, [v](SplatComp& u) { u.NearZ = std::clamp(v, 0.001f, 10.0f); });
                },
                0.1f, "Near clip threshold for projected Gaussians.", 0.001f, 10.0f);

            AddIntRowWithDrag(
                ctx.Parent, "Max SH Degree", static_cast<int>(comp->MaxShDegree), [](int) {},
                [w, e, n](int v)
                {
                    ApplyComponentEdit<SplatComp>(
                        w, e, n,
                        [v](SplatComp& u) { u.MaxShDegree = static_cast<uint32>(std::clamp(v, 0, 3)); });
                },
                3, "Maximum spherical harmonics band evaluated per splat (0..3).")->SetRange(0, 3);

            if (comp->SourceMode == Components::GaussianSplatSourceMode::Procedural)
            {
                InspectorUI::AddLine(
                    ctx.Parent,
                    "Procedural GPU Splats: " + std::to_string(comp->ProceduralSplatCount));
            }
            else
            {
                const auto liveCloud = Engine::Renderer::GaussianSplatExtractionSystem::GetEntityCloudOverride(
                    w->GetWorldId(), e.Bits());
                const auto cloud = liveCloud
                                       ? liveCloud
                                       : (comp->AssetPath[0] != '\0'
                                              ? Engine::Renderer::GaussianSplatExtractionSystem::LoadSplatCloudFromAssetPath(
                                                    comp->AssetPath)
                                              : nullptr);
                InspectorUI::AddLine(
                    ctx.Parent,
                    cloud ? ("Loaded Splats: " + std::to_string(cloud->Size())) : "Loaded Splats: (none)");
            }

            if (Button* meadowBtn = InspectorUI::AddActionButton(
                    ctx.Parent, "inspector-button-row", "Load Storm Meadow (3M Splats)",
                    [w]()
                    {
                        if (!w)
                            return;
                        const Editor::StormMeadowSpawnResult spawned = Editor::SpawnStormMeadowScene(*w);
                        LOG_INFO("Storm Meadow spawned with {} procedural GPU splats", spawned.SplatCount);
                    }))
            {
                meadowBtn->AddClass("inspector-button");
            }

            const auto liveRegions = Engine::Renderer::GaussianSplatExtractionSystem::GetEntityRegionTable(
                w->GetWorldId(), e.Bits());
            const size_t editableRegionCount =
                (liveRegions && liveRegions->Regions.size() > 1u) ? (liveRegions->Regions.size() - 1u) : 0u;
            InspectorUI::AddLine(ctx.Parent, "Regions: " + std::to_string(editableRegionCount));

            auto loadEditableCloud = [](ECS::World* world, ECS::EntityHandle entity, std::string* outErr)
                -> std::shared_ptr<const GaussianSplatting::SplatCloud>
            {
                if (!world)
                    return nullptr;
                if (auto overrideCloud = Engine::Renderer::GaussianSplatExtractionSystem::GetEntityCloudOverride(
                        world->GetWorldId(), entity.Bits()))
                {
                    return overrideCloud;
                }
                const auto* cur = world->GetComponent<SplatComp>(entity);
                if (!cur || cur->AssetPath[0] == '\0')
                    return nullptr;
                return Engine::Renderer::GaussianSplatExtractionSystem::LoadSplatCloudFromAssetPath(
                    cur->AssetPath, outErr);
            };

            if (Button* demoBtn = InspectorUI::AddActionButton(
                    ctx.Parent, "inspector-button-row", "Create Demo Splat Cloud",
                    [w, e, n]()
                    {
                        if (!w)
                            return;
                        const GaussianSplatting::SplatCloud demo = GaussianSplatting::BuildDemoSplatScene();
                        const std::vector<uint8> sogBytes = GaussianSplatting::SaveSplatCloudToSog(demo);
                        const std::filesystem::path dir =
                            std::filesystem::temp_directory_path() / "lucia_splat_demo";
                        std::error_code ec;
                        std::filesystem::create_directories(dir, ec);
                        const std::filesystem::path outPath = dir / "demo_splat_scene.sog";
                        std::ofstream out(outPath, std::ios::binary | std::ios::trunc);
                        if (!out)
                        {
                            LOG_WARNING("Create Demo Splat Cloud: failed to write '{}'", outPath.string());
                            return;
                        }
                        out.write(reinterpret_cast<const char*>(sogBytes.data()),
                                  static_cast<std::streamsize>(sogBytes.size()));
                        out.close();

                        const std::string outPathStr = outPath.string();
                        ApplyComponentEdit<SplatComp>(
                            w, e, n, [&outPathStr](SplatComp& u) { u.SetAssetPath(outPathStr); });
                        Engine::Renderer::GaussianSplatExtractionSystem::ClearEntityRegionTable(
                            w->GetWorldId(), e.Bits());
                        Engine::Renderer::GaussianSplatExtractionSystem::InvalidateAllCaches();
                        LOG_INFO("Create Demo Splat Cloud: saved {} splats to '{}'", demo.Size(), outPathStr);
                    }))
            {
                demoBtn->AddClass("inspector-button");
            }

            if (Button* segBtn = InspectorUI::AddActionButton(
                    ctx.Parent, "inspector-button-row", "Segment Primary Region",
                    [w, e, loadEditableCloud]()
                    {
                        std::string err;
                        const auto loaded = loadEditableCloud(w, e, &err);
                        if (!loaded || loaded->Empty())
                        {
                            LOG_WARNING("Segment Primary Region: {}", err.empty() ? "empty cloud" : err);
                            return;
                        }
                        const GaussianSplatting::SplatOccupancyGrid grid =
                            GaussianSplatting::SplatOccupancyGrid::Build(*loaded, 0.25f);
                        if (grid.Cells.empty())
                            return;
                        uint32 seedIdx = 0u;
                        int32 maxY = grid.Cells[0].Cell.Y;
                        for (uint32 i = 1u; i < static_cast<uint32>(grid.Cells.size()); ++i)
                        {
                            if (grid.Cells[i].Cell.Y > maxY)
                            {
                                maxY = grid.Cells[i].Cell.Y;
                                seedIdx = i;
                            }
                        }
                        const GaussianSplatting::SplatRegionSelection sel =
                            GaussianSplatting::GrowConnectedRegion(grid, seedIdx);
                        if (sel.SplatIndices.empty())
                            return;
                        auto nextTable = std::make_shared<GaussianSplatting::SplatRegionTable>();
                        if (const auto existing =
                                Engine::Renderer::GaussianSplatExtractionSystem::GetEntityRegionTable(
                                    w->GetWorldId(), e.Bits()))
                        {
                            *nextTable = *existing;
                        }
                        const uint32 newId = nextTable->CreateRegionFromSelection(*loaded, sel);
                        Engine::Renderer::GaussianSplatExtractionSystem::SetEntityRegionTable(
                            w->GetWorldId(), e.Bits(), nextTable);
                        LOG_INFO("Segment Primary Region: created region {} ({} splats)",
                                 newId, sel.SplatIndices.size());
                    }))
            {
                segBtn->AddClass("inspector-button");
            }

            if (Button* dupBtn = InspectorUI::AddActionButton(
                    ctx.Parent, "inspector-button-row", "Duplicate Last Region (+2m X)",
                    [w, e, loadEditableCloud]()
                    {
                        const auto existing =
                            Engine::Renderer::GaussianSplatExtractionSystem::GetEntityRegionTable(
                                w->GetWorldId(), e.Bits());
                        if (!existing || existing->Regions.size() <= 1u)
                        {
                            LOG_INFO("Duplicate Last Region: segment a region first");
                            return;
                        }
                        std::string err;
                        const auto loaded = loadEditableCloud(w, e, &err);
                        if (!loaded || loaded->Empty())
                            return;
                        auto nextCloud = std::make_shared<GaussianSplatting::SplatCloud>(*loaded);
                        auto nextTable = std::make_shared<GaussianSplatting::SplatRegionTable>(*existing);
                        const uint32 srcId = static_cast<uint32>(nextTable->Regions.size() - 1u);
                        const uint32 dupId = nextTable->DuplicateRegion(*nextCloud, srcId, {2.0f, 0.0f, 0.0f});
                        Engine::Renderer::GaussianSplatExtractionSystem::SetEntityCloudOverride(
                            w->GetWorldId(), e.Bits(), nextCloud, nextTable);
                        LOG_INFO("Duplicate Last Region: duplicated region {} -> {} (cloud now {} splats)",
                                 srcId, dupId, nextCloud->Size());
                    }))
            {
                dupBtn->AddClass("inspector-button");
            }

            if (Button* visBtn = InspectorUI::AddActionButton(
                    ctx.Parent, "inspector-button-row", "Toggle Last Region Visibility",
                    [w, e]()
                    {
                        if (!w)
                            return;
                        const auto existing =
                            Engine::Renderer::GaussianSplatExtractionSystem::GetEntityRegionTable(
                                w->GetWorldId(), e.Bits());
                        if (!existing || existing->Regions.size() <= 1u)
                        {
                            LOG_INFO("Toggle Last Region Visibility: segment a region first");
                            return;
                        }
                        auto nextTable = std::make_shared<GaussianSplatting::SplatRegionTable>(*existing);
                        const uint32 lastId = static_cast<uint32>(nextTable->Regions.size() - 1u);
                        const bool nextVisible = !nextTable->Regions[lastId].Visible;
                        nextTable->SetRegionVisible(lastId, nextVisible);
                        Engine::Renderer::GaussianSplatExtractionSystem::SetEntityRegionTable(
                            w->GetWorldId(), e.Bits(), nextTable);
                        LOG_INFO("Toggle Last Region Visibility: region {} visible={}", lastId, nextVisible);
                    }))
            {
                visBtn->AddClass("inspector-button");
            }

            if (Button* shadowBtn = InspectorUI::AddActionButton(
                    ctx.Parent, "inspector-button-row", "Generate Shadow Proxies",
                    [w, e]()
                    {
                        if (!w)
                            return;
                        const size_t count = SyncSplatShadowProxies(
                            *w, EngineCore::GetInstance().GetRenderServices(), e);
                        LOG_INFO("Generate Shadow Proxies: spawned {} ShadowsOnly proxy boxes", count);
                    }))
            {
                shadowBtn->AddClass("inspector-button");
            }

            if (liveRegions && liveRegions->Regions.size() > 1u)
            {
                for (uint32 rid = 1u; rid < static_cast<uint32>(liveRegions->Regions.size()); ++rid)
                {
                    const auto& reg = liveRegions->Regions[rid];
                    const size_t splatCount = static_cast<size_t>(std::count(
                        liveRegions->SplatRegionIds.begin(), liveRegions->SplatRegionIds.end(), rid));
                    const std::string label = "Region #" + std::to_string(rid);
                    InspectorUI::AddLine(ctx.Parent, label + " (" + std::to_string(splatCount) + " splats)");

                    AddToggleRow(
                        ctx.Parent, label + " Visible", reg.Visible,
                        [w, e, rid](bool v)
                        {
                            if (!w)
                                return;
                            const auto curTable =
                                Engine::Renderer::GaussianSplatExtractionSystem::GetEntityRegionTable(
                                    w->GetWorldId(), e.Bits());
                            if (!curTable || rid >= curTable->Regions.size())
                                return;
                            auto nextTable = std::make_shared<GaussianSplatting::SplatRegionTable>(*curTable);
                            nextTable->SetRegionVisible(rid, v);
                            Engine::Renderer::GaussianSplatExtractionSystem::SetEntityRegionTable(
                                w->GetWorldId(), e.Bits(), nextTable);
                            SyncSplatShadowProxies(*w, EngineCore::GetInstance().GetRenderServices(), e);
                        },
                        "Toggle visibility of this segmented splat region.");

                    AddFloatRowWithDrag(
                        ctx.Parent, label + " Opacity", reg.OpacityScale, [](float) {},
                        [w, e, rid](float v)
                        {
                            if (!w)
                                return;
                            const auto curTable =
                                Engine::Renderer::GaussianSplatExtractionSystem::GetEntityRegionTable(
                                    w->GetWorldId(), e.Bits());
                            if (!curTable || rid >= curTable->Regions.size())
                                return;
                            auto nextTable = std::make_shared<GaussianSplatting::SplatRegionTable>(*curTable);
                            nextTable->Regions[rid].OpacityScale = std::clamp(v, 0.0f, 2.0f);
                            Engine::Renderer::GaussianSplatExtractionSystem::SetEntityRegionTable(
                                w->GetWorldId(), e.Bits(), nextTable);
                        },
                        1.0f, "Opacity multiplier for this segmented splat region.", 0.0f, 2.0f);

                    if (Button* dupRegBtn = InspectorUI::AddActionButton(
                            ctx.Parent, "inspector-button-row", "Duplicate " + label + " (+2m X)",
                            [w, e, rid, loadEditableCloud]()
                            {
                                if (!w)
                                    return;
                                const auto curTable =
                                    Engine::Renderer::GaussianSplatExtractionSystem::GetEntityRegionTable(
                                        w->GetWorldId(), e.Bits());
                                if (!curTable || rid >= curTable->Regions.size())
                                    return;
                                std::string err;
                                const auto loaded = loadEditableCloud(w, e, &err);
                                if (!loaded || loaded->Empty())
                                    return;
                                auto nextCloud = std::make_shared<GaussianSplatting::SplatCloud>(*loaded);
                                auto nextTable = std::make_shared<GaussianSplatting::SplatRegionTable>(*curTable);
                                nextTable->DuplicateRegion(*nextCloud, rid, {2.0f, 0.0f, 0.0f});
                                Engine::Renderer::GaussianSplatExtractionSystem::SetEntityCloudOverride(
                                    w->GetWorldId(), e.Bits(), nextCloud, nextTable);
                                SyncSplatShadowProxies(*w, EngineCore::GetInstance().GetRenderServices(), e);
                            }))
                    {
                        dupRegBtn->AddClass("inspector-button");
                    }
                }
            }

            if (Button* colBtn = InspectorUI::AddActionButton(
                    ctx.Parent, "inspector-button-row", "Generate Collision Boxes",
                    [w, e, loadEditableCloud]()
                    {
                        std::string err;
                        const auto loaded = loadEditableCloud(w, e, &err);
                        if (!loaded || loaded->Empty())
                        {
                            LOG_WARNING("Generate Collision Boxes: {}", err.empty() ? "empty cloud" : err);
                            return;
                        }
                        const auto existing =
                            Engine::Renderer::GaussianSplatExtractionSystem::GetEntityRegionTable(
                                w->GetWorldId(), e.Bits());
                        const GaussianSplatting::SplatCloud effectiveCloud =
                            existing ? existing->BakeTransformedCloud(*loaded) : *loaded;
                        const GaussianSplatting::SplatOccupancyGrid grid =
                            GaussianSplatting::SplatOccupancyGrid::Build(effectiveCloud, 0.25f);
                        const std::vector<Mathematics::AABB> boxes = grid.ExtractCollisionBoxes(64u);

                        std::vector<ECS::EntityHandle> oldColliders;
                        w->Query<ECS::Read<Components::Parent>, ECS::Read<Components::Name>>()
                            .Each([&](ECS::EntityHandle child,
                                      const Components::Parent& parent,
                                      const Components::Name& name)
                                  {
                                      if (parent.Entity == e &&
                                          name.View().starts_with("SplatCollider_"))
                                      {
                                          oldColliders.push_back(child);
                                      }
                                  });
                        for (ECS::EntityHandle oldChild : oldColliders)
                            w->DestroyEntity(oldChild);

                        for (size_t i = 0u; i < boxes.size(); ++i)
                        {
                            const Mathematics::AABB& b = boxes[i];
                            const Mathematics::Vector3 center = (b.min + b.max) * 0.5f;
                            const Mathematics::Vector3 half = (b.max - b.min) * 0.5f;

                            const ECS::EntityHandle child = w->CreateEntity();
                            w->AddComponentImmediate(child,
                                                     Components::MakeName("SplatCollider_" + std::to_string(i)));
                            w->AddComponentImmediate(child, Components::Parent{e});

                            Components::Transform xf{};
                            xf.Position = Mathematics::WorldPosition(center.x, center.y, center.z);
                            xf.Basis = Mathematics::Matrix3x3::Identity();
                            w->AddComponentImmediate(child, xf);

                            Components::PhysicsBody body{};
                            body.motionType = Physics::MotionType::Static;
                            w->AddComponentImmediate(child, body);

                            Components::PhysicsCollider collider{};
                            collider.layer = Physics::Layers::Static;
                            w->AddComponentImmediate(child, collider);

                            Components::BoxColliderShape box{};
                            box.halfExtentsX = std::max(half.x, 0.01f);
                            box.halfExtentsY = std::max(half.y, 0.01f);
                            box.halfExtentsZ = std::max(half.z, 0.01f);
                            w->AddComponentImmediate(child, box);
                        }
                        LOG_INFO("Generate Collision Boxes: spawned {} static box colliders", boxes.size());
                    }))
            {
                colBtn->AddClass("inspector-button");
            }

            if (Button* bakeSogBtn = InspectorUI::AddActionButton(
                    ctx.Parent, "inspector-button-row", "Bake Edited Regions to .sog",
                    [w, e, n, loadEditableCloud]()
                    {
                        if (!w)
                            return;
                        const auto* cur = w->GetComponent<SplatComp>(e);
                        if (!cur || cur->AssetPath[0] == '\0')
                            return;
                        std::string err;
                        const auto loaded = loadEditableCloud(w, e, &err);
                        if (!loaded || loaded->Empty())
                        {
                            LOG_WARNING("Bake Edited Regions to .sog: {}", err.empty() ? "empty cloud" : err);
                            return;
                        }
                        const auto existing =
                            Engine::Renderer::GaussianSplatExtractionSystem::GetEntityRegionTable(
                                w->GetWorldId(), e.Bits());
                        const GaussianSplatting::SplatCloud baked =
                            existing ? existing->BakeTransformedCloud(*loaded) : *loaded;
                        const std::vector<uint8> sogBytes = GaussianSplatting::SaveSplatCloudToSog(baked);

                        std::filesystem::path srcPath(cur->AssetPath);
                        std::error_code ec;
                        if (!std::filesystem::exists(srcPath, ec) && srcPath.is_relative())
                        {
                            if (const AssetManager* am = EngineCore::GetInstance().TryGetAssetManager())
                                srcPath = am->ResolveAssetPath(cur->AssetPath);
                        }
                        const std::filesystem::path outPath =
                            srcPath.parent_path() / (srcPath.stem().string() + "_edited.sog");
                        std::ofstream out(outPath, std::ios::binary | std::ios::trunc);
                        if (!out)
                        {
                            LOG_WARNING("Bake Edited Regions to .sog: failed to write '{}'", outPath.string());
                            return;
                        }
                        out.write(reinterpret_cast<const char*>(sogBytes.data()),
                                  static_cast<std::streamsize>(sogBytes.size()));
                        out.close();

                        const std::string outPathStr = outPath.string();
                        ApplyComponentEdit<SplatComp>(
                            w, e, n, [&outPathStr](SplatComp& u) { u.SetAssetPath(outPathStr); });
                        Engine::Renderer::GaussianSplatExtractionSystem::ClearEntityRegionTable(
                            w->GetWorldId(), e.Bits());
                        Engine::Renderer::GaussianSplatExtractionSystem::InvalidateAllCaches();
                        LOG_INFO("Bake Edited Regions to .sog: saved {} splats ({} bytes) to '{}'",
                                 baked.Size(), sogBytes.size(), outPathStr);
                    }))
            {
                bakeSogBtn->AddClass("inspector-button");
            }

            if (Button* button = InspectorUI::AddActionButton(
                    ctx.Parent, "inspector-button-row", "Bake Splat Surface Mesh",
                    [w, e]()
                    {
                        if (!w)
                            return;
                        const auto* cur = w->GetComponent<SplatComp>(e);
                        if (!cur || cur->AssetPath[0] == '\0')
                            return;
                        std::string err;
                        const auto loaded = Engine::Renderer::GaussianSplatExtractionSystem::LoadSplatCloudFromAssetPath(
                            cur->AssetPath, &err);
                        if (!loaded || loaded->Empty())
                        {
                            LOG_WARNING("BakeSplatSurfaceMesh: {}", err.empty() ? "empty cloud" : err);
                            return;
                        }
                        const Mesh baked = BakeSplatSurfaceMesh(*loaded);
                        LOG_INFO("BakeSplatSurfaceMesh: baked {} vertices and {} indices from '{}' ({} splats)",
                                 baked.Vertices.size(), baked.Indices.size(), cur->AssetPath, loaded->Size());
                    }))
            {
                button->AddClass("inspector-button");
            }
        });
}

void RegisterUIDocumentInspector()
{
    RegisterComponentTrait<Components::UIDocument>("UI Document", "UI", "inspector-section-icon-default");

    using namespace InspectorDrag;
    using UiComp = Components::UIDocument;

    InspectorRegistry::Get().RegisterComponentInspector<UiComp>(
        [](const InspectorContext& ctx)
        {
            if (!ctx.Parent || !ctx.World || !ctx.Entity.IsValid())
                return;
            const auto* comp = ctx.World->GetComponent<UiComp>(ctx.Entity);
            if (!comp)
                return;
            ECS::World* w = ctx.World;
            ECS::EntityHandle e = ctx.Entity;
            Editor::EditorChangeNotifications* n = ctx.ChangeNotifications;
            AssetManager* assets = EngineCore::GetInstance().TryGetAssetManager();
            AssetRegistry* registry = assets ? &assets->GetRegistry() : nullptr;

            InspectorUI::AddAssetFieldRow(
                ctx.Parent, "Layout (.uxml)", comp->Layout.ToGuid(), {AssetType::UILayout}, registry,
                [w, e, n](const GUID& guid)
                { ApplyComponentEdit<UiComp>(w, e, n, [guid](UiComp& u) { u.Layout.Set(guid); }); });

            InspectorUI::AddAssetFieldRow(
                ctx.Parent, "Style (.css)", comp->Style.ToGuid(), {AssetType::UIStyle}, registry,
                [w, e, n](const GUID& guid)
                { ApplyComponentEdit<UiComp>(w, e, n, [guid](UiComp& u) { u.Style.Set(guid); }); });

            if (auto* modeField = InspectorUI::AddEnumRow(ctx.Parent, "Render Mode", kUiRenderModes, comp->RenderMode))
            {
                modeField->SetOnValueChanged(
                    [w, e, n](Components::UIRenderMode v)
                    { ApplyComponentEdit<UiComp>(w, e, n, [v](UiComp& u) { u.RenderMode = v; }); });
            }

            if (auto* spaceField = InspectorUI::AddEnumRow(
                    ctx.Parent, "Render Space", kUiRenderSpaces, comp->RenderSpace))
            {
                spaceField->SetOnValueChanged(
                    [w, e, n](Components::UIRenderSpace v)
                    { ApplyComponentEdit<UiComp>(w, e, n, [v](UiComp& u) { u.RenderSpace = v; }); });
            }

            AddIntRowWithDrag(
                ctx.Parent, "Sort Order", comp->SortOrder, [](int) {},
                [w, e, n](int v) { ApplyComponentEdit<UiComp>(w, e, n, [v](UiComp& u) { u.SortOrder = v; }); },
                0);

            AddFloatRowWithDrag(
                ctx.Parent, "Panel Width (m)", comp->PanelWidthMeters, [](float) {},
                [w, e, n](float v)
                {
                    ApplyComponentEdit<UiComp>(
                        w, e, n, [v](UiComp& u) { u.PanelWidthMeters = std::max(0.05f, v); });
                },
                1.6f, nullptr, 0.05f, 50.0f);

            AddFloatRowWithDrag(
                ctx.Parent, "Panel Height (m)", comp->PanelHeightMeters, [](float) {},
                [w, e, n](float v)
                {
                    ApplyComponentEdit<UiComp>(
                        w, e, n, [v](UiComp& u) { u.PanelHeightMeters = std::max(0.05f, v); });
                },
                0.9f, nullptr, 0.05f, 50.0f);

            AddFloatRowWithDrag(
                ctx.Parent, "Pixels Per Meter", comp->PixelsPerMeter, [](float) {},
                [w, e, n](float v)
                {
                    ApplyComponentEdit<UiComp>(
                        w, e, n, [v](UiComp& u) { u.PixelsPerMeter = std::clamp(v, 32.0f, 2048.0f); });
                },
                600.0f, nullptr, 32.0f, 2048.0f);

            AddToggleRow(
                ctx.Parent, "World Double Sided", comp->WorldDoubleSided,
                [w, e, n](bool v)
                { ApplyComponentEdit<UiComp>(w, e, n, [v](UiComp& u) { u.WorldDoubleSided = v; }); });

            AddToggleRow(
                ctx.Parent, "World Lit", comp->WorldLit,
                [w, e, n](bool v) { ApplyComponentEdit<UiComp>(w, e, n, [v](UiComp& u) { u.WorldLit = v; }); });
        });
}

void RegisterProceduralWorldInspectors()
{
    RegisterComponentTrait<Components::FlockAgent>("Flock Agent", "World", "inspector-section-icon-default");
    RegisterComponentTrait<Components::RotorDownwash>("Rotor Downwash", "World", "inspector-section-icon-default");
    RegisterComponentTrait<Components::VesselWake>("Vessel Wake", "World", "inspector-section-icon-default");
    RegisterComponentTrait<Components::ConveyorBelt>("Conveyor Belt", "World", "inspector-section-icon-default");

    using namespace InspectorDrag;

    InspectorRegistry::Get().RegisterComponentInspector<Components::FlockAgent>(
        [](const InspectorContext& ctx)
        {
            const auto* comp = ctx.World ? ctx.World->GetComponent<Components::FlockAgent>(ctx.Entity) : nullptr;
            if (!ctx.Parent || !comp)
                return;
            ECS::World* w = ctx.World;
            ECS::EntityHandle e = ctx.Entity;
            Editor::EditorChangeNotifications* n = ctx.ChangeNotifications;

            AddToggleRow(ctx.Parent, "Active", comp->Active,
                         [w, e, n](bool v)
                         { ApplyComponentEdit<Components::FlockAgent>(w, e, n, [v](auto& u) { u.Active = v; }); });
            AddFloatRowWithDrag(ctx.Parent, "Max Speed", comp->MaxSpeed, [](float) {},
                                [w, e, n](float v)
                                { ApplyComponentEdit<Components::FlockAgent>(w, e, n, [v](auto& u) { u.MaxSpeed = std::max(0.1f, v); }); },
                                8.0f, nullptr, 0.1f, 100.0f);
            AddFloatRowWithDrag(ctx.Parent, "Neighbor Radius", comp->NeighborRadius, [](float) {},
                                [w, e, n](float v)
                                { ApplyComponentEdit<Components::FlockAgent>(w, e, n, [v](auto& u) { u.NeighborRadius = std::max(0.2f, v); }); },
                                5.0f, nullptr, 0.2f, 50.0f);
            AddFloatRowWithDrag(ctx.Parent, "Separation Weight", comp->SeparationWeight, [](float) {},
                                [w, e, n](float v)
                                { ApplyComponentEdit<Components::FlockAgent>(w, e, n, [v](auto& u) { u.SeparationWeight = std::max(0.0f, v); }); },
                                1.8f, nullptr, 0.0f, 20.0f);
            AddFloatRowWithDrag(ctx.Parent, "Alignment Weight", comp->AlignmentWeight, [](float) {},
                                [w, e, n](float v)
                                { ApplyComponentEdit<Components::FlockAgent>(w, e, n, [v](auto& u) { u.AlignmentWeight = std::max(0.0f, v); }); },
                                1.0f, nullptr, 0.0f, 20.0f);
            AddFloatRowWithDrag(ctx.Parent, "Cohesion Weight", comp->CohesionWeight, [](float) {},
                                [w, e, n](float v)
                                { ApplyComponentEdit<Components::FlockAgent>(w, e, n, [v](auto& u) { u.CohesionWeight = std::max(0.0f, v); }); },
                                1.0f, nullptr, 0.0f, 20.0f);
        });

    InspectorRegistry::Get().RegisterComponentInspector<Components::RotorDownwash>(
        [](const InspectorContext& ctx)
        {
            const auto* comp = ctx.World ? ctx.World->GetComponent<Components::RotorDownwash>(ctx.Entity) : nullptr;
            if (!ctx.Parent || !comp)
                return;
            ECS::World* w = ctx.World;
            ECS::EntityHandle e = ctx.Entity;
            Editor::EditorChangeNotifications* n = ctx.ChangeNotifications;

            AddToggleRow(ctx.Parent, "Active", comp->Active,
                         [w, e, n](bool v)
                         { ApplyComponentEdit<Components::RotorDownwash>(w, e, n, [v](auto& u) { u.Active = v; }); });
            AddFloatRowWithDrag(ctx.Parent, "Rotor Radius (m)", comp->RotorRadiusMeters, [](float) {},
                                [w, e, n](float v)
                                { ApplyComponentEdit<Components::RotorDownwash>(w, e, n, [v](auto& u) { u.RotorRadiusMeters = std::max(0.1f, v); }); },
                                4.0f, nullptr, 0.1f, 30.0f);
            AddFloatRowWithDrag(ctx.Parent, "Induced Speed (m/s)", comp->InducedVelocityMps, [](float) {},
                                [w, e, n](float v)
                                { ApplyComponentEdit<Components::RotorDownwash>(w, e, n, [v](auto& u) { u.InducedVelocityMps = std::max(0.0f, v); }); },
                                18.0f, nullptr, 0.0f, 100.0f);
            AddFloatRowWithDrag(ctx.Parent, "Ground Y", comp->GroundY, [](float) {},
                                [w, e, n](float v)
                                { ApplyComponentEdit<Components::RotorDownwash>(w, e, n, [v](auto& u) { u.GroundY = v; }); },
                                0.0f);
            AddToggleRow(ctx.Parent, "Emit Dust Media", comp->EmitDustMedia,
                         [w, e, n](bool v)
                         { ApplyComponentEdit<Components::RotorDownwash>(w, e, n, [v](auto& u) { u.EmitDustMedia = v; }); });
        });

    InspectorRegistry::Get().RegisterComponentInspector<Components::VesselWake>(
        [](const InspectorContext& ctx)
        {
            const auto* comp = ctx.World ? ctx.World->GetComponent<Components::VesselWake>(ctx.Entity) : nullptr;
            if (!ctx.Parent || !comp)
                return;
            ECS::World* w = ctx.World;
            ECS::EntityHandle e = ctx.Entity;
            Editor::EditorChangeNotifications* n = ctx.ChangeNotifications;

            AddToggleRow(ctx.Parent, "Active", comp->Active,
                         [w, e, n](bool v)
                         { ApplyComponentEdit<Components::VesselWake>(w, e, n, [v](auto& u) { u.Active = v; }); });
            AddFloatRowWithDrag(ctx.Parent, "Beam (m)", comp->BeamMeters, [](float) {},
                                [w, e, n](float v)
                                { ApplyComponentEdit<Components::VesselWake>(w, e, n, [v](auto& u) { u.BeamMeters = std::max(0.1f, v); }); },
                                2.0f, nullptr, 0.1f, 30.0f);
            AddFloatRowWithDrag(ctx.Parent, "Impulse Strength", comp->ImpulseStrength, [](float) {},
                                [w, e, n](float v)
                                { ApplyComponentEdit<Components::VesselWake>(w, e, n, [v](auto& u) { u.ImpulseStrength = std::max(0.0f, v); }); },
                                0.12f, nullptr, 0.0f, 5.0f);
        });

    InspectorRegistry::Get().RegisterComponentInspector<Components::ConveyorBelt>(
        [](const InspectorContext& ctx)
        {
            const auto* comp = ctx.World ? ctx.World->GetComponent<Components::ConveyorBelt>(ctx.Entity) : nullptr;
            if (!ctx.Parent || !comp)
                return;
            ECS::World* w = ctx.World;
            ECS::EntityHandle e = ctx.Entity;
            Editor::EditorChangeNotifications* n = ctx.ChangeNotifications;

            AddToggleRow(ctx.Parent, "Active", comp->Active,
                         [w, e, n](bool v)
                         { ApplyComponentEdit<Components::ConveyorBelt>(w, e, n, [v](auto& u) { u.Active = v; }); });
            AddFloatRowWithDrag(ctx.Parent, "Speed (m/s)", comp->SpeedMps, [](float) {},
                                [w, e, n](float v)
                                { ApplyComponentEdit<Components::ConveyorBelt>(w, e, n, [v](auto& u) { u.SpeedMps = v; }); },
                                2.0f);
        });
}

void RegisterPhysicsPolishInspectors()
{
    RegisterComponentTrait<Components::ConvexMeshCollider>(
        "Convex Mesh Collider", "Physics", "inspector-section-icon-default");
    RegisterComponentTrait<Components::GranularEmitter>(
        "Granular Emitter", "Physics", "inspector-section-icon-default");

    using namespace InspectorDrag;

    InspectorRegistry::Get().RegisterComponentInspector<Components::ConvexMeshCollider>(
        [](const InspectorContext& ctx)
        {
            const auto* comp = ctx.World ? ctx.World->GetComponent<Components::ConvexMeshCollider>(ctx.Entity) : nullptr;
            if (!ctx.Parent || !comp)
                return;
            ECS::World* w = ctx.World;
            ECS::EntityHandle e = ctx.Entity;
            Editor::EditorChangeNotifications* n = ctx.ChangeNotifications;
            AssetManager* assets = EngineCore::GetInstance().TryGetAssetManager();
            AssetRegistry* registry = assets ? &assets->GetRegistry() : nullptr;

            InspectorUI::AddAssetFieldRow(
                ctx.Parent, "Source Model", comp->Model.ToGuid(), {AssetType::Model}, registry,
                [w, e, n](const GUID& guid)
                {
                    ApplyComponentEdit<Components::ConvexMeshCollider>(
                        w, e, n,
                        [guid](Components::ConvexMeshCollider& u)
                        {
                            u.Model.Set(guid);
                            u.Dirty = true;
                        });
                });
            AddIntRowWithDrag(
                ctx.Parent, "Max Hulls", static_cast<int>(comp->MaxHulls), [](int) {},
                [w, e, n](int v)
                {
                    ApplyComponentEdit<Components::ConvexMeshCollider>(
                        w, e, n,
                        [v](Components::ConvexMeshCollider& u)
                        {
                            u.MaxHulls = static_cast<uint32>(std::clamp(v, 1, 32));
                            u.Dirty = true;
                        });
                },
                8)->SetRange(1, 32);
            AddFloatRowWithDrag(
                ctx.Parent, "Concavity", comp->Concavity, [](float) {},
                [w, e, n](float v)
                {
                    ApplyComponentEdit<Components::ConvexMeshCollider>(
                        w, e, n,
                        [v](Components::ConvexMeshCollider& u)
                        {
                            u.Concavity = std::clamp(v, 0.005f, 0.5f);
                            u.Dirty = true;
                        });
                },
                0.05f, nullptr, 0.005f, 0.5f);
        });

    InspectorRegistry::Get().RegisterComponentInspector<Components::GranularEmitter>(
        [](const InspectorContext& ctx)
        {
            const auto* comp = ctx.World ? ctx.World->GetComponent<Components::GranularEmitter>(ctx.Entity) : nullptr;
            if (!ctx.Parent || !comp)
                return;
            ECS::World* w = ctx.World;
            ECS::EntityHandle e = ctx.Entity;
            Editor::EditorChangeNotifications* n = ctx.ChangeNotifications;

            AddToggleRow(ctx.Parent, "Enabled", comp->Enabled,
                         [w, e, n](bool v)
                         { ApplyComponentEdit<Components::GranularEmitter>(w, e, n, [v](auto& u) { u.Enabled = v; }); });
            AddFloatRowWithDrag(ctx.Parent, "Grain Radius (m)", comp->GrainRadius, [](float) {},
                                [w, e, n](float v)
                                { ApplyComponentEdit<Components::GranularEmitter>(w, e, n, [v](auto& u) { u.GrainRadius = std::clamp(v, 0.01f, 0.5f); }); },
                                0.05f, nullptr, 0.01f, 0.5f);
            AddFloatRowWithDrag(ctx.Parent, "Emit Rate (/s)", comp->EmitRate, [](float) {},
                                [w, e, n](float v)
                                { ApplyComponentEdit<Components::GranularEmitter>(w, e, n, [v](auto& u) { u.EmitRate = std::clamp(v, 0.0f, 2000.0f); }); },
                                120.0f, nullptr, 0.0f, 2000.0f);
            AddFloatRowWithDrag(ctx.Parent, "Floor Y", comp->FloorY, [](float) {},
                                [w, e, n](float v)
                                { ApplyComponentEdit<Components::GranularEmitter>(w, e, n, [v](auto& u) { u.FloorY = v; }); },
                                0.0f);
            AddToggleRow(ctx.Parent, "Emit Media Stamps", comp->EmitMediaStamps,
                         [w, e, n](bool v)
                         { ApplyComponentEdit<Components::GranularEmitter>(w, e, n, [v](auto& u) { u.EmitMediaStamps = v; }); });
        });
}

void RegisterThreeppFeatureInspectors()
{
    RegisterGaussianSplatRendererInspector();
    RegisterUIDocumentInspector();
    RegisterProceduralWorldInspectors();
    RegisterPhysicsPolishInspectors();
    Editor::SceneTools::RegisterProceduralWorldGizmos();
    Editor::SceneTools::RegisterWorldSpaceUIGizmo();
}

} // namespace GameEngine
