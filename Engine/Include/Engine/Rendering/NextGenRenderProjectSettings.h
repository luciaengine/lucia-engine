#pragma once

#include "Rendering/Passes/NextGenRenderOptions.h"

#include <filesystem>
#include <string_view>

#include <nlohmann/json_fwd.hpp>

namespace GameEngine::Rendering
{

const char* NextGenVrsModeToToken(Passes::VrsMode mode);
bool TryParseNextGenVrsMode(std::string_view token, Passes::VrsMode& outMode);

const char* NextGenTransparencyModeToToken(Passes::TransparencyMode mode);
bool TryParseNextGenTransparencyMode(std::string_view token, Passes::TransparencyMode& outMode);

const char* NextGenDirectLightingModeToToken(Passes::DirectLightingMode mode);
bool TryParseNextGenDirectLightingMode(std::string_view token, Passes::DirectLightingMode& outMode);

const char* NextGenGiModeToToken(Passes::GiMode mode);
bool TryParseNextGenGiMode(std::string_view token, Passes::GiMode& outMode);

const char* NextGenSpecularGiModeToToken(Passes::SpecularGiMode mode);
bool TryParseNextGenSpecularGiMode(std::string_view token, Passes::SpecularGiMode& outMode);

const char* NextGenDenoiserModeToToken(Passes::DenoiserMode mode);
bool TryParseNextGenDenoiserMode(std::string_view token, Passes::DenoiserMode& outMode);

const char* NextGenDenoisedUpscaleModeToToken(Passes::DenoisedUpscaleMode mode);
bool TryParseNextGenDenoisedUpscaleMode(std::string_view token, Passes::DenoisedUpscaleMode& outMode);

const char* NextGenFrameGenerationModeToToken(Passes::FrameGenerationMode mode);
bool TryParseNextGenFrameGenerationMode(std::string_view token, Passes::FrameGenerationMode& outMode);

const char* NextGenClusterLodModeToToken(Passes::ClusterLodMode mode);
bool TryParseNextGenClusterLodMode(std::string_view token, Passes::ClusterLodMode& outMode);

const char* NextGenVolumetricFroxelModeToToken(Passes::VolumetricFroxelLightingMode mode);
bool TryParseNextGenVolumetricFroxelMode(std::string_view token, Passes::VolumetricFroxelLightingMode& outMode);

const char* NextGenDebugViewToToken(Passes::NextGenDebugView view);
bool TryParseNextGenDebugView(std::string_view token, Passes::NextGenDebugView& outView);

/// Project-wide next-generation rendering pipeline toggles serialized under
/// `"rendering": { "nextGen": { ... } }` in `.Editor/ProjectSettings.json`.
struct NextGenRenderProjectSettings
{
    static constexpr float kMinVrsFoveationRadius = 0.05f;
    static constexpr float kMaxVrsFoveationRadius = 1.0f;
    static constexpr float kDefaultVrsFoveationRadius = 0.45f;

    Passes::DirectLightingMode DirectLighting = Passes::DirectLightingMode::Clustered;
    Passes::GiMode GlobalIllumination = Passes::GiMode::DDGI;
    Passes::SpecularGiMode SpecularGi = Passes::SpecularGiMode::SSSR;
    Passes::DenoiserMode Denoiser = Passes::DenoiserMode::Off;
    Passes::ClusterLodMode ClusterLod = Passes::ClusterLodMode::Off;
    Passes::TransparencyMode Transparency = Passes::TransparencyMode::Sorted;
    Passes::VolumetricFroxelLightingMode VolumetricFroxel = Passes::VolumetricFroxelLightingMode::Off;
    Passes::VrsMode Vrs = Passes::VrsMode::Off;
    float VrsFoveationRadius = kDefaultVrsFoveationRadius;
    Passes::DenoisedUpscaleMode DenoisedUpscale = Passes::DenoisedUpscaleMode::Off;
    Passes::FrameGenerationMode FrameGeneration = Passes::FrameGenerationMode::Off;
    Passes::NextGenDebugView DebugView = Passes::NextGenDebugView::Off;
    float DebugSplitPosition = 1.0f;

    bool operator==(const NextGenRenderProjectSettings&) const = default;

    static NextGenRenderProjectSettings ReadFrom(const nlohmann::json& rendering);
    void WriteTo(nlohmann::json& rendering) const;

    /// Applies settings to process options while letting explicit `GE_*` env vars keep priority.
    void ApplyToProcessOptions() const;
};

} // namespace GameEngine::Rendering
