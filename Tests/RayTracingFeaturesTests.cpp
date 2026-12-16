#include "Components/Rendering/PostProcessEffects/AmbientOcclusionEffect.h"
#include "Engine/Rendering/SceneAccelerationStructureService.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/Pipeline/PipelineTypes.h"
#include "Rendering/RayTracing/RTAOSettings.h"
#include "Rendering/RayTracing/RTReflectionsSettings.h"

#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <gtest/gtest.h>
#include <memory>
#include <vector>

using namespace GameEngine;

namespace
{

TEST(RayTracingFeaturesTests, RtaoAndReflectionsFallbackSafelyOnNonRtDevices)
{
    EXPECT_EQ(Rendering::ResolveEffectiveAOMode(
                  static_cast<uint32>(Components::AOMode::RayTraced), false),
              Rendering::EffectiveAOMode::GTAO);
    EXPECT_EQ(Rendering::ResolveEffectiveAOMode(
                  static_cast<uint32>(Components::AOMode::RayTraced), true),
              Rendering::EffectiveAOMode::RayTraced);
    EXPECT_EQ(Rendering::ResolveEffectiveAOMode(
                  static_cast<uint32>(Components::AOMode::GTAO), true),
              Rendering::EffectiveAOMode::GTAO);

    EXPECT_EQ(Rendering::ResolveEffectiveReflectionMode(Rendering::ReflectionMode::RayTraced, false),
              Rendering::ReflectionMode::ScreenSpace);
    EXPECT_EQ(Rendering::ResolveEffectiveReflectionMode(Rendering::ReflectionMode::Hybrid, false),
              Rendering::ReflectionMode::ScreenSpace);
    EXPECT_EQ(Rendering::ResolveEffectiveReflectionMode(Rendering::ReflectionMode::RayTraced, true),
              Rendering::ReflectionMode::RayTraced);
    EXPECT_EQ(Rendering::ResolveEffectiveReflectionMode(Rendering::ReflectionMode::Hybrid, true),
              Rendering::ReflectionMode::Hybrid);

    Components::AmbientOcclusionEffect ao{};
    EXPECT_EQ(ao.Mode, Components::AOMode::GTAO);
    EXPECT_EQ(ao.RtSamplesPerPixel, 2u);
    EXPECT_NEAR(ao.RtRayBias, 0.01f, 1.0e-5f);
}

TEST(RayTracingFeaturesTests, CosineHemisphereSamplingAndVisibilityIntegration)
{
    const Mathematics::Vector3 normal = Mathematics::Vector3{0.2f, 1.0f, -0.3f}.Normalize();
    const std::vector<Mathematics::Vector3> dirs =
        Rendering::GenerateCosineHemisphereSamples(normal, 32u, 42u);
    ASSERT_EQ(dirs.size(), 32u);
    for (const Mathematics::Vector3& d : dirs)
    {
        EXPECT_NEAR(d.Length(), 1.0f, 1.0e-4f);
        EXPECT_GT(Mathematics::Vector3::Dot(d, normal), 0.0f);
    }

    const float32 allMiss[] = {-1.0f, -1.0f, -1.0f, -1.0f};
    EXPECT_NEAR(Rendering::ComputeRTAOVisibility(allMiss, 2.0f, 1.0f), 1.0f, 1.0e-5f);

    const float32 nearHits[] = {0.1f, 0.2f, -1.0f, 0.3f};
    const float32 vis = Rendering::ComputeRTAOVisibility(nearHits, 2.0f, 1.0f);
    EXPECT_GT(vis, 0.0f);
    EXPECT_LT(vis, 0.5f);
}

TEST(RayTracingFeaturesTests, GgxVndfReflectionDirAndRoughnessCutoff)
{
    Rendering::RTReflectionsConfig cfg{};
    cfg.RoughnessCutoff = 0.45f;
    EXPECT_TRUE(Rendering::ShouldTraceReflectionRay(0.15f, cfg));
    EXPECT_FALSE(Rendering::ShouldTraceReflectionRay(0.75f, cfg));

    const Mathematics::Vector3 N = Mathematics::Vector3{0.0f, 1.0f, 0.0f};
    const Mathematics::Vector3 V = Mathematics::Vector3{0.0f, 0.6f, -0.8f}.Normalize();
    for (float32 rough : {0.02f, 0.15f, 0.4f, 0.8f})
    {
        for (int s = 0; s < 16; ++s)
        {
            const float32 u1 = (static_cast<float32>(s) + 0.5f) / 16.0f;
            const float32 u2 = std::fmod(u1 * 0.6180339887f + 0.23f, 1.0f);
            const Mathematics::Vector3 L = Rendering::SampleGGXVndfReflectionDir(V, N, rough, u1, u2);
            EXPECT_NEAR(L.Length(), 1.0f, 1.0e-4f);
            EXPECT_GT(Mathematics::Vector3::Dot(L, N), 0.0f);
        }
    }
}

TEST(RayTracingFeaturesTests, DynamicBlasRefitTrackingWorksWithNullBackend)
{
    Engine::Renderer::SceneAccelerationStructureService svc(nullptr, nullptr, nullptr);
    svc.BeginFrame(); // Safe no-op with null backend

    svc.RegisterDynamicBlasSource(12u, 1024u, 3072u);
    svc.RegisterDynamicBlasSource(42u, 512u, 1536u);
    EXPECT_EQ(svc.GetDynamicBlasSourceCount(), 2u);

    const std::vector<uint32_t> initial = svc.CollectPendingDynamicRefits();
    EXPECT_EQ(initial.size(), 2u);
    EXPECT_TRUE(svc.CollectPendingDynamicRefits().empty());

    svc.MarkDynamicBlasDirty(42u);
    const std::vector<uint32_t> dirty = svc.CollectPendingDynamicRefits();
    ASSERT_EQ(dirty.size(), 1u);
    EXPECT_EQ(dirty[0], 42u);

    svc.UnregisterDynamicBlasSource(12u);
    EXPECT_EQ(svc.GetDynamicBlasSourceCount(), 1u);
}

TEST(RayTracingFeaturesTests, RtShadersExistOnDisk)
{
    const std::filesystem::path shaderRoot =
        std::filesystem::path(GE_REPO_SOURCE_DIR) / "Engine" / "Modules" / "Rendering" / "Shaders";
    EXPECT_TRUE(std::filesystem::exists(shaderRoot / "Includes" / "rt_hit_shade_common.glsl"));
    EXPECT_TRUE(std::filesystem::exists(shaderRoot / "AmbientOcclusion" / "rtao_trace.comp"));
    EXPECT_TRUE(std::filesystem::exists(shaderRoot / "ScreenSpaceReflections" / "rt_reflections_trace.comp"));
}

std::vector<uint8_t> ReadBinaryFile(const std::filesystem::path& path)
{
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in.is_open())
        return {};
    const std::streamsize size = in.tellg();
    if (size <= 0)
        return {};
    in.seekg(0, std::ios::beg);
    std::vector<uint8_t> bytes(static_cast<size_t>(size));
    if (!in.read(reinterpret_cast<char*>(bytes.data()), size))
        return {};
    return bytes;
}

Rendering::DescriptorBinding MakeBinding(uint32_t slot, Rendering::DescriptorType type, const char* name)
{
    Rendering::DescriptorBinding b{};
    b.binding = slot;
    b.type = type;
    b.count = 1;
    b.shaderStages = Rendering::kShaderStageCompute;
    b.debugName = name;
    return b;
}

TEST(RayTracingFeaturesTests, RtaoAndRtReflectionsPipelinesCompileOnRayQueryDevice)
{
    Rendering::DeviceDesc desc{};
    desc.preferredAPI = Rendering::GraphicsAPI::Vulkan;
    desc.enableSwapchain = false;
    desc.enableDebugLayer = true;
    desc.applicationName = "RayTracingFeaturesTests";

    std::unique_ptr<Rendering::IDevice> device = Rendering::DeviceFactory::CreateDevice(desc);
    if (!device || !device->Initialize(desc) || !device->GetCapabilities().supportsRayQuery)
        GTEST_SKIP() << "No hardware ray-query Vulkan device available";

    const std::filesystem::path shaderDir(GE_BUILD_SHADER_DIR);
    const std::vector<uint8_t> rtaoSpv = ReadBinaryFile(shaderDir / "rtao_trace.comp.spv");
    const std::vector<uint8_t> rtReflSpv = ReadBinaryFile(shaderDir / "rt_reflections_trace.comp.spv");
    ASSERT_GE(rtaoSpv.size(), 4u);
    ASSERT_GE(rtReflSpv.size(), 4u);

    uint32_t rtaoMagic = 0;
    uint32_t reflMagic = 0;
    std::memcpy(&rtaoMagic, rtaoSpv.data(), sizeof(uint32_t));
    std::memcpy(&reflMagic, rtReflSpv.data(), sizeof(uint32_t));
    EXPECT_EQ(rtaoMagic, 0x07230203u);
    EXPECT_EQ(reflMagic, 0x07230203u);

    {
        Rendering::DescriptorSetLayoutDesc set0{};
        set0.debugName = "RTAO.Set0";
        set0.bindings = {
            MakeBinding(0u, Rendering::DescriptorType::AccelerationStructure, "uTlas"),
            MakeBinding(1u, Rendering::DescriptorType::CombinedImageSampler, "uDepth"),
            MakeBinding(2u, Rendering::DescriptorType::CombinedImageSampler, "uNormalGuide"),
            MakeBinding(3u, Rendering::DescriptorType::StorageImage, "uAOOut"),
        };

        Rendering::ComputePipelineDesc cd{};
        cd.ComputeShader = std::make_shared<const std::vector<uint8_t>>(rtaoSpv);
        cd.DescriptorSetLayouts.push_back(device->InternDescriptorSetLayout(set0));
        cd.PushConstants.Size = 96u;
        cd.PushConstants.StageMask = Rendering::kShaderStageCompute;
        cd.DebugName = "RTAO.Trace";

        const Rendering::ComputePipelineId pipeId = device->InternComputePipeline(cd);
        ASSERT_TRUE(pipeId.IsValid());
        const Rendering::PipelineHandle handle = device->GetOrCreateComputePipeline(pipeId);
        EXPECT_TRUE(handle.IsValid());
    }

    {
        Rendering::DescriptorSetLayoutDesc set0{};
        set0.debugName = "RTReflections.Set0";
        auto makeStorage = [&](uint32_t slot, const char* name)
        {
            return MakeBinding(slot, Rendering::DescriptorType::StorageBuffer, name);
        };
        set0.bindings = {
            MakeBinding(0u, Rendering::DescriptorType::AccelerationStructure, "uTlas"),
            MakeBinding(1u, Rendering::DescriptorType::CombinedImageSampler, "uDepth"),
            MakeBinding(2u, Rendering::DescriptorType::CombinedImageSampler, "uNormalRoughness"),
            MakeBinding(3u, Rendering::DescriptorType::CombinedImageSampler, "uEnvFallback"),
            MakeBinding(4u, Rendering::DescriptorType::StorageImage, "uRadianceOut"),
            MakeBinding(5u, Rendering::DescriptorType::StorageImage, "uHitDataOut"),
            makeStorage(6u, "RtMaterialTable"),
        };

        Rendering::ComputePipelineDesc cd{};
        cd.ComputeShader = std::make_shared<const std::vector<uint8_t>>(rtReflSpv);
        cd.DescriptorSetLayouts.push_back(device->InternDescriptorSetLayout(set0));
        cd.PushConstants.Size = 116u;
        cd.PushConstants.StageMask = Rendering::kShaderStageCompute;
        cd.DebugName = "RTReflections.Trace";

        const Rendering::ComputePipelineId pipeId = device->InternComputePipeline(cd);
        ASSERT_TRUE(pipeId.IsValid());
        const Rendering::PipelineHandle handle = device->GetOrCreateComputePipeline(pipeId);
        EXPECT_TRUE(handle.IsValid());
    }

    const Rendering::ValidationStats val = device->GetValidationStats();
    EXPECT_EQ(val.ErrorCount, 0u);
    device->Shutdown();
}

} // namespace
