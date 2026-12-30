#include "Engine/Rendering/NextGenRenderProjectSettings.h"

#include "Mathematics/Interpolation.h"
#include "Types/StringUtils.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <string>

#include <nlohmann/json.hpp>

namespace GameEngine::Rendering
{
namespace
{

template <typename EnumT>
struct TokenEntry
{
    EnumT Value;
    const char* Token;
};

template <typename EnumT, size_t N>
const char* EnumToToken(EnumT value, const std::array<TokenEntry<EnumT>, N>& table)
{
    for (const auto& entry : table)
    {
        if (entry.Value == value)
            return entry.Token;
    }
    return table[0].Token;
}

template <typename EnumT, size_t N>
bool TryParseEnum(std::string_view token, const std::array<TokenEntry<EnumT>, N>& table, EnumT& outValue)
{
    const std::string lower = ToLowerAscii(std::string(token));
    for (const auto& entry : table)
    {
        if (lower == entry.Token)
        {
            outValue = entry.Value;
            return true;
        }
    }
    return false;
}

constexpr std::array<TokenEntry<Passes::VrsMode>, 3> kVrsTokens = {{
    {Passes::VrsMode::Off, "off"},
    {Passes::VrsMode::Adaptive, "adaptive"},
    {Passes::VrsMode::Foveated, "foveated"},
}};

constexpr std::array<TokenEntry<Passes::TransparencyMode>, 2> kTransparencyTokens = {{
    {Passes::TransparencyMode::Sorted, "sorted"},
    {Passes::TransparencyMode::AdaptiveVoxelOit, "avboit"},
}};

constexpr std::array<TokenEntry<Passes::DirectLightingMode>, 2> kDirectLightingTokens = {{
    {Passes::DirectLightingMode::Clustered, "clustered"},
    {Passes::DirectLightingMode::RestirDI, "restir"},
}};

constexpr std::array<TokenEntry<Passes::GiMode>, 2> kGiTokens = {{
    {Passes::GiMode::DDGI, "ddgi"},
    {Passes::GiMode::WorldRadianceCache, "wrc"},
}};

constexpr std::array<TokenEntry<Passes::SpecularGiMode>, 2> kSpecularGiTokens = {{
    {Passes::SpecularGiMode::SSSR, "sssr"},
    {Passes::SpecularGiMode::RestirSpecularGI, "restir"},
}};

constexpr std::array<TokenEntry<Passes::DenoiserMode>, 2> kDenoiserTokens = {{
    {Passes::DenoiserMode::Off, "off"},
    {Passes::DenoiserMode::SpatiotemporalSVGF, "svgf"},
}};

constexpr std::array<TokenEntry<Passes::DenoisedUpscaleMode>, 3> kDenoisedUpscaleTokens = {{
    {Passes::DenoisedUpscaleMode::Off, "off"},
    {Passes::DenoisedUpscaleMode::Auto, "auto"},
    {Passes::DenoisedUpscaleMode::Force, "force"},
}};

constexpr std::array<TokenEntry<Passes::FrameGenerationMode>, 2> kFrameGenTokens = {{
    {Passes::FrameGenerationMode::Off, "off"},
    {Passes::FrameGenerationMode::MetalFX, "metalfx"},
}};

constexpr std::array<TokenEntry<Passes::ClusterLodMode>, 3> kClusterLodTokens = {{
    {Passes::ClusterLodMode::Off, "off"},
    {Passes::ClusterLodMode::Compute, "compute"},
    {Passes::ClusterLodMode::MeshShader, "mesh"},
}};

constexpr std::array<TokenEntry<Passes::VolumetricFroxelLightingMode>, 2> kFroxelTokens = {{
    {Passes::VolumetricFroxelLightingMode::Off, "off"},
    {Passes::VolumetricFroxelLightingMode::Unified, "unified"},
}};

constexpr std::array<TokenEntry<Passes::NextGenDebugView>, 6> kDebugViewTokens = {{
    {Passes::NextGenDebugView::Off, "off"},
    {Passes::NextGenDebugView::VrsRate, "vrs"},
    {Passes::NextGenDebugView::RestirConfidence, "restir"},
    {Passes::NextGenDebugView::GiCacheCells, "gi"},
    {Passes::NextGenDebugView::ReactiveMask, "reactive"},
    {Passes::NextGenDebugView::ClusterLodId, "clusterlod"},
}};

bool HasEnvOverride(const char* name)
{
    const char* val = std::getenv(name);
    return val != nullptr && val[0] != '\0';
}

float ClampRadius(float v)
{
    if (!std::isfinite(v))
        return NextGenRenderProjectSettings::kDefaultVrsFoveationRadius;
    return std::clamp(v, NextGenRenderProjectSettings::kMinVrsFoveationRadius,
                      NextGenRenderProjectSettings::kMaxVrsFoveationRadius);
}

template <typename EnumT, typename ParseFn>
void ReadTokenField(const nlohmann::json& obj, const char* key, ParseFn parseFn, EnumT& target)
{
    if (obj.contains(key) && obj[key].is_string())
    {
        EnumT parsed{};
        if (parseFn(obj[key].get<std::string>(), parsed))
            target = parsed;
    }
}

} // namespace

const char* NextGenVrsModeToToken(Passes::VrsMode mode) { return EnumToToken(mode, kVrsTokens); }
bool TryParseNextGenVrsMode(std::string_view token, Passes::VrsMode& outMode)
{
    return TryParseEnum(token, kVrsTokens, outMode);
}

const char* NextGenTransparencyModeToToken(Passes::TransparencyMode mode)
{
    return EnumToToken(mode, kTransparencyTokens);
}
bool TryParseNextGenTransparencyMode(std::string_view token, Passes::TransparencyMode& outMode)
{
    return TryParseEnum(token, kTransparencyTokens, outMode);
}

const char* NextGenDirectLightingModeToToken(Passes::DirectLightingMode mode)
{
    return EnumToToken(mode, kDirectLightingTokens);
}
bool TryParseNextGenDirectLightingMode(std::string_view token, Passes::DirectLightingMode& outMode)
{
    return TryParseEnum(token, kDirectLightingTokens, outMode);
}

const char* NextGenGiModeToToken(Passes::GiMode mode) { return EnumToToken(mode, kGiTokens); }
bool TryParseNextGenGiMode(std::string_view token, Passes::GiMode& outMode)
{
    return TryParseEnum(token, kGiTokens, outMode);
}

const char* NextGenSpecularGiModeToToken(Passes::SpecularGiMode mode)
{
    return EnumToToken(mode, kSpecularGiTokens);
}
bool TryParseNextGenSpecularGiMode(std::string_view token, Passes::SpecularGiMode& outMode)
{
    return TryParseEnum(token, kSpecularGiTokens, outMode);
}

const char* NextGenDenoiserModeToToken(Passes::DenoiserMode mode) { return EnumToToken(mode, kDenoiserTokens); }
bool TryParseNextGenDenoiserMode(std::string_view token, Passes::DenoiserMode& outMode)
{
    return TryParseEnum(token, kDenoiserTokens, outMode);
}

const char* NextGenDenoisedUpscaleModeToToken(Passes::DenoisedUpscaleMode mode)
{
    return EnumToToken(mode, kDenoisedUpscaleTokens);
}
bool TryParseNextGenDenoisedUpscaleMode(std::string_view token, Passes::DenoisedUpscaleMode& outMode)
{
    return TryParseEnum(token, kDenoisedUpscaleTokens, outMode);
}

const char* NextGenFrameGenerationModeToToken(Passes::FrameGenerationMode mode)
{
    return EnumToToken(mode, kFrameGenTokens);
}
bool TryParseNextGenFrameGenerationMode(std::string_view token, Passes::FrameGenerationMode& outMode)
{
    return TryParseEnum(token, kFrameGenTokens, outMode);
}

const char* NextGenClusterLodModeToToken(Passes::ClusterLodMode mode)
{
    return EnumToToken(mode, kClusterLodTokens);
}
bool TryParseNextGenClusterLodMode(std::string_view token, Passes::ClusterLodMode& outMode)
{
    return TryParseEnum(token, kClusterLodTokens, outMode);
}

const char* NextGenVolumetricFroxelModeToToken(Passes::VolumetricFroxelLightingMode mode)
{
    return EnumToToken(mode, kFroxelTokens);
}
bool TryParseNextGenVolumetricFroxelMode(std::string_view token, Passes::VolumetricFroxelLightingMode& outMode)
{
    return TryParseEnum(token, kFroxelTokens, outMode);
}

const char* NextGenDebugViewToToken(Passes::NextGenDebugView view) { return EnumToToken(view, kDebugViewTokens); }
bool TryParseNextGenDebugView(std::string_view token, Passes::NextGenDebugView& outView)
{
    return TryParseEnum(token, kDebugViewTokens, outView);
}

NextGenRenderProjectSettings NextGenRenderProjectSettings::ReadFrom(const nlohmann::json& rendering)
{
    NextGenRenderProjectSettings s{};
    if (!rendering.is_object() || !rendering.contains("nextGen") || !rendering["nextGen"].is_object())
        return s;

    const nlohmann::json& ng = rendering["nextGen"];
    ReadTokenField(ng, "directLighting", TryParseNextGenDirectLightingMode, s.DirectLighting);
    ReadTokenField(ng, "globalIllumination", TryParseNextGenGiMode, s.GlobalIllumination);
    ReadTokenField(ng, "specularGi", TryParseNextGenSpecularGiMode, s.SpecularGi);
    ReadTokenField(ng, "denoiser", TryParseNextGenDenoiserMode, s.Denoiser);
    ReadTokenField(ng, "clusterLod", TryParseNextGenClusterLodMode, s.ClusterLod);
    ReadTokenField(ng, "transparency", TryParseNextGenTransparencyMode, s.Transparency);
    ReadTokenField(ng, "volumetricFroxel", TryParseNextGenVolumetricFroxelMode, s.VolumetricFroxel);
    ReadTokenField(ng, "vrs", TryParseNextGenVrsMode, s.Vrs);
    if (ng.contains("vrsFoveationRadius") && ng["vrsFoveationRadius"].is_number())
        s.VrsFoveationRadius = ClampRadius(ng["vrsFoveationRadius"].get<float>());
    ReadTokenField(ng, "denoisedUpscale", TryParseNextGenDenoisedUpscaleMode, s.DenoisedUpscale);
    ReadTokenField(ng, "frameGeneration", TryParseNextGenFrameGenerationMode, s.FrameGeneration);
    ReadTokenField(ng, "debugView", TryParseNextGenDebugView, s.DebugView);
    if (ng.contains("debugSplitPosition") && ng["debugSplitPosition"].is_number())
    {
        const float raw = ng["debugSplitPosition"].get<float>();
        s.DebugSplitPosition = std::isfinite(raw) ? Math::Clamp01(raw) : 1.0f;
    }
    return s;
}

void NextGenRenderProjectSettings::WriteTo(nlohmann::json& rendering) const
{
    if (!rendering.is_object())
        rendering = nlohmann::json::object();

    rendering["nextGen"] = {
        {"directLighting", NextGenDirectLightingModeToToken(DirectLighting)},
        {"globalIllumination", NextGenGiModeToToken(GlobalIllumination)},
        {"specularGi", NextGenSpecularGiModeToToken(SpecularGi)},
        {"denoiser", NextGenDenoiserModeToToken(Denoiser)},
        {"clusterLod", NextGenClusterLodModeToToken(ClusterLod)},
        {"transparency", NextGenTransparencyModeToToken(Transparency)},
        {"volumetricFroxel", NextGenVolumetricFroxelModeToToken(VolumetricFroxel)},
        {"vrs", NextGenVrsModeToToken(Vrs)},
        {"vrsFoveationRadius", ClampRadius(VrsFoveationRadius)},
        {"denoisedUpscale", NextGenDenoisedUpscaleModeToToken(DenoisedUpscale)},
        {"frameGeneration", NextGenFrameGenerationModeToToken(FrameGeneration)},
        {"debugView", NextGenDebugViewToToken(DebugView)},
        {"debugSplitPosition", std::isfinite(DebugSplitPosition) ? Math::Clamp01(DebugSplitPosition) : 1.0f},
    };
}

void NextGenRenderProjectSettings::ApplyToProcessOptions() const
{
    if (!HasEnvOverride("GE_DIRECT_LIGHTING_MODE"))
        Passes::SetDirectLightingMode(DirectLighting);
    if (!HasEnvOverride("GE_GI_MODE"))
        Passes::SetGiMode(GlobalIllumination);
    if (!HasEnvOverride("GE_SPECULAR_GI_MODE"))
        Passes::SetSpecularGiMode(SpecularGi);
    if (!HasEnvOverride("GE_DENOISER_MODE"))
        Passes::SetDenoiserMode(Denoiser);
    if (!HasEnvOverride("GE_CLUSTER_LOD_MODE"))
        Passes::SetClusterLodMode(ClusterLod);
    if (!HasEnvOverride("GE_OIT_MODE"))
        Passes::SetTransparencyMode(Transparency);
    if (!HasEnvOverride("GE_VOLUMETRIC_FROXEL_MODE"))
        Passes::SetVolumetricFroxelLightingMode(VolumetricFroxel);
    if (!HasEnvOverride("GE_VRS_MODE"))
        Passes::SetVrsMode(Vrs);
    Passes::SetVrsFoveationRadius(ClampRadius(VrsFoveationRadius));
    if (!HasEnvOverride("GE_DENOISED_UPSCALE_MODE"))
        Passes::SetDenoisedUpscaleMode(DenoisedUpscale);
    if (!HasEnvOverride("GE_FRAME_GEN_MODE"))
        Passes::SetFrameGenerationMode(FrameGeneration);
    if (!HasEnvOverride("GE_NEXTGEN_DEBUG_VIEW"))
        Passes::SetNextGenDebugView(DebugView);
    if (!HasEnvOverride("GE_NEXTGEN_DEBUG_SPLIT"))
        Passes::SetNextGenDebugSplitPosition(DebugSplitPosition);
}

} // namespace GameEngine::Rendering
