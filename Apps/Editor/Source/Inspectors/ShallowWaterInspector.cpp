#include "Inspectors/BuiltInInspectorRegistration.h"

#include "Components/Rendering/ShallowWater.h"
#include "Components/Transform.h"
#include "Core/Engine.h"
#include "Editor/Entities/EditorComponentTraits.h"
#include "Engine/Rendering/RenderServices.h"
#include "InspectorRegistry.h"
#include "Inspectors/DefaultComponentInspector.h"
#include "Inspectors/InspectorComponent/InspectorComponentRowHelpers.h"
#include "Inspectors/InspectorComponent/InspectorComponentSection.h"
#include "Inspectors/InspectorUIHelpers.h"
#include "Ocean/ShallowWaterRenderFeature.h"
#include "UI/Controls/Foldout.h"

#include <array>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace GameEngine
{
namespace
{

using Components::ShallowWater;

struct ShallowWaterPresetSpec
{
    const char* Name;
    const char* Tooltip;
    void (*Apply)(ShallowWater&);
};

void SetAllLayers(ShallowWater& s, float value)
{
    s.Transparency = value;
    s.Absorption = value;
    s.Reflections = value;
    s.Fresnel = value;
    s.Waves = value;
    s.Refraction = value;
    s.Caustics = value;
    s.FineRipples = value;
    s.Sunlight = value;
    s.Foam = value;
    s.Spray = value;
}

void ApplyForestPond(ShallowWater& s)
{
    SetAllLayers(s, 1.0f);
    s.WaveSpeed = 1.48f;
    s.SwellAmplitude = 1.0f;
    s.FoamDecay = 0.934f;
    s.AbsorptionCoefficients = {2.96f, 1.10f, 0.84f, 1.0f};
    s.HazeDark = {0.002f, 0.048f, 0.056f, 1.0f};
    s.HazeLight = {0.006f, 0.137f, 0.146f, 1.0f};
    s.PlanarReflections = true;
}

void ApplyCrystalSpring(ShallowWater& s)
{
    SetAllLayers(s, 1.0f);
    s.WaveSpeed = 1.25f;
    s.SwellAmplitude = 0.45f;
    s.AbsorptionCoefficients = {1.35f, 0.42f, 0.28f, 1.0f};
    s.HazeDark = {0.004f, 0.068f, 0.088f, 1.0f};
    s.HazeLight = {0.012f, 0.185f, 0.215f, 1.0f};
    s.PlanarReflections = true;
}

void ApplyTurbulentBasin(ShallowWater& s)
{
    SetAllLayers(s, 1.0f);
    s.WaveSpeed = 2.05f;
    s.SwellAmplitude = 1.85f;
    s.FoamDecay = 0.958f;
    s.AmbientSplashInterval = 1.6f;
    s.PlanarReflections = true;
}

void ApplyFlatBreakdown(ShallowWater& s)
{
    SetAllLayers(s, 0.0f);
}

constexpr std::array<ShallowWaterPresetSpec, 4> kPresets{{
    {"Forest Pond", "Upstream Water Shader Lab pond defaults with all eleven layers enabled.", ApplyForestPond},
    {"Crystal Spring", "Clear calm spring water tuned for bed refraction and Voronoi caustics.", ApplyCrystalSpring},
    {"Turbulent Basin", "Energetic waves, longer-lived foam, and periodic ambient splashes.", ApplyTurbulentBasin},
    {"Flat Breakdown", "Disable all eleven effect layers to start from the flat OpeningBlue film.", ApplyFlatBreakdown},
}};

constexpr std::array<std::string_view, 4> kFootprintFields{
    "Shape", "HalfExtents", "GridResolution", "EdgeFeather"};
constexpr std::array<std::string_view, 11> kLayerFields{
    "Transparency", "Absorption", "Reflections", "Fresnel", "Waves", "Refraction",
    "Caustics", "FineRipples", "Sunlight", "Foam", "Spray"};
constexpr std::array<std::string_view, 5> kOpticsFields{
    "AbsorptionCoefficients", "HazeDark", "HazeLight", "OpeningBlue", "CausticReferenceDepth"};
constexpr std::array<std::string_view, 6> kWaveReflectionFields{
    "WaveSpeed", "SwellAmplitude", "FoamDecay", "PlanarReflections", "PlanarReflectionScale", "UseGpuWaveSolver"};
constexpr std::array<std::string_view, 4> kInteractionFields{
    "AutoSplashPhysicsBodies", "InteractionHeightBand", "BodyRadius", "AmbientSplashInterval"};

Ocean::ShallowWaterRenderFeature* FindShallowWaterFeature()
{
    auto* services = EngineCore::GetInstance().GetRenderServices();
    return services ? services->GetFeature<Ocean::ShallowWaterRenderFeature>() : nullptr;
}

UIElement* AddSection(const InspectorContext& ctx, std::string_view key, std::string_view title,
                      std::span<const std::string_view> fields, bool expanded = true)
{
    auto* section = InspectorUI::AddComponentSection(ctx.Parent, key, title, expanded);
    InspectorContext rows = ctx;
    rows.Parent = section->GetContentContainer();
    RenderReflectedFieldRows(rows, ECS::GetComponentTypeId<ShallowWater>(), fields);
    return rows.Parent;
}

void AddLiveActions(const InspectorContext& ctx)
{
    InspectorUI::AddActionButtonRow(
        ctx.Parent, "Splash Test",
        {
            {
                "Splash Center",
                "Trigger a point-tap splash with a Worthington return jet, breaking sheet, and spray.",
                [ctx]()
                {
                    ECS::World* liveWorld = InspectorDrag::LiveInspectedWorld(ctx);
                    auto* feature = FindShallowWaterFeature();
                    if (!liveWorld || !feature)
                        return;
                    const auto* xf = liveWorld->GetComponent<Components::WorldTransform>(ctx.Entity);
                    const float wx = xf ? static_cast<float>(xf->Position.X) : 0.0f;
                    const float wz = xf ? static_cast<float>(xf->Position.Z) : 0.0f;
                    feature->InjectSplash(liveWorld->GetWorldId(), ctx.Entity.Bits(), wx, wz, 1.0f, 0.0f);
                },
            },
            {
                "Drop Entry",
                "Trigger a ball-entry impact producing a tall crown sheet and ballistic droplets.",
                [ctx]()
                {
                    ECS::World* liveWorld = InspectorDrag::LiveInspectedWorld(ctx);
                    auto* feature = FindShallowWaterFeature();
                    if (!liveWorld || !feature)
                        return;
                    const auto* xf = liveWorld->GetComponent<Components::WorldTransform>(ctx.Entity);
                    const float wx = xf ? static_cast<float>(xf->Position.X) : 0.0f;
                    const float wz = xf ? static_cast<float>(xf->Position.Z) : 0.0f;
                    feature->InjectSplash(liveWorld->GetWorldId(), ctx.Entity.Bits(), wx, wz, 1.06f, 0.19f);
                },
            },
            {
                "Clear Waves",
                "Reset all wave heights, foam, sheets, and airborne droplets to calm.",
                [ctx]()
                {
                    ECS::World* liveWorld = InspectorDrag::LiveInspectedWorld(ctx);
                    auto* feature = FindShallowWaterFeature();
                    if (!liveWorld || !feature)
                        return;
                    feature->ClearWaves(liveWorld->GetWorldId(), ctx.Entity.Bits());
                },
            },
        },
        "Test splashes and breaking spray live in the viewport.");

    InspectorUI::AddActionButtonRow(
        ctx.Parent, "Breakdown",
        {
            {
                "Show All Layers",
                "Enable all eleven optical and simulation layers.",
                [ctx]()
                {
                    if (!ctx.World || !ctx.Entity.IsValid())
                        return;
                    InspectorDrag::CommitComponentWithUndo<ShallowWater>(
                        ctx.World, ctx.Entity, ctx.ChangeNotifications, ctx.Undo,
                        "Show All Shallow Water Layers",
                        [](ShallowWater& s) { SetAllLayers(s, 1.0f); });
                    if (ctx.RequestInspectorRefresh)
                        ctx.RequestInspectorRefresh();
                },
            },
            {
                "Flat Blue",
                "Turn off all eleven layers to inspect the base water film.",
                [ctx]()
                {
                    if (!ctx.World || !ctx.Entity.IsValid())
                        return;
                    InspectorDrag::CommitComponentWithUndo<ShallowWater>(
                        ctx.World, ctx.Entity, ctx.ChangeNotifications, ctx.Undo,
                        "Hide All Shallow Water Layers",
                        [](ShallowWater& s) { SetAllLayers(s, 0.0f); });
                    if (ctx.RequestInspectorRefresh)
                        ctx.RequestInspectorRefresh();
                },
            },
        },
        "Toggle between the complete pond and the flat starting layer.");
}

void AddPresets(const InspectorContext& ctx)
{
    auto* section = InspectorUI::AddComponentSection(ctx.Parent, "ShallowWater/Presets", "Presets", false);
    UIElement* content = section->GetContentContainer();
    std::vector<InspectorUI::ActionButtonSpec> row1;
    std::vector<InspectorUI::ActionButtonSpec> row2;
    for (size_t i = 0; i < kPresets.size(); ++i)
    {
        const auto& preset = kPresets[i];
        InspectorUI::ActionButtonSpec spec{
            preset.Name,
            preset.Tooltip,
            [ctx, apply = preset.Apply, name = preset.Name]()
            {
                if (!ctx.World || !ctx.Entity.IsValid())
                    return;
                InspectorDrag::CommitComponentWithUndo<ShallowWater>(
                    ctx.World, ctx.Entity, ctx.ChangeNotifications, ctx.Undo,
                    std::string("Apply Shallow Water Preset: ") + name,
                    [apply](ShallowWater& s) { apply(s); });
                if (ctx.RequestInspectorRefresh)
                    ctx.RequestInspectorRefresh();
            },
        };
        if (i < 2u)
            row1.push_back(std::move(spec));
        else
            row2.push_back(std::move(spec));
    }
    InspectorUI::AddActionRowButtons(content, "inspector-asset-actions", std::move(row1));
    InspectorUI::AddActionRowButtons(content, "inspector-asset-actions", std::move(row2));
}

void BuildShallowWaterInspector(const InspectorContext& ctx)
{
    if (!ctx.Parent || !ctx.World || !ctx.Entity.IsValid())
        return;
    if (!ctx.World->GetComponent<ShallowWater>(ctx.Entity))
        return;

    AddLiveActions(ctx);
    AddPresets(ctx);
    AddSection(ctx, "ShallowWater/Footprint", "Footprint and Grid", kFootprintFields);
    AddSection(ctx, "ShallowWater/Layers", "Layer Breakdown", kLayerFields);
    AddSection(ctx, "ShallowWater/Optics", "Optics and Absorption", kOpticsFields, false);
    AddSection(ctx, "ShallowWater/Waves", "Waves and Reflections", kWaveReflectionFields);
    AddSection(ctx, "ShallowWater/Interaction", "Automatic Interaction", kInteractionFields);
}

} // namespace

void RegisterShallowWaterInspector()
{
    Editor::EditorComponentTraits traits;
    traits.DisplayName = "Shallow Water";
    traits.InspectorCategory = "Rendering";
    traits.InspectorIconClass = "inspector-section-icon-lake";
    Editor::EditorComponentTraitsRegistry::Get().Register(
        ECS::GetComponentTypeId<ShallowWater>(), std::move(traits));

    InspectorRegistry::Get().RegisterComponentInspector<ShallowWater>(BuildShallowWaterInspector);
}

} // namespace GameEngine
