#include "Rendering/Core/RenderOptionMatrix.h"

#include <gtest/gtest.h>

using namespace GameEngine::Rendering;

namespace
{
RendererProfile MakeFullProfile(bool meshShaders = true, bool rayTracing = true)
{
    RendererProfile p{};
    p.ActiveTier = RendererProfile::Tier::Full;
    p.UseBindlessMaterials = true;
    p.UseGpuDrivenDraws = true;
    p.UseGpuOcclusionCulling = true;
    p.UseMeshShaders = meshShaders;
    p.UseRayTracing = rayTracing;
    return p;
}

RendererProfile MakeCompatProfile()
{
    RendererProfile p{};
    p.ActiveTier = RendererProfile::Tier::Compatibility;
    p.UseBindlessMaterials = false;
    p.UseGpuDrivenDraws = false;
    p.UseGpuOcclusionCulling = false;
    p.UseMeshShaders = false;
    p.UseRayTracing = false;
    return p;
}

bool HasCode(const std::vector<RenderOptionConflict>& conflicts, std::string_view code)
{
    for (const RenderOptionConflict& c : conflicts)
    {
        if (c.Code == code)
            return true;
    }
    return false;
}
} // namespace

TEST(RenderOptionMatrix, DescriptorsAndRulesArePopulated)
{
    EXPECT_FALSE(GetRenderOptionDescriptors().empty());
    EXPECT_FALSE(GetRenderOptionConflictRules().empty());
    for (const RenderOptionDescriptor& desc : GetRenderOptionDescriptors())
    {
        EXPECT_FALSE(desc.Id.empty());
        EXPECT_FALSE(desc.Name.empty());
    }
}

TEST(RenderOptionMatrix, FullDefaultsHaveNoConflicts)
{
    const RenderOptionSnapshot defaults{};
    const auto conflicts = ValidateRenderOptions(MakeFullProfile(), defaults);
    EXPECT_TRUE(conflicts.empty());
}

TEST(RenderOptionMatrix, CompatibilityRejectsFullOnlyOptions)
{
    RenderOptionSnapshot snap{};
    snap.DirectLighting = Passes::DirectLightingMode::RestirDI;
    snap.Gi = Passes::GiMode::WorldRadianceCache;
    snap.SpecularGi = Passes::SpecularGiMode::RestirSpecularGI;
    snap.Transparency = Passes::TransparencyMode::AdaptiveVoxelOit;
    snap.Vrs = Passes::VrsMode::Adaptive;
    snap.FrameGeneration = Passes::FrameGenerationMode::MetalFX;
    snap.ClusterLod = Passes::ClusterLodMode::MeshShader;

    const auto conflicts = ValidateRenderOptions(MakeCompatProfile(), snap);
    EXPECT_TRUE(HasCode(conflicts, "GE-OPT-001"));
    EXPECT_TRUE(HasCode(conflicts, "GE-OPT-002"));
    EXPECT_TRUE(HasCode(conflicts, "GE-OPT-003"));
    EXPECT_TRUE(HasCode(conflicts, "GE-OPT-004"));
    EXPECT_TRUE(HasCode(conflicts, "GE-OPT-005"));
    EXPECT_TRUE(HasCode(conflicts, "GE-OPT-006"));
    EXPECT_TRUE(HasCode(conflicts, "GE-OPT-007"));
    EXPECT_TRUE(HasCode(conflicts, "GE-OPT-008"));
    EXPECT_TRUE(HasCode(conflicts, "GE-OPT-009"));
}

TEST(RenderOptionMatrix, ForcedDenoisedUpscaleRequiresDenoiser)
{
    RenderOptionSnapshot snap{};
    snap.DenoisedUpscale = Passes::DenoisedUpscaleMode::Force;
    snap.Denoiser = Passes::DenoiserMode::Off;

    const auto bad = ValidateRenderOptions(MakeFullProfile(), snap);
    EXPECT_TRUE(HasCode(bad, "GE-OPT-010"));

    snap.Denoiser = Passes::DenoiserMode::SpatiotemporalSVGF;
    const auto good = ValidateRenderOptions(MakeFullProfile(), snap);
    EXPECT_FALSE(HasCode(good, "GE-OPT-010"));
}

TEST(RenderOptionMatrix, NextGenDebugSplitAndInstanceClampAndRoundTrip)
{
    const float prevSplit = Passes::GetNextGenDebugSplitPosition();
    const uint32_t prevInst = Passes::GetNextGenDebugIsolatedInstance();

    Passes::SetNextGenDebugSplitPosition(-0.5f);
    EXPECT_FLOAT_EQ(Passes::GetNextGenDebugSplitPosition(), 0.0f);
    Passes::SetNextGenDebugSplitPosition(2.5f);
    EXPECT_FLOAT_EQ(Passes::GetNextGenDebugSplitPosition(), 1.0f);
    Passes::SetNextGenDebugSplitPosition(0.42f);
    EXPECT_FLOAT_EQ(Passes::GetNextGenDebugSplitPosition(), 0.42f);
    Passes::SetNextGenDebugSplitPosition(std::numeric_limits<float>::quiet_NaN());
    EXPECT_FLOAT_EQ(Passes::GetNextGenDebugSplitPosition(), 1.0f);

    Passes::SetNextGenDebugIsolatedInstance(7u);
    EXPECT_EQ(Passes::GetNextGenDebugIsolatedInstance(), 7u);
    Passes::SetNextGenDebugIsolatedInstance(0xFFFFFFFFu);
    EXPECT_EQ(Passes::GetNextGenDebugIsolatedInstance(), 0xFFFFFFFFu);

    Passes::SetNextGenDebugSplitPosition(prevSplit);
    Passes::SetNextGenDebugIsolatedInstance(prevInst);
}
