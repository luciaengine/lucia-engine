#include "SurfaceAging/SurfaceAgingPresets.h"

#include "Types/StringUtils.h"

#include <array>

namespace GameEngine::SurfaceAging
{
namespace
{

constexpr std::array<SurfaceAgingPresetInfo, 6> kPresets{{
    {
        Components::SurfaceAgingPreset::WeatheredPaintedMetal,
        "weathered_painted_metal",
        "Weathered Painted Metal",
        "Chipped enamel over bare oxidized steel with 3D peeling flakes, edge wear, scratches, and base grime.",
    },
    {
        Components::SurfaceAgingPreset::AgedConcreteMoss,
        "aged_concrete_moss",
        "Aged Concrete & Moss",
        "Crevice darkening, top-settled dust, side rain streaks, damp base mud, and upward-facing cushion moss.",
    },
    {
        Components::SurfaceAgingPreset::AbandonedPlaster,
        "abandoned_plaster",
        "Abandoned Plaster Wall",
        "Blistered and cracked paint peeling off rough plaster with curled 3D paint strips and fallen chips.",
    },
    {
        Components::SurfaceAgingPreset::MuddyTerrainDebris,
        "muddy_terrain_debris",
        "Muddy Terrain & Debris",
        "Curvature-driven concave valley mud, pebble/debris micro-scatter, and shaded moss growth.",
    },
    {
        Components::SurfaceAgingPreset::SunBakedWood,
        "sun_baked_wood",
        "Sun-Baked Rustic Wood",
        "Top-facing sun blistering, worn convex edges, dusty crevices, and subtle splintering paint.",
    },
    {
        Components::SurfaceAgingPreset::SubtleEdgeWear,
        "subtle_edge_wear",
        "Subtle Edge Wear",
        "Clean curvature-driven edge highlights, light surface scratches, and gentle cavity darkening.",
    },
}};

} // namespace

std::span<const SurfaceAgingPresetInfo> ListSurfaceAgingPresets()
{
    return kPresets;
}

bool TryParseSurfaceAgingPreset(std::string_view keyOrName, Components::SurfaceAgingPreset& outPreset)
{
    for (const auto& info : kPresets)
    {
        if (EqualsIgnoreCase(keyOrName, info.Key) || EqualsIgnoreCase(keyOrName, info.DisplayName))
        {
            outPreset = info.Preset;
            return true;
        }
    }
    return false;
}

void ApplySurfaceAgingPreset(Components::SurfaceAging& config, Components::SurfaceAgingPreset preset)
{
    const bool enabled = config.Enabled;
    const uint32 seed = config.Seed;
    const auto debugView = config.DebugView;

    config = Components::SurfaceAging{};
    config.Enabled = enabled;
    config.Seed = seed;
    config.DebugView = debugView;
    config.Preset = preset;

    switch (preset)
    {
    case Components::SurfaceAgingPreset::Custom:
        break;

    case Components::SurfaceAgingPreset::WeatheredPaintedMetal:
        config.EdgeWear.Enabled = true;
        config.EdgeWear.Intensity = 0.78f;
        config.EdgeWear.ExposedColor = ColorLinear(0.68f, 0.67f, 0.64f, 1.0f);
        config.EdgeWear.Metallic = 0.90f;
        config.EdgeWear.Roughness = 0.24f;
        config.WearTear.Enabled = true;
        config.WearTear.Intensity = 0.55f;
        config.Cavities.Enabled = true;
        config.Cavities.Intensity = 0.65f;
        config.Dirt.Enabled = true;
        config.Dirt.Intensity = 0.52f;
        config.DecayingPaint.Enabled = true;
        config.DecayingPaint.Coverage = 0.88f;
        config.DecayingPaint.DecayAmount = 0.48f;
        config.DecayingPaint.PaintColor = ColorLinear(0.18f, 0.39f, 0.45f, 1.0f);
        config.DecayingPaint.SubstrateColor = ColorLinear(0.36f, 0.20f, 0.13f, 1.0f);
        config.DecayingPaint.SubstrateMetallic = 0.55f;
        config.DecayingPaint.SubstrateRoughness = 0.62f;
        config.DecayingPaint.Generate3DPeels = true;
        config.DecayingPaint.PeelDensity = 0.72f;
        config.Moss.Enabled = false;
        config.MicroScatter.Enabled = true;
        config.MicroScatter.Density = 0.55f;
        config.MicroScatter.FallenFlakeWeight = 0.90f;
        break;

    case Components::SurfaceAgingPreset::AgedConcreteMoss:
        config.Curvature.Mode = Components::SurfaceCurvatureMode::Concave;
        config.Height.Mode = Components::SurfaceHeightMaskMode::GroundProximity;
        config.Height.MinHeight = 0.0f;
        config.Height.MaxHeight = 1.6f;
        config.Height.Falloff = 0.5f;
        config.EdgeWear.Enabled = true;
        config.EdgeWear.Intensity = 0.42f;
        config.EdgeWear.ExposedColor = ColorLinear(0.64f, 0.62f, 0.58f, 1.0f);
        config.EdgeWear.Metallic = 0.0f;
        config.EdgeWear.Roughness = 0.82f;
        config.WearTear.Enabled = true;
        config.WearTear.Intensity = 0.35f;
        config.Cavities.Enabled = true;
        config.Cavities.Intensity = 0.78f;
        config.Dirt.Enabled = true;
        config.Dirt.Intensity = 0.68f;
        config.Dirt.TopDustStrength = 0.70f;
        config.Dirt.SideStreakStrength = 0.75f;
        config.Dirt.GroundSplashStrength = 0.82f;
        config.DecayingPaint.Enabled = false;
        config.Moss.Enabled = true;
        config.Moss.Intensity = 0.76f;
        config.Moss.Species = Components::SurfaceMossSpecies::Cushion;
        config.Moss.Spawn3DTufts = true;
        config.Moss.TuftDensity = 0.65f;
        config.MicroScatter.Enabled = true;
        config.MicroScatter.Density = 0.65f;
        config.MicroScatter.DirtClumpWeight = 0.85f;
        config.MicroScatter.DebrisChipWeight = 0.80f;
        config.MicroScatter.PebbleWeight = 0.70f;
        config.MicroScatter.FallenFlakeWeight = 0.0f;
        break;

    case Components::SurfaceAgingPreset::AbandonedPlaster:
        config.EdgeWear.Enabled = true;
        config.EdgeWear.Intensity = 0.50f;
        config.EdgeWear.ExposedColor = ColorLinear(0.76f, 0.73f, 0.68f, 1.0f);
        config.EdgeWear.Metallic = 0.0f;
        config.EdgeWear.Roughness = 0.90f;
        config.WearTear.Enabled = true;
        config.WearTear.Intensity = 0.40f;
        config.Cavities.Enabled = true;
        config.Cavities.Intensity = 0.62f;
        config.Dirt.Enabled = true;
        config.Dirt.Intensity = 0.58f;
        config.Dirt.SideStreakStrength = 0.72f;
        config.DecayingPaint.Enabled = true;
        config.DecayingPaint.Coverage = 0.92f;
        config.DecayingPaint.DecayAmount = 0.62f;
        config.DecayingPaint.BlisterStrength = 0.75f;
        config.DecayingPaint.EdgeCurlRelief = 1.15f;
        config.DecayingPaint.PaintColor = ColorLinear(0.68f, 0.62f, 0.50f, 1.0f);
        config.DecayingPaint.PaintRoughness = 0.64f;
        config.DecayingPaint.SubstrateColor = ColorLinear(0.46f, 0.42f, 0.37f, 1.0f);
        config.DecayingPaint.SubstrateRoughness = 0.92f;
        config.DecayingPaint.SubstrateMetallic = 0.0f;
        config.DecayingPaint.PrimerColor = ColorLinear(0.84f, 0.81f, 0.75f, 1.0f);
        config.DecayingPaint.SideGravityDrip = 0.75f;
        config.DecayingPaint.Generate3DPeels = true;
        config.DecayingPaint.PeelDensity = 0.88f;
        config.DecayingPaint.PeelCurlAngleDeg = 92.0f;
        config.DecayingPaint.PeelLiftMeters = 0.018f;
        config.Moss.Enabled = false;
        config.MicroScatter.Enabled = true;
        config.MicroScatter.Density = 0.72f;
        config.MicroScatter.FallenFlakeWeight = 1.0f;
        config.MicroScatter.DebrisChipWeight = 0.75f;
        break;

    case Components::SurfaceAgingPreset::MuddyTerrainDebris:
        config.Curvature.Mode = Components::SurfaceCurvatureMode::Concave;
        config.Curvature.RadiusMeters = 2.0f;
        config.Height.Mode = Components::SurfaceHeightMaskMode::WorldSpace;
        config.Height.MinHeight = -10.0f;
        config.Height.MaxHeight = 25.0f;
        config.Height.Falloff = 4.0f;
        config.EdgeWear.Enabled = true;
        config.EdgeWear.Intensity = 0.35f;
        config.EdgeWear.ExposedColor = ColorLinear(0.54f, 0.50f, 0.44f, 1.0f);
        config.EdgeWear.Metallic = 0.0f;
        config.EdgeWear.Roughness = 0.86f;
        config.WearTear.Enabled = false;
        config.Cavities.Enabled = true;
        config.Cavities.Intensity = 0.70f;
        config.Dirt.Enabled = true;
        config.Dirt.Intensity = 0.82f;
        config.Dirt.GroundSplashStrength = 0.85f;
        config.Dirt.TopDustStrength = 0.55f;
        config.Dirt.CreviceFill = 0.90f;
        config.DecayingPaint.Enabled = false;
        config.Moss.Enabled = true;
        config.Moss.Intensity = 0.62f;
        config.Moss.Species = Components::SurfaceMossSpecies::Mixed;
        config.Moss.Spawn3DTufts = true;
        config.Moss.TuftDensity = 0.55f;
        config.MicroScatter.Enabled = true;
        config.MicroScatter.Density = 0.80f;
        config.MicroScatter.CurvatureMode = Components::SurfaceCurvatureMode::Concave;
        config.MicroScatter.CurvatureWeight = 0.85f;
        config.MicroScatter.PebbleWeight = 0.95f;
        config.MicroScatter.DirtClumpWeight = 0.90f;
        config.MicroScatter.DebrisChipWeight = 0.70f;
        config.MicroScatter.FallenFlakeWeight = 0.0f;
        break;

    case Components::SurfaceAgingPreset::SunBakedWood:
        config.Orientation.TopStrength = 1.0f;
        config.Orientation.SideStrength = 0.55f;
        config.EdgeWear.Enabled = true;
        config.EdgeWear.Intensity = 0.62f;
        config.EdgeWear.ExposedColor = ColorLinear(0.56f, 0.44f, 0.31f, 1.0f);
        config.EdgeWear.Metallic = 0.0f;
        config.EdgeWear.Roughness = 0.84f;
        config.WearTear.Enabled = true;
        config.WearTear.Intensity = 0.60f;
        config.Cavities.Enabled = true;
        config.Cavities.Intensity = 0.52f;
        config.Dirt.Enabled = true;
        config.Dirt.Intensity = 0.45f;
        config.Dirt.TopDustStrength = 0.75f;
        config.DecayingPaint.Enabled = true;
        config.DecayingPaint.Coverage = 0.78f;
        config.DecayingPaint.DecayAmount = 0.56f;
        config.DecayingPaint.TopBlisterBoost = 0.80f;
        config.DecayingPaint.PaintColor = ColorLinear(0.58f, 0.24f, 0.17f, 1.0f);
        config.DecayingPaint.SubstrateColor = ColorLinear(0.45f, 0.34f, 0.23f, 1.0f);
        config.DecayingPaint.SubstrateMetallic = 0.0f;
        config.DecayingPaint.SubstrateRoughness = 0.86f;
        config.DecayingPaint.Generate3DPeels = true;
        config.DecayingPaint.PeelDensity = 0.58f;
        config.Moss.Enabled = false;
        config.MicroScatter.Enabled = true;
        config.MicroScatter.Density = 0.35f;
        break;

    case Components::SurfaceAgingPreset::SubtleEdgeWear:
        config.EdgeWear.Enabled = true;
        config.EdgeWear.Intensity = 0.48f;
        config.WearTear.Enabled = true;
        config.WearTear.Intensity = 0.25f;
        config.Cavities.Enabled = true;
        config.Cavities.Intensity = 0.35f;
        config.Dirt.Enabled = true;
        config.Dirt.Intensity = 0.20f;
        config.DecayingPaint.Enabled = false;
        config.Moss.Enabled = false;
        config.MicroScatter.Enabled = false;
        break;
    }
}

std::string_view DebugViewDisplayName(Components::SurfaceAgingDebugView view)
{
    switch (view)
    {
    case Components::SurfaceAgingDebugView::Final: return "Final";
    case Components::SurfaceAgingDebugView::EdgeWear: return "Edge Wear";
    case Components::SurfaceAgingDebugView::WearTear: return "Wear & Tear";
    case Components::SurfaceAgingDebugView::Cavities: return "Cavities";
    case Components::SurfaceAgingDebugView::Dirt: return "Dirt";
    case Components::SurfaceAgingDebugView::DecayingPaint: return "Decaying Paint";
    case Components::SurfaceAgingDebugView::PaintPeelEdges: return "Paint Peel Edges";
    case Components::SurfaceAgingDebugView::Moss: return "Moss";
    case Components::SurfaceAgingDebugView::Curvature: return "Curvature";
    case Components::SurfaceAgingDebugView::OrientationTopSide: return "Orientation (Top / Side)";
    case Components::SurfaceAgingDebugView::Height: return "Height Mask";
    case Components::SurfaceAgingDebugView::LocalBrushMask: return "Local Brush Mask";
    }
    return "Final";
}

std::string_view MossSpeciesModelRelativePath(Components::SurfaceMossSpecies species, uint32 variantIndex)
{
    static constexpr std::array<std::string_view, 5> kModels{
        "Models/Moss/Cushion.glb",
        "Models/Moss/Feather.glb",
        "Models/Moss/Gold.glb",
        "Models/Moss/Silver.glb",
        "Models/Moss/Star.glb",
    };
    if (species == Components::SurfaceMossSpecies::Mixed)
        return kModels[variantIndex % kModels.size()];
    const size_t idx = static_cast<size_t>(species);
    return idx < kModels.size() ? kModels[idx] : kModels[0];
}

std::string_view MossSpeciesTextureRelativePath(Components::SurfaceMossSpecies species)
{
    switch (species)
    {
    case Components::SurfaceMossSpecies::Cushion: return "Textures/Moss/Brush.png";
    case Components::SurfaceMossSpecies::Feather: return "Textures/Moss/Feather.png";
    case Components::SurfaceMossSpecies::Gold: return "Textures/Moss/Gold.png";
    case Components::SurfaceMossSpecies::Silver: return "Textures/Moss/Silver.png";
    case Components::SurfaceMossSpecies::Star: return "Textures/Moss/Star.png";
    case Components::SurfaceMossSpecies::Mixed: return "Textures/Moss/Brush.png";
    }
    return "Textures/Moss/Brush.png";
}

} // namespace GameEngine::SurfaceAging
