#include "Components/Rendering/PostProcessEffects/AmbientOcclusionEffect.h"
#include "Components/Rendering/PostProcessEffects/ScreenSpaceReflectionsEffect.h"
#include "Components/Rendering/PostProcessVolume.h"
#include "ECS/ECS.h"
#include "ECS/ECSTemplates.h"
#include "ECS/Entity.h"
#include "ECS/World.h"
#include "Engine/Rendering/Pipeline/Nodes/AONode.h"
#include "Engine/Rendering/Pipeline/Nodes/EngineNodeTypes.h"
#include "Engine/Rendering/Pipeline/Nodes/GaussianSplattingNode.h"
#include "Engine/Rendering/Pipeline/Nodes/LensDistortionNode.h"
#include "Engine/Rendering/Pipeline/Nodes/ParticleMediaNode.h"
#include "Engine/Rendering/Pipeline/Nodes/ScreenSpaceReflectionsNode.h"
#include "Engine/Rendering/Pipeline/Nodes/WorldSpaceUINode.h"
#include "Engine/Rendering/Pipeline/RenderPipelineNodes.h"
#include "Engine/Rendering/PostProcessEffectRegistry.h"
#include "Engine/Rendering/PostProcessSettings.h"
#include "Engine/Rendering/PostProcessVolumeExtract.h"
#include "Rendering/RayTracing/RTAOSettings.h"
#include "Rendering/RayTracing/RTReflectionsSettings.h"

#include <gtest/gtest.h>
#include <memory>

using namespace GameEngine;
using namespace GameEngine::Engine::Renderer;
using namespace GameEngine::Engine::Renderer::Pipeline;
using namespace GameEngine::Engine::Renderer::Pipeline::Nodes;

namespace
{

TEST(RenderGraphThreeppNodesTests, EngineNodeRegistryRegistersAndInitializesNewNodes)
{
    RenderPipelineNodeRegistry registry;
    RegisterEngineNodeTypes(registry);

    for (const char* typeName :
         {"AmbientOcclusion", "ScreenSpaceReflections", "LensDistortion", "GaussianSplatting", "ParticleMedia",
          "WorldSpaceUI"})
    {
        const RenderPipelineNodeTypeInfo* info = registry.Find(typeName);
        ASSERT_NE(info, nullptr) << typeName;
        std::unique_ptr<IRenderPipelineNode> node = info->factory();
        ASSERT_NE(node, nullptr) << typeName;
        EXPECT_STREQ(node->GetTypeName(), typeName);
        std::string err;
        EXPECT_TRUE(node->Initialize(std::string(typeName) + "_id", "{}", &err)) << err;
    }

    LensDistortionNode lens;
    std::string err;
    ASSERT_TRUE(lens.Initialize("Lens", R"({"enabled":true,"k1":-0.18,"k2":0.04})", &err)) << err;
    EXPECT_TRUE(lens.GetParams().Enabled);
    EXPECT_NEAR(lens.GetParams().K1, -0.18f, 1.0e-5f);
    EXPECT_NEAR(lens.GetParams().K2, 0.04f, 1.0e-5f);

    ParticleMediaNode media;
    ASSERT_TRUE(media.Initialize("Media", R"({"enabled":true,"extinction":2.5,"albedo":0.75,"steps":48})", &err))
        << err;
    EXPECT_TRUE(media.IsEnabled());
    EXPECT_NEAR(media.Grid().Params().ExtinctionCoeff, 2.5f, 1.0e-5f);
    EXPECT_EQ(media.Grid().Params().RaymarchSteps, 48u);

    GaussianSplattingNode splat;
    GaussianSplatting::SplatCloud cloud;
    cloud.Splats.resize(2);
    cloud.Splats[0].Position = Mathematics::Vector3{0.0f, 0.0f, 5.0f};
    cloud.Splats[0].Scale = Mathematics::Vector3{0.2f, 0.2f, 0.2f};
    cloud.Splats[1].Position = Mathematics::Vector3{0.0f, 0.0f, 2.0f};
    cloud.Splats[1].Scale = Mathematics::Vector3{0.2f, 0.2f, 0.2f};
    splat.SetCloud(std::move(cloud));
    EXPECT_EQ(splat.GetCloud().Size(), 2u);
}

TEST(RenderGraphThreeppNodesTests, PostProcessEffectsExtractRtModesAndFallbackCleanly)
{
    ECS::World world;
    Components::PostProcessVolume vol{};
    vol.IsGlobal = true;
    vol.Priority = 10;
    auto entity = world.Create<Components::PostProcessVolume,
                               Components::AmbientOcclusionEffect,
                               Components::ScreenSpaceReflectionsEffect>(
        vol,
        Components::AmbientOcclusionEffect{
            .Enabled = true,
            .Intensity = 1.4f,
            .Radius = 2.0f,
            .Thickness = 1.1f,
            .Mode = Components::AOMode::RayTraced,
            .RtSamplesPerPixel = 4u,
            .RtRayBias = 0.02f},
        Components::ScreenSpaceReflectionsEffect{
            .Enabled = true,
            .Intensity = 0.9f,
            .ReflectionMode = static_cast<uint32>(Rendering::ReflectionMode::Hybrid),
            .RtRoughnessCutoff = 0.35f,
            .RtMaxRayDistance = 80.0f,
            .RtRayBias = 0.015f});

    ASSERT_TRUE(entity.IsValid());
    const PostProcessExtractContext ctx = MakePostProcessExtractContext(world, nullptr);
    PostProcessExtractedVolume extracted{};
    const auto* aoDesc =
        Rendering::PostProcessEffectRegistry::Find(ECS::GetComponentTypeId<Components::AmbientOcclusionEffect>());
    const auto* ssrDesc =
        Rendering::PostProcessEffectRegistry::Find(ECS::GetComponentTypeId<Components::ScreenSpaceReflectionsEffect>());
    ASSERT_NE(aoDesc, nullptr);
    ASSERT_NE(ssrDesc, nullptr);
    ASSERT_NE(aoDesc->Extract, nullptr);
    ASSERT_NE(ssrDesc->Extract, nullptr);
    aoDesc->Extract(world, entity.GetHandle(), ctx, extracted);
    ssrDesc->Extract(world, entity.GetHandle(), ctx, extracted);
    const PostProcessSettings& resolved = extracted.Settings;

    EXPECT_EQ(resolved.AOMode, static_cast<int32>(Components::AOMode::RayTraced));
    EXPECT_EQ(resolved.AORtSamplesPerPixel, 4);
    EXPECT_NEAR(resolved.AORtRayBias, 0.02f, 1.0e-5f);
    EXPECT_EQ(resolved.ReflectionMode, static_cast<int32>(Rendering::ReflectionMode::Hybrid));
    EXPECT_NEAR(resolved.RtRoughnessCutoff, 0.35f, 1.0e-5f);
    EXPECT_NEAR(resolved.RtMaxRayDistance, 80.0f, 1.0e-5f);

    // Null / non-RT device falls back to GTAO and ScreenSpace.
    EXPECT_EQ(AONode::SelectMode(resolved, nullptr), Rendering::EffectiveAOMode::GTAO);
    EXPECT_EQ(ScreenSpaceReflectionsNode::SelectReflectionMode(resolved, nullptr),
              Rendering::ReflectionMode::ScreenSpace);
}

} // namespace
