#pragma once

// Declarative render option descriptors and compatibility validator.
// Populated from RenderOptionMatrix.def, the single source of truth shared with docs generation.

#include "Rendering/Core/RendererProfile.h"
#include "Rendering/Passes/NextGenRenderOptions.h"
#include "Types/Types.h"

#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

namespace GameEngine
{
namespace Rendering
{

enum class RenderOptionTier : uint8
{
    Any = 0,
    FullOnly
};

enum class RenderOptionStatus : uint8
{
    Active = 0,
    OptIn,
    Experimental
};

struct RenderOptionDescriptor
{
    std::string_view Id;
    std::string_view Group;
    std::string_view Name;
    RenderOptionTier RequiredTier = RenderOptionTier::Any;
    RenderOptionStatus Status = RenderOptionStatus::Active;
    std::string_view EnvVar;
    std::string_view CostNote;
};

struct RenderOptionConflictRule
{
    std::string_view Code;
    std::string_view OptionA;
    std::string_view OptionB;
    std::string_view Reason;
    std::string_view Fix;
};

struct RenderOptionConflict
{
    std::string_view Code;
    std::string_view Reason;
    std::string_view Fix;
};

struct RenderOptionSnapshot
{
    Passes::VrsMode Vrs = Passes::VrsMode::Off;
    Passes::TransparencyMode Transparency = Passes::TransparencyMode::Sorted;
    Passes::DirectLightingMode DirectLighting = Passes::DirectLightingMode::Clustered;
    Passes::GiMode Gi = Passes::GiMode::DDGI;
    Passes::SpecularGiMode SpecularGi = Passes::SpecularGiMode::SSSR;
    Passes::DenoiserMode Denoiser = Passes::DenoiserMode::Off;
    Passes::DenoisedUpscaleMode DenoisedUpscale = Passes::DenoisedUpscaleMode::Off;
    Passes::FrameGenerationMode FrameGeneration = Passes::FrameGenerationMode::Off;
    Passes::ClusterLodMode ClusterLod = Passes::ClusterLodMode::Off;

    static RenderOptionSnapshot CaptureCurrent();
};

std::span<const RenderOptionDescriptor> GetRenderOptionDescriptors();
std::span<const RenderOptionConflictRule> GetRenderOptionConflictRules();

// Validate a resolved RendererProfile against a set of NextGen render options.
// Returns all triggered conflict rules with stable GE-OPT-* codes and remediation text.
std::vector<RenderOptionConflict> ValidateRenderOptions(
    const RendererProfile& profile,
    const RenderOptionSnapshot& snapshot);

} // namespace Rendering
} // namespace GameEngine
