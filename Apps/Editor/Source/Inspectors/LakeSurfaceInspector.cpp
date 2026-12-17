#include "Inspectors/BuiltInInspectorRegistration.h"

#include "Components/Rendering/Lake.h"
#include "InspectorRegistry.h"
#include "Inspectors/DefaultComponentInspector.h"
#include "Inspectors/InspectorComponent/InspectorComponentRowHelpers.h"
#include "Inspectors/InspectorComponent/InspectorComponentSection.h"
#include "Inspectors/InspectorUIHelpers.h"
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

using Components::LakeShape;
using Components::LakeSurface;

struct LakePresetSpec
{
    const char* Name;
    const char* Tooltip;
    void (*Apply)(LakeSurface&);
};

void ApplyAlpineEmerald(LakeSurface& s)
{
    s.Clarity = 1.15f;
    s.Absorption = {0.298f, 0.058f, 0.044f, 1.0f};
    s.BasinTint = {0.0023f, 0.0167f, 0.0144f, 1.0f};
    s.SkyReturnTint = {0.008f, 0.026f, 0.058f, 1.0f};
    s.RefractionStrength = 1.05f;
    s.CausticsStrength = 1.25f;
    s.ShoreFoamWidth = 0.30f;
    s.ShoreFoamStrength = 0.85f;
    s.WetShoreHeight = 0.22f;
    s.PlanarReflections = true;
    s.PlanarReflectionStrength = 0.92f;
}

void ApplyGlacialTurquoise(LakeSurface& s)
{
    s.Clarity = 0.95f;
    s.Absorption = {0.42f, 0.045f, 0.032f, 1.0f};
    s.BasinTint = {0.006f, 0.048f, 0.055f, 1.0f};
    s.SkyReturnTint = {0.018f, 0.072f, 0.11f, 1.0f};
    s.RefractionStrength = 0.95f;
    s.CausticsStrength = 1.45f;
    s.ShoreFoamWidth = 0.28f;
    s.ShoreFoamStrength = 0.78f;
    s.WetShoreHeight = 0.24f;
    s.PlanarReflections = true;
    s.PlanarReflectionStrength = 0.88f;
}

void ApplyMurkyPond(LakeSurface& s)
{
    s.Clarity = 0.35f;
    s.Absorption = {0.58f, 0.36f, 0.62f, 1.0f};
    s.BasinTint = {0.014f, 0.022f, 0.009f, 1.0f};
    s.SkyReturnTint = {0.012f, 0.020f, 0.014f, 1.0f};
    s.RefractionStrength = 0.75f;
    s.CausticsStrength = 0.40f;
    s.ShoreFoamWidth = 0.38f;
    s.ShoreFoamStrength = 0.95f;
    s.WetShoreHeight = 0.32f;
    s.PlanarReflections = true;
    s.PlanarReflectionStrength = 0.70f;
}

void ApplyMirrorTarn(LakeSurface& s)
{
    s.Clarity = 1.80f;
    s.Absorption = {0.21f, 0.042f, 0.028f, 1.0f};
    s.BasinTint = {0.0018f, 0.010f, 0.016f, 1.0f};
    s.SkyReturnTint = {0.006f, 0.022f, 0.062f, 1.0f};
    s.WindSpeed = 0.25f;
    s.SwellAmplitude = 0.20f;
    s.RippleStrength = 0.25f;
    s.PolarizingFilter = false;
    s.CausticsStrength = 0.95f;
    s.ShoreFoamWidth = 0.16f;
    s.ShoreFoamStrength = 0.55f;
    s.PlanarReflections = true;
    s.PlanarReflectionStrength = 1.05f;
}

void ApplyDarkCaldera(LakeSurface& s)
{
    s.Clarity = 1.40f;
    s.Absorption = {0.36f, 0.14f, 0.085f, 1.0f};
    s.BasinTint = {0.0012f, 0.0065f, 0.014f, 1.0f};
    s.SkyReturnTint = {0.004f, 0.018f, 0.048f, 1.0f};
    s.RefractionStrength = 1.0f;
    s.CausticsStrength = 0.80f;
    s.ShoreFoamWidth = 0.24f;
    s.ShoreFoamStrength = 0.75f;
    s.WetShoreHeight = 0.28f;
    s.PlanarReflections = true;
    s.PlanarReflectionStrength = 1.0f;
}

constexpr std::array<LakePresetSpec, 5> kLakePresets{{
    {"Alpine Emerald", "Crystal-clear alpine basin with emerald volumetric scatter.", ApplyAlpineEmerald},
    {"Glacial Turquoise", "High-scattering turquoise glacial meltwater.", ApplyGlacialTurquoise},
    {"Murky Pond", "Organic shallow pond with warm-green turbidity and soft caustics.", ApplyMurkyPond},
    {"Mirror Tarn", "Calm sheltered mountain tarn tuned for mirror reflections.", ApplyMirrorTarn},
    {"Dark Caldera", "Deep sapphire-indigo crater lake.", ApplyDarkCaldera},
}};

constexpr std::array<std::string_view, 4> kFootprintFields{
    "Shape", "HalfExtents", "GridDivisions", "EdgeFeather"};
constexpr std::array<std::string_view, 7> kOpticsFields{
    "Clarity", "Absorption", "BasinTint", "SkyReturnTint", "RefractionStrength", "PolarizingFilter", "UnderwaterTint"};
constexpr std::array<std::string_view, 5> kWindWaveFields{
    "UseSceneWind", "WindSpeed", "WindDirectionDegrees", "SwellAmplitude", "RippleStrength"};
constexpr std::array<std::string_view, 8> kSurfaceFxFields{
    "PlanarReflections", "PlanarReflectionStrength", "PlanarReflectionScale",
    "SunGlitterStrength", "CausticsStrength", "ShoreFoamWidth", "ShoreFoamStrength", "WetShoreHeight"};
constexpr std::array<std::string_view, 1> kWhirlpoolToggleField{"WhirlpoolEnabled"};
constexpr std::array<std::string_view, 4> kWhirlpoolDetailFields{
    "WhirlpoolStrength", "WhirlpoolRadius", "WhirlpoolDepth", "WhirlpoolOffsetXZ"};

struct LakeInspectorLayout
{
    LakeShape Shape = LakeShape::Ellipse;
    bool UseSceneWind = false;
    bool WhirlpoolEnabled = false;

    bool operator==(const LakeInspectorLayout&) const = default;
};

LakeInspectorLayout LayoutOf(const LakeSurface& s)
{
    return {s.Shape, s.UseSceneWind, s.WhirlpoolEnabled};
}

UIElement* AddLakeFieldSection(const InspectorContext& ctx,
                               std::string_view key,
                               std::string_view title,
                               std::span<const std::string_view> fields)
{
    auto* section = InspectorUI::AddComponentSection(ctx.Parent, key, title);
    InspectorContext rows = ctx;
    rows.Parent = section->GetContentContainer();
    RenderReflectedFieldRows(rows, ECS::GetComponentTypeId<LakeSurface>(), fields);
    return rows.Parent;
}

void AddPresetButtons(const InspectorContext& ctx)
{
    auto* section = InspectorUI::AddComponentSection(ctx.Parent, "LakeSurface/Presets", "Presets", false);
    UIElement* content = section->GetContentContainer();

    auto makeSpec = [&](const LakePresetSpec& preset) -> InspectorUI::ActionButtonSpec
    {
        return {
            preset.Name,
            preset.Tooltip,
            [ctx, apply = preset.Apply, name = preset.Name]()
            {
                if (!ctx.World || !ctx.Entity.IsValid())
                    return;
                InspectorDrag::CommitComponentWithUndo<LakeSurface>(
                    ctx.World, ctx.Entity, ctx.ChangeNotifications, ctx.Undo,
                    std::string("Apply Lake Preset: ") + name,
                    [apply](LakeSurface& s) { apply(s); });
                if (ctx.RequestInspectorRefresh)
                    ctx.RequestInspectorRefresh();
            },
        };
    };

    std::vector<InspectorUI::ActionButtonSpec> row1;
    std::vector<InspectorUI::ActionButtonSpec> row2;
    for (size_t i = 0; i < kLakePresets.size(); ++i)
    {
        if (i < 3u)
            row1.push_back(makeSpec(kLakePresets[i]));
        else
            row2.push_back(makeSpec(kLakePresets[i]));
    }
    InspectorUI::AddActionRowButtons(content, "inspector-asset-actions", std::move(row1));
    InspectorUI::AddActionRowButtons(content, "inspector-asset-actions", std::move(row2));
}

void RefreshWhenLayoutChanges(const InspectorContext& ctx, const LakeSurface& initial)
{
    if (!ctx.SimulationRefreshCallbacks || !ctx.RequestInspectorRefresh)
        return;
    ctx.SimulationRefreshCallbacks->push_back(
        [world = ctx.World, entity = ctx.Entity, built = LayoutOf(initial),
         refresh = ctx.RequestInspectorRefresh, requested = false]() mutable
        {
            const auto* current = world ? world->GetComponent<LakeSurface>(entity) : nullptr;
            if (requested || !current || LayoutOf(*current) == built)
                return;
            requested = true;
            refresh();
        });
}

void BuildLakeSurfaceInspector(const InspectorContext& ctx)
{
    if (!ctx.Parent || !ctx.World || !ctx.Entity.IsValid())
        return;
    const auto* current = ctx.World->GetComponent<LakeSurface>(ctx.Entity);
    if (!current)
        return;

    const LakeSurface snapshot = *current;
    AddPresetButtons(ctx);

    UIElement* footprint = AddLakeFieldSection(ctx, "LakeSurface/Footprint", "Footprint", kFootprintFields);
    if (snapshot.Shape == LakeShape::Spline)
    {
        InspectorUI::AddInfoCard(footprint,
                                 "Spline shape traces a closed SplineComponent on this entity. "
                                 "Without one (>= 3 points), the basin falls back to Ellipse.");
    }

    AddLakeFieldSection(ctx, "LakeSurface/Optics", "Optics and Clarity", kOpticsFields);

    UIElement* wind = AddLakeFieldSection(ctx, "LakeSurface/WindWaves", "Wind and Waves", kWindWaveFields);
    if (snapshot.UseSceneWind)
    {
        InspectorUI::AddInfoCard(wind,
                                 "WindSpeed and WindDirectionDegrees are driven live by the scene's SceneWind.");
    }

    AddLakeFieldSection(ctx, "LakeSurface/SurfaceFX", "Reflections, Caustics and Shore", kSurfaceFxFields);

    auto* whirlpoolSection = InspectorUI::AddComponentSection(ctx.Parent, "LakeSurface/Whirlpool", "Whirlpool");
    InspectorContext whirlpoolRows = ctx;
    whirlpoolRows.Parent = whirlpoolSection->GetContentContainer();
    const auto typeId = ECS::GetComponentTypeId<LakeSurface>();
    RenderReflectedFieldRows(whirlpoolRows, typeId, kWhirlpoolToggleField);
    if (snapshot.WhirlpoolEnabled)
        RenderReflectedFieldRows(whirlpoolRows, typeId, kWhirlpoolDetailFields);

    RefreshWhenLayoutChanges(ctx, snapshot);
}

} // namespace

void RegisterLakeSurfaceInspector()
{
    InspectorRegistry::Get().RegisterComponentInspector<LakeSurface>(BuildLakeSurfaceInspector);
}

} // namespace GameEngine
