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
#include "Engine/Rendering/Pipeline/Nodes/NeuralLookNode.h"
#include "Engine/Rendering/Pipeline/Nodes/ParticleMediaNode.h"
#include "Engine/Rendering/Pipeline/Nodes/ScreenSpaceReflectionsNode.h"
#include "Engine/Rendering/Pipeline/Nodes/WorldSpaceUINode.h"
#include "Engine/Rendering/Pipeline/RenderPipeline.h"
#include "Engine/Rendering/Pipeline/RenderPipelineNodes.h"
#include "Engine/Rendering/PostProcessEffectRegistry.h"
#include "Engine/Rendering/PostProcessSettings.h"
#include "Engine/Rendering/PostProcessVolumeExtract.h"
#include "Engine/Rendering/RenderServices.h"
#include "Rendering/Camera/CameraTypes.h"
#include "Rendering/RayTracing/RTAOSettings.h"
#include "Rendering/RayTracing/RTReflectionsSettings.h"
#include "Rendering/ShaderCache/ShaderPackageIO.h"

#include <gtest/gtest.h>
#include <array>
#include <memory>
#include <string_view>

using namespace GameEngine;
using namespace GameEngine::Engine::Renderer;
using namespace GameEngine::Engine::Renderer::Pipeline;
using namespace GameEngine::Engine::Renderer::Pipeline::Nodes;

namespace
{

class PipelineBufferTest : public ::testing::Test
{
  protected:
    void SetUp() override
    {
        Rendering::DeviceDesc desc{};
#if defined(__APPLE__)
        desc.preferredAPI = Rendering::GraphicsAPI::Metal;
#else
        desc.preferredAPI = Rendering::GraphicsAPI::Vulkan;
#endif
        desc.enableDebugLayer = false;
        desc.enableSwapchain = false;
        Device = Rendering::DeviceFactory::CreateDevice(desc);
        if (!Device || !Device->Initialize(desc))
            GTEST_SKIP() << "No headless rendering device";
        Services = std::make_unique<RenderServices>();
        ASSERT_TRUE(Services->Initialize(Device.get()));
    }

    void TearDown() override
    {
        if (Services)
        {
            Device->WaitForIdle();
            Services->Shutdown();
            Services.reset();
            Device->Shutdown();
        }
    }

    size_t CountBuffers(std::string_view prefix) const
    {
        size_t count = 0;
        Device->DebugEnumerateResources([&](const Rendering::DebugResourceInfo& resource)
        {
            if (resource.Type == Rendering::DebugResourceInfo::Kind::Buffer && resource.Name.starts_with(prefix))
                ++count;
        });
        return count;
    }

    static size_t CountPasses(const RenderGraph::RGFrame& frame, std::string_view name)
    {
        size_t count = 0;
        for (RenderGraph::RGPassId pass = 0; pass < frame.Graph().PassCount(); ++pass)
            if (frame.Graph().PassName(pass) == name)
                ++count;
        return count;
    }

    std::unique_ptr<Rendering::IDevice> Device;
    std::unique_ptr<RenderServices> Services;
    RenderPipelineNodeRegistry Registry;
};

TEST_F(PipelineBufferTest, NeuralWeightsDoNotAccumulateAcrossPipelineRebuilds)
{
    if (Rendering::ResolveShaderPkgPath("Shaders/neural_look.shaderpkg").empty())
        GTEST_SKIP() << "Neural Look shader package unavailable";
    Rendering::ViewDesc view{};
    view.worldId = 11;
    PostProcessSettings settings{};
    settings.NeuralLookIntensity = 1.0f;
    Services->SetWorldPostProcessSettings(view.worldId, settings);
    const size_t initial = CountBuffers("NeuralLook.Weights");
    for (uint64_t cycle = 1; cycle <= 3; ++cycle)
    {
        {
            RenderGraph::RGResourcePool persistent(Device.get());
            RenderGraph::RGTransientPool transient(Device.get());
            RenderGraph::RGUploadRing uploads(Device.get(), 2, 65536);
            RenderGraph::RGFrame frame(Device.get(), &persistent, &transient, &uploads);
            RenderPipelineInstance pipeline(*Services, Registry);
            NeuralLookNode node;
            ASSERT_TRUE(node.Initialize("look", "{}", nullptr));
            frame.BeginFrame(1);
            node.Declare(pipeline, {*Services, frame, {}});
            EXPECT_EQ(CountBuffers("NeuralLook.Weights"), initial);
            frame.BeginFrame(2);
            node.Declare(pipeline, {*Services, frame, {&view, 1}});
            EXPECT_EQ(CountBuffers("NeuralLook.Weights"), initial + 1);
            ASSERT_TRUE(Device->BeginFrame());
            frame.BeginFrame(3);
            node.Declare(pipeline, {*Services, frame, {&view, 1}});
            EXPECT_EQ(CountPasses(frame, "NeuralLook.UploadWeights"), 1u);
            frame.Execute();
            Device->FinalizeFrame();
            Device->WaitForIdle();
            ASSERT_TRUE(node.Initialize("look", "{}", nullptr));
            frame.BeginFrame(4);
            node.Declare(pipeline, {*Services, frame, {&view, 1}});
            EXPECT_EQ(CountPasses(frame, "NeuralLook.UploadWeights"), 0u);
            EXPECT_EQ(CountBuffers("NeuralLook.Weights"), initial + 1);
        }
        EXPECT_EQ(CountBuffers("NeuralLook.Weights"), initial);
    }
}

TEST_F(PipelineBufferTest, SplatUploadRetriesAnAbandonedFrameAndReusesSubmittedData)
{
    if (Rendering::ResolveShaderPkgPath("Shaders/splat_project.shaderpkg").empty())
        GTEST_SKIP() << "Gaussian splat shader packages unavailable";
    RenderGraph::RGResourcePool persistent(Device.get());
    RenderGraph::RGTransientPool transient(Device.get());
    RenderGraph::RGUploadRing uploads(Device.get(), 2, 65536);
    RenderGraph::RGFrame frame(Device.get(), &persistent, &transient, &uploads);
    RenderPipelineInstance pipeline(*Services, Registry);
    GaussianSplattingNode node;
    ASSERT_TRUE(node.Initialize("splat", "{}", nullptr));
    GaussianSplatting::SplatCloud cloud;
    cloud.Splats.resize(2);
    cloud.ShDegree = 1;
    node.SetCloud(std::move(cloud));
    auto declaresUpload = [&](uint64_t index)
    {
        frame.BeginFrame(index);
        node.Declare(pipeline, {*Services, frame, {}});
        return CountPasses(frame, "GaussianSplat.UploadLocal") == 1;
    };
    ASSERT_TRUE(declaresUpload(1));
    ASSERT_TRUE(node.HasGpuPipelines());
    ASSERT_TRUE(Device->BeginFrame());
    EXPECT_TRUE(declaresUpload(2));
    frame.Execute();
    Device->FinalizeFrame();
    Device->WaitForIdle();
    EXPECT_FALSE(declaresUpload(3));
    auto replacement = node.GetCloud();
    replacement.Splats.front().Opacity = 0.25f;
    node.SetCloud(replacement);
    EXPECT_TRUE(declaresUpload(4));
    replacement.Splats.resize(16);
    node.SetCloud(std::move(replacement));
    ASSERT_TRUE(Device->BeginFrame());
    EXPECT_TRUE(declaresUpload(5));
    frame.Execute();
    Device->FinalizeFrame();
    Device->WaitForIdle();
    EXPECT_FALSE(declaresUpload(6));
    persistent.TickPoolElements(100, 1, 2);
    EXPECT_TRUE(declaresUpload(101));
}

TEST_F(PipelineBufferTest, WorldUploadsAreSharedAcrossViewsAndIsolatedAcrossWorlds)
{
    if (Rendering::ResolveShaderPkgPath("Shaders/splat_project.shaderpkg").empty() ||
        Rendering::ResolveShaderPkgPath("Shaders/splat_gen_storm_meadow.shaderpkg").empty())
        GTEST_SKIP() << "Gaussian splat shader packages unavailable";
    RenderGraph::RGResourcePool persistent(Device.get());
    RenderGraph::RGTransientPool transient(Device.get());
    RenderGraph::RGUploadRing uploads(Device.get(), 2, 65536);
    RenderGraph::RGFrame frame(Device.get(), &persistent, &transient, &uploads);
    RenderPipelineInstance pipeline(*Services, Registry);
    GaussianSplattingNode node;
    ASSERT_TRUE(node.Initialize("splat", "{}", nullptr));
    std::array<Rendering::ViewDesc, 3> views{};
    views[0].worldId = views[1].worldId = 11;
    views[2].worldId = 12;

    auto data = std::make_shared<GaussianSplatting::SplatCloud>();
    data->Splats.resize(4);
    GaussianSplatSubmission asset{};
    asset.EntityKey = 1;
    asset.Cloud = data;
    Services->SubmitGaussianSplats(11, asset);
    Services->SubmitGaussianSplats(12, asset);
    GaussianSplatSubmission generator{};
    generator.EntityKey = 2;
    generator.Procedural = true;
    generator.ProceduralGeneratorShader = "Shaders/splat_gen_storm_meadow.shaderpkg";
    generator.ProceduralSplatCount = 256;
    Services->SubmitGaussianSplats(11, generator);
    generator.ProceduralGeneratorShader = "Shaders/missing_generator.shaderpkg";
    Services->SubmitGaussianSplats(12, generator);
    const size_t initial = CountBuffers("GaussianSplat.Proc.");
    for (uint64_t index = 1; index <= 2; ++index)
    {
        if (index == 2)
        {
            ASSERT_TRUE(Device->BeginFrame());
        }
        frame.BeginFrame(index);
        node.Declare(pipeline, {*Services, frame, views});
        EXPECT_EQ(CountPasses(frame, "GaussianSplat.UploadAsset"), 2u);
        EXPECT_EQ(CountPasses(frame, "GaussianSplat.GenerateProcedural"), 1u);
        EXPECT_EQ(CountPasses(frame, "GaussianSplat.ZeroDummy"), 1u);
        EXPECT_EQ(CountBuffers("GaussianSplat.Proc."), initial + 2);
    }
    frame.Execute();
    Device->FinalizeFrame();
    Device->WaitForIdle();
    frame.BeginFrame(3);
    node.Declare(pipeline, {*Services, frame, views});
    EXPECT_EQ(CountPasses(frame, "GaussianSplat.UploadAsset"), 0u);
    EXPECT_EQ(CountPasses(frame, "GaussianSplat.GenerateProcedural"), 0u);
    EXPECT_EQ(CountPasses(frame, "GaussianSplat.ZeroDummy"), 0u);
}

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
