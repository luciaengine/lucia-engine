#include "StylizedRenderingRuntime.h"

#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "StylizedRendering.h"

#include <algorithm>

namespace GameEngine::StylizedRendering
{
namespace
{

RetroPalettePreset ClampPalettePreset(Components::StylizedPalettePreset preset)
{
    const auto raw = static_cast<std::uint8_t>(preset);
    return static_cast<RetroPalettePreset>(std::min<std::uint8_t>(raw, 5u));
}

bool ParametersEqual(const Components::StylizedRendering& a,
                     const Components::StylizedRendering& b)
{
    return a.Mode == b.Mode &&
           a.ContourScaleFactor == b.ContourScaleFactor &&
           a.ContourColorThreshold == b.ContourColorThreshold &&
           a.ContourDominanceRatio == b.ContourDominanceRatio &&
           a.ContourEdgeBlendWidth == b.ContourEdgeBlendWidth &&
           a.DownsampleScaleFactor == b.DownsampleScaleFactor &&
           a.DownsampleContrastStrength == b.DownsampleContrastStrength &&
           a.DownsampleMaxGain == b.DownsampleMaxGain &&
           a.DownsampleNoiseFloor == b.DownsampleNoiseFloor &&
           a.DownsampleClampToUnit == b.DownsampleClampToUnit &&
           a.UpscaleScaleFactor == b.UpscaleScaleFactor &&
           a.UpscaleEdgeSensitivity == b.UpscaleEdgeSensitivity &&
           a.UpscaleDirectionalStretch == b.UpscaleDirectionalStretch &&
           a.UpscaleSharpness == b.UpscaleSharpness &&
           a.UpscaleEnableSharpening == b.UpscaleEnableSharpening &&
           a.ToonBands == b.ToonBands &&
           a.ToonSoftness == b.ToonSoftness &&
           a.ToonShadowTint[0] == b.ToonShadowTint[0] &&
           a.ToonShadowTint[1] == b.ToonShadowTint[1] &&
           a.ToonShadowTint[2] == b.ToonShadowTint[2] &&
           a.ToonShadowTint[3] == b.ToonShadowTint[3] &&
           a.ToonHighlightTint[0] == b.ToonHighlightTint[0] &&
           a.ToonHighlightTint[1] == b.ToonHighlightTint[1] &&
           a.ToonHighlightTint[2] == b.ToonHighlightTint[2] &&
           a.ToonHighlightTint[3] == b.ToonHighlightTint[3] &&
           a.ToonRimThreshold == b.ToonRimThreshold &&
           a.ToonRimStrength == b.ToonRimStrength &&
           a.PalettePreset == b.PalettePreset &&
           a.PaletteDitherStrength == b.PaletteDitherStrength &&
           a.PalettePreserveAlpha == b.PalettePreserveAlpha;
}

} // namespace

std::vector<ColorLinear> BuildToonRampLut(const Components::StylizedRendering& parameters,
                                          std::uint32_t resolution)
{
    const std::uint32_t count = std::max(resolution, 2u);
    ToonRampParams ramp{};
    ramp.Bands = parameters.ToonBands;
    ramp.Softness = parameters.ToonSoftness;
    ramp.ShadowTint = ColorLinear(parameters.ToonShadowTint[0],
                                  parameters.ToonShadowTint[1],
                                  parameters.ToonShadowTint[2],
                                  parameters.ToonShadowTint[3]);
    ramp.HighlightTint = ColorLinear(parameters.ToonHighlightTint[0],
                                     parameters.ToonHighlightTint[1],
                                     parameters.ToonHighlightTint[2],
                                     parameters.ToonHighlightTint[3]);
    ramp.RimThreshold = parameters.ToonRimThreshold;
    ramp.RimStrength = parameters.ToonRimStrength;
    ramp.Sanitize();

    std::vector<ColorLinear> lut;
    lut.reserve(count);
    const float invDenom = 1.0f / static_cast<float>(count - 1u);
    for (std::uint32_t i = 0u; i < count; ++i)
    {
        const float t = static_cast<float>(i) * invDenom;
        const float q = EvaluateToonRamp(t, ramp);
        const float rim = (ramp.RimStrength > 0.0f && t >= ramp.RimThreshold)
            ? ramp.RimStrength * std::clamp((t - ramp.RimThreshold) /
                                                std::max(1.0f - ramp.RimThreshold, 1e-4f),
                                            0.0f, 1.0f)
            : 0.0f;
        const ColorLinear sample(
            ramp.ShadowTint.r + (ramp.HighlightTint.r - ramp.ShadowTint.r) * q + rim,
            ramp.ShadowTint.g + (ramp.HighlightTint.g - ramp.ShadowTint.g) * q + rim,
            ramp.ShadowTint.b + (ramp.HighlightTint.b - ramp.ShadowTint.b) * q + rim,
            ramp.ShadowTint.a + (ramp.HighlightTint.a - ramp.ShadowTint.a) * q);
        lut.push_back(SanitizeColor(sample));
    }
    return lut;
}

std::vector<ColorLinear> BuildPaletteLut(const Components::StylizedRendering& parameters)
{
    return BuildBuiltInPalette(ClampPalettePreset(parameters.PalettePreset));
}

StylizedRenderingProfileService& StylizedRenderingProfileService::Get()
{
    static StylizedRenderingProfileService instance;
    return instance;
}

void StylizedRenderingProfileService::SetActiveProfile(std::uint64_t worldId,
                                                       ECS::EntityHandle entity,
                                                       const Components::StylizedRendering& parameters,
                                                       std::vector<ColorLinear> toonLut,
                                                       std::vector<ColorLinear> paletteLut)
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    m_Active.WorldId = worldId;
    m_Active.Entity = entity;
    m_Active.Parameters = parameters;
    m_Active.Revision = m_NextRevision++;
    m_Active.ToonLut = std::move(toonLut);
    m_Active.PaletteLut = std::move(paletteLut);
    m_HasActive = true;
}

void StylizedRenderingProfileService::SetActiveProfile(const StylizedRenderingProfileSnapshot& snapshot)
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    m_Active = snapshot;
    m_Active.Revision = (snapshot.Revision != 0u) ? snapshot.Revision : m_NextRevision;
    m_NextRevision = std::max(m_NextRevision + 1u, m_Active.Revision + 1u);
    m_HasActive = true;
}

bool StylizedRenderingProfileService::TryGetActiveProfile(
    StylizedRenderingProfileSnapshot& outSnapshot) const
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    if (!m_HasActive)
        return false;
    outSnapshot = m_Active;
    return true;
}

bool StylizedRenderingProfileService::HasActiveProfile() const
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    return m_HasActive;
}

void StylizedRenderingProfileService::Clear()
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    m_HasActive = false;
    m_Active = StylizedRenderingProfileSnapshot{};
}

void StylizedRenderingProfileService::ClearIfEntity(std::uint64_t worldId, ECS::EntityHandle entity)
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    if (m_HasActive && m_Active.WorldId == worldId && m_Active.Entity == entity)
    {
        m_HasActive = false;
        m_Active = StylizedRenderingProfileSnapshot{};
    }
}

void StylizedRenderingProfileService::ClearForWorld(std::uint64_t worldId)
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    if (m_HasActive && m_Active.WorldId == worldId)
    {
        m_HasActive = false;
        m_Active = StylizedRenderingProfileSnapshot{};
    }
}

bool StylizedRenderingExtractionSystem::HasScheduledWork(ECS::World& world)
{
    if (StylizedRenderingProfileService::Get().HasActiveProfile())
        return true;
    return world.Query<ECS::Read<Components::StylizedRendering>>().Count() != 0u;
}

void StylizedRenderingExtractionSystem::Update(ECS::World& world, float32 /*deltaTime*/)
{
    const std::uint64_t worldId = world.GetWorldId();
    bool found = false;
    ECS::EntityHandle activeEntity{};
    Components::StylizedRendering activeParams{};

    world.Query<ECS::Read<Components::StylizedRendering>>().Each(
        [&](ECS::EntityHandle entity, const Components::StylizedRendering& comp)
        {
            if (found)
                return;
            if (!ECS::Entity(&world, entity).IsEnabled<Components::StylizedRendering>())
                return;
            found = true;
            activeEntity = entity;
            activeParams = comp;
        });

    auto& service = StylizedRenderingProfileService::Get();
    if (!found)
    {
        service.ClearForWorld(worldId);
        return;
    }

    StylizedRenderingProfileSnapshot existing{};
    if (service.TryGetActiveProfile(existing) &&
        existing.WorldId == worldId &&
        existing.Entity == activeEntity &&
        ParametersEqual(existing.Parameters, activeParams) &&
        !existing.ToonLut.empty() &&
        !existing.PaletteLut.empty())
    {
        return;
    }

    service.SetActiveProfile(worldId,
                             activeEntity,
                             activeParams,
                             BuildToonRampLut(activeParams, kToonLutResolution),
                             BuildPaletteLut(activeParams));
}

} // namespace GameEngine::StylizedRendering
