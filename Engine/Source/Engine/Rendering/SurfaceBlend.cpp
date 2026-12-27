#include "Engine/Rendering/SurfaceBlend.h"

#include "Engine/Rendering/SurfaceBlendFeature.h"
#include "Engine/Rendering/RenderServices.h"
#include "Mathematics/Interpolation.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <fstream>

namespace GameEngine::Engine::Renderer
{

namespace
{

constexpr const char* kRenderingKey = "rendering";
constexpr const char* kSurfaceBlendKey = "surfaceBlend";

Components::SurfaceBlendPreset ClampPreset(int value)
{
    return static_cast<Components::SurfaceBlendPreset>(std::clamp(value, 0, 4));
}

Components::SurfaceBlendQuality ClampQuality(int value)
{
    return static_cast<Components::SurfaceBlendQuality>(std::clamp(value, 0, 3));
}

Components::SurfaceBlendDebugMode ClampDebugMode(int value)
{
    return static_cast<Components::SurfaceBlendDebugMode>(std::clamp(value, 0, 3));
}

} // namespace

SurfaceBlendQualityProfile ResolveSurfaceBlendQualityProfile(Components::SurfaceBlendQuality quality)
{
    switch (quality)
    {
    case Components::SurfaceBlendQuality::Low:
        return {.SampleCount = 8u,
                .MaxScreenRadiusPx = 96.0f,
                .MidpointAntiHalo = false,
                .NoiseOctaves = 1u,
                .BilateralNormalWeight = 0.0f};
    case Components::SurfaceBlendQuality::High:
        return {.SampleCount = 28u,
                .MaxScreenRadiusPx = 384.0f,
                .MidpointAntiHalo = true,
                .NoiseOctaves = 2u,
                .BilateralNormalWeight = 0.35f};
    case Components::SurfaceBlendQuality::Ultra:
        return {.SampleCount = 44u,
                .MaxScreenRadiusPx = 512.0f,
                .MidpointAntiHalo = true,
                .NoiseOctaves = 3u,
                .BilateralNormalWeight = 0.45f};
    case Components::SurfaceBlendQuality::Medium:
    default:
        return {.SampleCount = 16u,
                .MaxScreenRadiusPx = 256.0f,
                .MidpointAntiHalo = true,
                .NoiseOctaves = 1u,
                .BilateralNormalWeight = 0.25f};
    }
}

uint8_t EncodeSurfaceBlendCustomRadius(float radiusMeters)
{
    if (!(radiusMeters > 0.0f) || !std::isfinite(radiusMeters))
        return 0u;
    const float clamped =
        std::clamp(radiusMeters, kSurfaceBlendCustomRadiusMinMeters, kSurfaceBlendCustomRadiusMaxMeters);
    const float logMin = std::log(kSurfaceBlendCustomRadiusMinMeters);
    const float logMax = std::log(kSurfaceBlendCustomRadiusMaxMeters);
    const float t = (std::log(clamped) - logMin) / (logMax - logMin);
    const int q = 1 + static_cast<int>(std::lround(Math::Clamp01(t) * 30.0f));
    return static_cast<uint8_t>(std::clamp(q, 1, 31));
}

float DecodeSurfaceBlendCustomRadius(uint8_t quantized)
{
    if (quantized == 0u)
        return 0.0f;
    const uint8_t q = std::min<uint8_t>(quantized, 31u);
    const float t = static_cast<float>(q - 1u) / 30.0f;
    const float ratio = kSurfaceBlendCustomRadiusMaxMeters / kSurfaceBlendCustomRadiusMinMeters;
    return kSurfaceBlendCustomRadiusMinMeters * std::pow(ratio, t);
}

uint16_t DeterministicSurfaceBlendId(uint64_t seed)
{
    // SplitMix64 finalizer reduced to a non-zero 16-bit surface identifier.
    uint64_t x = seed + 0x9E3779B97F4A7C15ull;
    x = (x ^ (x >> 30u)) * 0xBF58476D1CE4E5B9ull;
    x = (x ^ (x >> 27u)) * 0x94D049BB133111EBull;
    x = x ^ (x >> 31u);
    const uint16_t folded = static_cast<uint16_t>((x ^ (x >> 16u)) & kSurfaceBlendIdMask);
    return folded == 0u ? 1u : folded;
}

uint32_t PackSurfaceBlendId(uint16_t surfaceId, Components::SurfaceBlendPreset preset,
                            uint8_t effectiveGroupMask, float customRadiusMeters)
{
    if (surfaceId == 0u)
        return 0u;
    const uint32_t idBits = static_cast<uint32_t>(surfaceId) & kSurfaceBlendIdMask;
    const uint32_t presetBits =
        (static_cast<uint32_t>(preset) & kSurfaceBlendPresetMask) << kSurfaceBlendPresetShift;
    const uint32_t groupBits =
        (static_cast<uint32_t>(effectiveGroupMask) & kSurfaceBlendGroupMask) << kSurfaceBlendGroupShift;
    const uint32_t customBits =
        (static_cast<uint32_t>(EncodeSurfaceBlendCustomRadius(customRadiusMeters)) & kSurfaceBlendCustomRadiusMask)
        << kSurfaceBlendCustomRadiusShift;
    return idBits | presetBits | groupBits | customBits;
}

uint16_t UnpackSurfaceBlendId(uint32_t packed)
{
    return static_cast<uint16_t>(packed & kSurfaceBlendIdMask);
}

Components::SurfaceBlendPreset UnpackSurfaceBlendPreset(uint32_t packed)
{
    const uint32_t raw = (packed >> kSurfaceBlendPresetShift) & kSurfaceBlendPresetMask;
    return static_cast<Components::SurfaceBlendPreset>(std::min(raw, 4u));
}

uint8_t UnpackSurfaceBlendGroupMask(uint32_t packed)
{
    return static_cast<uint8_t>((packed >> kSurfaceBlendGroupShift) & kSurfaceBlendGroupMask);
}

float UnpackSurfaceBlendCustomRadius(uint32_t packed)
{
    const uint8_t q = static_cast<uint8_t>((packed >> kSurfaceBlendCustomRadiusShift) & kSurfaceBlendCustomRadiusMask);
    return DecodeSurfaceBlendCustomRadius(q);
}

uint8_t EffectiveSurfaceBlendGroupMask(const Components::SurfaceBlend& component)
{
    if (!component.Enabled || component.Preset == Components::SurfaceBlendPreset::None)
        return 0u;
    return static_cast<uint8_t>(component.BlendGroupMask & ~component.ExcludeGroupMask);
}

bool CanSurfaceBlendPairInteract(uint32_t packedA, uint32_t packedB)
{
    const uint16_t idA = UnpackSurfaceBlendId(packedA);
    const uint16_t idB = UnpackSurfaceBlendId(packedB);
    if (idA == 0u || idB == 0u || idA == idB)
        return false;
    if (UnpackSurfaceBlendPreset(packedA) == Components::SurfaceBlendPreset::None ||
        UnpackSurfaceBlendPreset(packedB) == Components::SurfaceBlendPreset::None)
        return false;
    return (UnpackSurfaceBlendGroupMask(packedA) & UnpackSurfaceBlendGroupMask(packedB)) != 0u;
}

float ResolveSurfaceBlendRadiusMeters(uint32_t packed, const SurfaceBlendSettings& settings)
{
    const auto preset = UnpackSurfaceBlendPreset(packed);
    if (preset == Components::SurfaceBlendPreset::None)
        return 0.0f;
    const float custom = UnpackSurfaceBlendCustomRadius(packed);
    if (custom > 0.0f)
        return custom;
    const size_t idx = std::min<size_t>(static_cast<size_t>(preset), settings.PresetRadiusMeters.size() - 1u);
    return std::max(0.0f, settings.PresetRadiusMeters[idx]);
}

float ResolveSurfaceBlendSoftness(uint32_t packed, const SurfaceBlendSettings& settings)
{
    const auto preset = UnpackSurfaceBlendPreset(packed);
    if (preset == Components::SurfaceBlendPreset::None)
        return 0.0f;
    const size_t idx = std::min<size_t>(static_cast<size_t>(preset), settings.PresetSoftness.size() - 1u);
    return Math::Clamp01(settings.PresetSoftness[idx]);
}

float ResolvePairBlendRadiusMeters(uint32_t packedA, uint32_t packedB, const SurfaceBlendSettings& settings)
{
    if (!CanSurfaceBlendPairInteract(packedA, packedB))
        return 0.0f;
    const float radiusA = ResolveSurfaceBlendRadiusMeters(packedA, settings);
    const float radiusB = ResolveSurfaceBlendRadiusMeters(packedB, settings);
    return std::min(radiusA, radiusB);
}

ResolvedEntitySurfaceBlend ResolveEntitySurfaceBlend(const Components::SurfaceBlend* explicitComponent,
                                                     const AutoBlendEntityHints& hints,
                                                     const SurfaceBlendSettings& settings,
                                                     bool worldHasTerrain)
{
    ResolvedEntitySurfaceBlend out{};

    if (explicitComponent)
    {
        if (!explicitComponent->Enabled || explicitComponent->Preset == Components::SurfaceBlendPreset::None)
            return out;
        out.Preset = explicitComponent->Preset;
        out.EffectiveGroupMask = EffectiveSurfaceBlendGroupMask(*explicitComponent);
        out.CustomRadiusMeters = std::clamp(explicitComponent->CustomRadius, 0.0f,
                                            Components::SurfaceBlend::kMaxCustomRadiusMeters);
        return out;
    }

    if (!settings.Enabled)
        return out;

    const bool isCharacterOrDynamic = hints.IsSkinnedOrCharacter || hints.IsDynamicActor;

    if (settings.AutoBlendPlacedAssetsOnTerrain && worldHasTerrain)
    {
        if (hints.IsTerrain)
        {
            if (settings.AutoBlendTerrain)
            {
                out.Preset = settings.AutoTerrainPreset;
                out.EffectiveGroupMask = Components::SurfaceBlend::kTerrainGroupMask;
            }
            return out;
        }
        if (isCharacterOrDynamic && settings.ExcludeCharactersAndDynamicActors)
            return out;
        if (hints.IsTreeOrFoliage)
        {
            if (settings.AutoBlendTreesAndFoliage)
            {
                out.Preset = settings.AutoLargeAssetPreset;
                out.EffectiveGroupMask = Components::SurfaceBlend::kEnvironmentGroupMask;
            }
            return out;
        }
        if (settings.AutoBlendRocksAndStaticProps)
        {
            out.Preset = (hints.WorldBoundingRadiusMeters >= settings.AutoLargeAssetThresholdMeters)
                             ? settings.AutoLargeAssetPreset
                             : settings.AutoSmallPropPreset;
            out.EffectiveGroupMask = Components::SurfaceBlend::kEnvironmentGroupMask;
            return out;
        }
    }

    if (settings.BlendAllMeshesByDefault)
    {
        if (isCharacterOrDynamic && settings.ExcludeCharactersAndDynamicActors)
            return out;
        out.Preset = settings.DefaultPreset;
        out.EffectiveGroupMask = settings.DefaultGroupMask;
        return out;
    }

    return out;
}

SurfaceBlendProjectSettings SurfaceBlendProjectSettings::ReadFrom(const nlohmann::json& rendering)
{
    SurfaceBlendProjectSettings result{};
    if (!rendering.is_object())
        return result;
    const auto it = rendering.find(kSurfaceBlendKey);
    if (it == rendering.end() || !it->is_object())
        return result;

    const nlohmann::json& sb = *it;
    auto& s = result.Settings;
    auto readBool = [&](const char* key, bool& dst) {
        if (auto f = sb.find(key); f != sb.end() && f->is_boolean())
            dst = f->get<bool>();
    };
    auto readFloat = [&](const char* key, float& dst, float lo, float hi) {
        if (auto f = sb.find(key); f != sb.end() && f->is_number())
            dst = std::clamp(f->get<float>(), lo, hi);
    };
    auto readInt = [&](const char* key, int& dst) {
        if (auto f = sb.find(key); f != sb.end() && f->is_number_integer())
            dst = f->get<int>();
    };

    readBool("enabled", s.Enabled);
    readFloat("blendStrength", s.BlendStrength, 0.0f, 1.0f);
    readBool("blendAllMeshesByDefault", s.BlendAllMeshesByDefault);
    readBool("autoBlendPlacedAssetsOnTerrain", s.AutoBlendPlacedAssetsOnTerrain);
    readBool("autoBlendTerrain", s.AutoBlendTerrain);
    readBool("autoBlendTreesAndFoliage", s.AutoBlendTreesAndFoliage);
    readBool("autoBlendRocksAndStaticProps", s.AutoBlendRocksAndStaticProps);
    readBool("excludeCharactersAndDynamicActors", s.ExcludeCharactersAndDynamicActors);

    int presetInt = static_cast<int>(s.DefaultPreset);
    readInt("defaultPreset", presetInt);
    s.DefaultPreset = ClampPreset(presetInt);

    int terrainPresetInt = static_cast<int>(s.AutoTerrainPreset);
    readInt("autoTerrainPreset", terrainPresetInt);
    s.AutoTerrainPreset = ClampPreset(terrainPresetInt);

    int largePresetInt = static_cast<int>(s.AutoLargeAssetPreset);
    readInt("autoLargeAssetPreset", largePresetInt);
    s.AutoLargeAssetPreset = ClampPreset(largePresetInt);

    int smallPresetInt = static_cast<int>(s.AutoSmallPropPreset);
    readInt("autoSmallPropPreset", smallPresetInt);
    s.AutoSmallPropPreset = ClampPreset(smallPresetInt);

    readFloat("autoLargeAssetThresholdMeters", s.AutoLargeAssetThresholdMeters, 0.05f, 10.0f);
    readFloat("smallRadiusMeters", s.PresetRadiusMeters[1], 0.01f, 4.0f);
    readFloat("mediumRadiusMeters", s.PresetRadiusMeters[2], 0.01f, 4.0f);
    readFloat("largeRadiusMeters", s.PresetRadiusMeters[3], 0.01f, 4.0f);
    readFloat("extraLargeRadiusMeters", s.PresetRadiusMeters[4], 0.01f, 4.0f);
    readFloat("smallSoftness", s.PresetSoftness[1], 0.0f, 1.0f);
    readFloat("mediumSoftness", s.PresetSoftness[2], 0.0f, 1.0f);
    readFloat("largeSoftness", s.PresetSoftness[3], 0.0f, 1.0f);
    readFloat("extraLargeSoftness", s.PresetSoftness[4], 0.0f, 1.0f);
    readFloat("noiseAmplitude", s.NoiseAmplitude, 0.0f, 1.0f);
    readFloat("noiseScale", s.NoiseScale, 0.1f, 50.0f);
    readBool("useWorldSpaceNoise", s.UseWorldSpaceNoise);
    readBool("ditheredBlend", s.DitheredBlend);

    int qualityInt = static_cast<int>(s.Quality);
    readInt("quality", qualityInt);
    s.Quality = ClampQuality(qualityInt);

    int debugInt = static_cast<int>(s.DebugMode);
    readInt("debugMode", debugInt);
    s.DebugMode = ClampDebugMode(debugInt);
    readFloat("splitPosition", s.SplitPosition, 0.0f, 1.0f);

    return result;
}

void SurfaceBlendProjectSettings::WriteTo(nlohmann::json& rendering) const
{
    if (!rendering.is_object())
        rendering = nlohmann::json::object();
    const auto& s = Settings;
    nlohmann::json sb = nlohmann::json::object();
    sb["enabled"] = s.Enabled;
    sb["blendStrength"] = s.BlendStrength;
    sb["blendAllMeshesByDefault"] = s.BlendAllMeshesByDefault;
    sb["defaultPreset"] = static_cast<int>(s.DefaultPreset);
    sb["autoBlendPlacedAssetsOnTerrain"] = s.AutoBlendPlacedAssetsOnTerrain;
    sb["autoBlendTerrain"] = s.AutoBlendTerrain;
    sb["autoBlendTreesAndFoliage"] = s.AutoBlendTreesAndFoliage;
    sb["autoBlendRocksAndStaticProps"] = s.AutoBlendRocksAndStaticProps;
    sb["excludeCharactersAndDynamicActors"] = s.ExcludeCharactersAndDynamicActors;
    sb["autoTerrainPreset"] = static_cast<int>(s.AutoTerrainPreset);
    sb["autoLargeAssetPreset"] = static_cast<int>(s.AutoLargeAssetPreset);
    sb["autoSmallPropPreset"] = static_cast<int>(s.AutoSmallPropPreset);
    sb["autoLargeAssetThresholdMeters"] = s.AutoLargeAssetThresholdMeters;
    sb["smallRadiusMeters"] = s.PresetRadiusMeters[1];
    sb["mediumRadiusMeters"] = s.PresetRadiusMeters[2];
    sb["largeRadiusMeters"] = s.PresetRadiusMeters[3];
    sb["extraLargeRadiusMeters"] = s.PresetRadiusMeters[4];
    sb["smallSoftness"] = s.PresetSoftness[1];
    sb["mediumSoftness"] = s.PresetSoftness[2];
    sb["largeSoftness"] = s.PresetSoftness[3];
    sb["extraLargeSoftness"] = s.PresetSoftness[4];
    sb["noiseAmplitude"] = s.NoiseAmplitude;
    sb["noiseScale"] = s.NoiseScale;
    sb["useWorldSpaceNoise"] = s.UseWorldSpaceNoise;
    sb["ditheredBlend"] = s.DitheredBlend;
    sb["quality"] = static_cast<int>(s.Quality);
    sb["debugMode"] = static_cast<int>(s.DebugMode);
    sb["splitPosition"] = s.SplitPosition;
    rendering[kSurfaceBlendKey] = std::move(sb);
}

SurfaceBlendProjectSettings SurfaceBlendProjectSettings::Load(const std::filesystem::path& workspaceRoot)
{
    if (workspaceRoot.empty())
        return {};
    const std::filesystem::path settingsPath = workspaceRoot / ".Editor" / "ProjectSettings.json";
    std::ifstream in(settingsPath);
    if (!in.is_open())
        return {};
    try
    {
        nlohmann::json root;
        in >> root;
        if (root.is_object() && root.contains(kRenderingKey))
            return ReadFrom(root[kRenderingKey]);
    }
    catch (...)
    {
    }
    return {};
}

SurfaceBlendProjectSettings SurfaceBlendProjectSettings::SanitizedForShipping() const
{
    SurfaceBlendProjectSettings copy = *this;
    copy.Settings.DebugMode = Components::SurfaceBlendDebugMode::Off;
    copy.Settings.SplitPosition = 0.5f;
    return copy;
}

void SurfaceBlendProjectSettings::ApplyTo(RenderServices& services) const
{
    services.EnsureFeature<SurfaceBlendFeature>().SetProjectSettings(Settings);
}

void SurfaceBlendProjectSettings::ApplyToRuntime(RenderServices& services) const
{
    SanitizedForShipping().ApplyTo(services);
}

} // namespace GameEngine::Engine::Renderer
