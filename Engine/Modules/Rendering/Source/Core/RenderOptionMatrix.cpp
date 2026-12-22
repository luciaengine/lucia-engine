#include "Rendering/Core/RenderOptionMatrix.h"

namespace GameEngine
{
namespace Rendering
{
namespace
{

constexpr RenderOptionDescriptor kOptionDescriptors[] = {
#define GE_RENDER_OPTION(Id, Group, Name, TierReq, Status, EnvVar, CostNote) \
    RenderOptionDescriptor{#Id, Group, Name, RenderOptionTier::TierReq, RenderOptionStatus::Status, EnvVar, CostNote},
#define GE_RENDER_OPTION_CONFLICT(Code, OptionA, OptionB, Reason, Fix)
#include "Rendering/Core/RenderOptionMatrix.def"
};

constexpr RenderOptionConflictRule kConflictRules[] = {
#define GE_RENDER_OPTION(Id, Group, Name, TierReq, Status, EnvVar, CostNote)
#define GE_RENDER_OPTION_CONFLICT(Code, OptionA, OptionB, Reason, Fix) \
    RenderOptionConflictRule{Code, OptionA, OptionB, Reason, Fix},
#include "Rendering/Core/RenderOptionMatrix.def"
};

void AddConflictByCode(std::vector<RenderOptionConflict>& out, std::string_view code)
{
    for (const RenderOptionConflictRule& rule : kConflictRules)
    {
        if (rule.Code == code)
        {
            out.push_back(RenderOptionConflict{rule.Code, rule.Reason, rule.Fix});
            return;
        }
    }
}

} // namespace

RenderOptionSnapshot RenderOptionSnapshot::CaptureCurrent()
{
    RenderOptionSnapshot snapshot{};
    snapshot.Vrs = Passes::GetVrsMode();
    snapshot.Transparency = Passes::GetTransparencyMode();
    snapshot.DirectLighting = Passes::GetDirectLightingMode();
    snapshot.Gi = Passes::GetGiMode();
    snapshot.SpecularGi = Passes::GetSpecularGiMode();
    snapshot.Denoiser = Passes::GetDenoiserMode();
    snapshot.DenoisedUpscale = Passes::GetDenoisedUpscaleMode();
    snapshot.FrameGeneration = Passes::GetFrameGenerationMode();
    snapshot.ClusterLod = Passes::GetClusterLodMode();
    return snapshot;
}

std::span<const RenderOptionDescriptor> GetRenderOptionDescriptors()
{
    return kOptionDescriptors;
}

std::span<const RenderOptionConflictRule> GetRenderOptionConflictRules()
{
    return kConflictRules;
}

std::vector<RenderOptionConflict> ValidateRenderOptions(
    const RendererProfile& profile,
    const RenderOptionSnapshot& snapshot)
{
    std::vector<RenderOptionConflict> conflicts;

    if (profile.IsCompat())
    {
        if (snapshot.DirectLighting == Passes::DirectLightingMode::RestirDI)
            AddConflictByCode(conflicts, "GE-OPT-001");
        if (snapshot.Gi == Passes::GiMode::WorldRadianceCache)
            AddConflictByCode(conflicts, "GE-OPT-002");
        if (snapshot.SpecularGi == Passes::SpecularGiMode::RestirSpecularGI)
            AddConflictByCode(conflicts, "GE-OPT-003");
        if (snapshot.Transparency == Passes::TransparencyMode::AdaptiveVoxelOit)
            AddConflictByCode(conflicts, "GE-OPT-004");
        if (snapshot.Vrs != Passes::VrsMode::Off)
            AddConflictByCode(conflicts, "GE-OPT-005");
        if (snapshot.FrameGeneration != Passes::FrameGenerationMode::Off)
            AddConflictByCode(conflicts, "GE-OPT-009");
    }

    if (snapshot.ClusterLod == Passes::ClusterLodMode::MeshShader && !profile.UseMeshShaders)
        AddConflictByCode(conflicts, "GE-OPT-006");

    if (snapshot.DirectLighting == Passes::DirectLightingMode::RestirDI && !profile.UseRayTracing)
        AddConflictByCode(conflicts, "GE-OPT-007");

    if (snapshot.SpecularGi == Passes::SpecularGiMode::RestirSpecularGI && !profile.UseRayTracing)
        AddConflictByCode(conflicts, "GE-OPT-008");

    if (snapshot.DenoisedUpscale == Passes::DenoisedUpscaleMode::Force &&
        snapshot.Denoiser == Passes::DenoiserMode::Off)
    {
        AddConflictByCode(conflicts, "GE-OPT-010");
    }

    return conflicts;
}

} // namespace Rendering
} // namespace GameEngine
