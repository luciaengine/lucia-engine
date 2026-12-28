#include "Components/Rendering/PostProcessEffects/AmbientOcclusionEffect.h"
#include "Engine/Rendering/PathTracingRtPipeline.h"
#include "Engine/Rendering/SceneAccelerationStructureService.h"
#include "Rendering/Core/AccelerationStructure.h"
#include "Rendering/Core/CommandList.h"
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
            MakeBinding(3u, Rendering::DescriptorType::CombinedImageSampler, "uSceneColor"),
            MakeBinding(4u, Rendering::DescriptorType::StorageImage, "uRadianceOut"),
            MakeBinding(5u, Rendering::DescriptorType::StorageImage, "uHitDataOut"),
            makeStorage(6u, "RtMaterialTable"),
            MakeBinding(7u, Rendering::DescriptorType::UniformBuffer, "ViewParams"),
            makeStorage(8u, "uExposure"),
            MakeBinding(9u, Rendering::DescriptorType::CombinedImageSampler, "uBlueNoise"),
            MakeBinding(10u, Rendering::DescriptorType::CombinedImageSampler, "uSpecularRadiance"),
        };

        Rendering::ComputePipelineDesc cd{};
        cd.ComputeShader = std::make_shared<const std::vector<uint8_t>>(rtReflSpv);
        cd.DescriptorSetLayouts.push_back(device->InternDescriptorSetLayout(set0));
        cd.PushConstants.Size = 64u;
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

TEST(RayTracingFeaturesTests, StaticBlasCompactionReducesMemoryOnRayQueryDevice)
{
    Rendering::DeviceDesc desc{};
    desc.preferredAPI = Rendering::GraphicsAPI::Vulkan;
    desc.enableSwapchain = false;
    desc.enableDebugLayer = true;
    desc.applicationName = "RayTracingFeaturesTests.Compaction";

    std::unique_ptr<Rendering::IDevice> device = Rendering::DeviceFactory::CreateDevice(desc);
    if (!device || !device->Initialize(desc) || !device->GetCapabilities().supportsRayQuery)
        GTEST_SKIP() << "No hardware ray-query Vulkan device available";

    auto* backend = device->GetAccelerationStructureBackend();
    if (!backend)
        GTEST_SKIP() << "Acceleration structure backend unavailable after Initialize";

    constexpr uint32_t kGrid = 12u; // 12x12 quads = 288 triangles
    std::vector<Mathematics::Vector3> verts;
    verts.reserve((kGrid + 1u) * (kGrid + 1u));
    for (uint32_t z = 0u; z <= kGrid; ++z)
    {
        for (uint32_t x = 0u; x <= kGrid; ++x)
        {
            verts.emplace_back(static_cast<float>(x) * 0.5f,
                               std::sin(static_cast<float>(x + z) * 0.4f) * 0.25f,
                               static_cast<float>(z) * 0.5f);
        }
    }
    std::vector<uint16_t> indices;
    indices.reserve(kGrid * kGrid * 6u);
    for (uint32_t z = 0u; z < kGrid; ++z)
    {
        for (uint32_t x = 0u; x < kGrid; ++x)
        {
            const uint16_t i0 = static_cast<uint16_t>(z * (kGrid + 1u) + x);
            const uint16_t i1 = static_cast<uint16_t>(i0 + 1u);
            const uint16_t i2 = static_cast<uint16_t>(i0 + (kGrid + 1u));
            const uint16_t i3 = static_cast<uint16_t>(i2 + 1u);
            indices.push_back(i0);
            indices.push_back(i1);
            indices.push_back(i2);
            indices.push_back(i1);
            indices.push_back(i3);
            indices.push_back(i2);
        }
    }

    const uint32_t buildInput = static_cast<uint32_t>(Rendering::BufferUsage::AccelerationStructureBuildInput |
                                                      Rendering::BufferUsage::ShaderDeviceAddress |
                                                      Rendering::BufferUsage::Storage);
    const Rendering::BufferHandle vbUp =
        device->CreateUploadBuffer(verts.size() * sizeof(Mathematics::Vector3), "Compaction.VBUp");
    const Rendering::BufferHandle ibUp =
        device->CreateUploadBuffer(indices.size() * sizeof(uint16_t), "Compaction.IBUp");
    Rendering::BufferDesc vbDesc{};
    vbDesc.size = verts.size() * sizeof(Mathematics::Vector3);
    vbDesc.usage = buildInput | static_cast<uint32_t>(Rendering::BufferUsage::TransferDst);
    vbDesc.memoryUsage = Rendering::BufferMemoryUsage::DeviceLocal;
    vbDesc.debugName = "Compaction.VB";
    Rendering::BufferDesc ibDesc{};
    ibDesc.size = indices.size() * sizeof(uint16_t);
    ibDesc.usage = buildInput | static_cast<uint32_t>(Rendering::BufferUsage::TransferDst);
    ibDesc.memoryUsage = Rendering::BufferMemoryUsage::DeviceLocal;
    ibDesc.debugName = "Compaction.IB";
    const Rendering::BufferHandle vbDev = device->CreateBuffer(vbDesc);
    const Rendering::BufferHandle ibDev = device->CreateBuffer(ibDesc);
    ASSERT_TRUE(vbUp.IsValid() && ibUp.IsValid() && vbDev.IsValid() && ibDev.IsValid());
    device->UpdateBuffer(vbUp, 0u, vbDesc.size, verts.data());
    device->UpdateBuffer(ibUp, 0u, ibDesc.size, indices.data());

    {
        auto cl = device->CreateCommandList(Rendering::IDevice::QueueType::Graphics);
        cl->Begin();
        cl->CopyBuffer(vbUp, vbDev, vbDesc.size, 0u, 0u);
        cl->CopyBuffer(ibUp, ibDev, ibDesc.size, 0u, 0u);
        cl->End();
        std::vector<Rendering::CommandList*> lists{cl.get()};
        device->ExecuteCommandLists(lists);
        device->WaitForIdle();
    }
    device->DestroyBuffer(vbUp);
    device->DestroyBuffer(ibUp);

    Rendering::BlasTriangleGeometry geom{};
    geom.VertexAddress = device->GetBufferDeviceAddress(vbDev);
    geom.VertexStrideBytes = sizeof(Mathematics::Vector3);
    geom.MaxVertex = static_cast<uint32_t>(verts.size() - 1u);
    geom.IndexAddress = device->GetBufferDeviceAddress(ibDev);
    geom.IndexCount = static_cast<uint32_t>(indices.size());
    geom.IndexKind = Rendering::IndexType::Uint16;
    geom.AllowUpdate = false;
    geom.AllowCompaction = true;

    const Rendering::AccelerationStructureHandle blas = backend->CreateBlas(geom);
    ASSERT_TRUE(blas.IsValid());
    ASSERT_TRUE(backend->ReserveBlasScratch(blas));
    const uint64_t initialBytes = backend->GetTotalBlasMemoryBytes();
    EXPECT_GT(initialBytes, 0u);

    {
        auto cl = device->CreateCommandList(Rendering::IDevice::QueueType::Graphics);
        cl->Begin();
        backend->RecordPreBuildBarrier(*cl);
        backend->RecordBlasBuild(*cl, blas, geom);
        cl->End();
        std::vector<Rendering::CommandList*> lists{cl.get()};
        device->ExecuteCommandLists(lists);
        device->WaitForIdle();
    }

    std::vector<Rendering::BlasCompactionOp> ops;
    backend->PreparePendingCompactions(ops);
    ASSERT_FALSE(ops.empty());

    {
        auto cl = device->CreateCommandList(Rendering::IDevice::QueueType::Graphics);
        cl->Begin();
        backend->RecordBlasCompactions(*cl, ops);
        cl->End();
        std::vector<Rendering::CommandList*> lists{cl.get()};
        device->ExecuteCommandLists(lists);
        device->WaitForIdle();
    }
    for (int f = 0; f < 4; ++f)
        backend->CollectGarbage();

    EXPECT_GE(backend->GetCompactedBlasCount(), 1u);
    EXPECT_LE(backend->GetTotalBlasMemoryBytes(), initialBytes);
    EXPECT_NE(backend->GetBlasDeviceAddress(blas), 0u);
    EXPECT_EQ(device->GetValidationStats().ErrorCount, 0u);

    backend->DestroyBlas(blas);
    for (int f = 0; f < 4; ++f)
        backend->CollectGarbage();
    device->DestroyBuffer(vbDev);
    device->DestroyBuffer(ibDev);
    device->Shutdown();
}

TEST(RayTracingFeaturesTests, PathTracingRtPipelinePolicyAndShaders)
{
    using Engine::Renderer::PathTracingRtPipelineMode;
    using Engine::Renderer::ResolvePathTracingRtPipelinePolicy;

    Rendering::RayTracingPipelineCapabilities caps{};
    EXPECT_EQ(ResolvePathTracingRtPipelinePolicy(caps, nullptr), PathTracingRtPipelineMode::Disabled);
    EXPECT_EQ(ResolvePathTracingRtPipelinePolicy(caps, "1"), PathTracingRtPipelineMode::Disabled);

    caps.SupportsRayTracingPipeline = true;
    EXPECT_EQ(ResolvePathTracingRtPipelinePolicy(caps, nullptr), PathTracingRtPipelineMode::Disabled);
    EXPECT_EQ(ResolvePathTracingRtPipelinePolicy(caps, "auto"), PathTracingRtPipelineMode::Disabled);
    EXPECT_EQ(ResolvePathTracingRtPipelinePolicy(caps, "1"), PathTracingRtPipelineMode::RtPipeline);
    EXPECT_EQ(ResolvePathTracingRtPipelinePolicy(caps, "true"), PathTracingRtPipelineMode::RtPipeline);
    EXPECT_EQ(ResolvePathTracingRtPipelinePolicy(caps, "0"), PathTracingRtPipelineMode::Disabled);

    caps.SupportsShaderExecutionReordering = true;
    EXPECT_EQ(ResolvePathTracingRtPipelinePolicy(caps, nullptr), PathTracingRtPipelineMode::RtPipelineSer);
    EXPECT_EQ(ResolvePathTracingRtPipelinePolicy(caps, "auto"), PathTracingRtPipelineMode::RtPipelineSer);
    EXPECT_EQ(ResolvePathTracingRtPipelinePolicy(caps, "1"), PathTracingRtPipelineMode::RtPipelineSer);
    EXPECT_EQ(ResolvePathTracingRtPipelinePolicy(caps, "0"), PathTracingRtPipelineMode::Disabled);
    EXPECT_EQ(ResolvePathTracingRtPipelinePolicy(caps, "off"), PathTracingRtPipelineMode::Disabled);

    const std::filesystem::path shaderDir(GE_BUILD_SHADER_DIR);
    for (const char* name : {
             "path_trace_rt.rgen.spv",
             "path_trace_rt_ser.rgen.spv",
             "path_trace_rt.rchit.spv",
             "path_trace_rt.rahit.spv",
             "path_trace_rt.rmiss.spv",
             "path_trace_rt_shadow.rmiss.spv",
         })
    {
        const std::vector<uint8_t> spv = ReadBinaryFile(shaderDir / name);
        ASSERT_GE(spv.size(), 4u) << "Missing compiled RT shader: " << name;
        uint32_t magic = 0u;
        std::memcpy(&magic, spv.data(), sizeof(uint32_t));
        EXPECT_EQ(magic, 0x07230203u) << "Invalid SPIR-V magic in: " << name;
    }
}

} // namespace
