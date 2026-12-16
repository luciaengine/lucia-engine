#include "Mathematics/Interpolation.h"
#include "Mathematics/Matrix4x4.h"
#include "Mathematics/MatrixOps.h"
#include "Mathematics/Vector2.h"
#include "Mathematics/Vector3.h"
#include "Mathematics/Vector4.h"
#include "Rendering/Core/AccelerationStructure.h"
#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/PassPhase.h"
#include "Rendering/Core/Pipeline/PipelineTypes.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
#include "Rendering/Core/RenderGraph/RGResourcePool.h"
#include "Rendering/Core/RenderGraph/RGTransientPool.h"
#include "Rendering/Core/RenderGraph/RGUploadRing.h"

#include <glm/gtc/packing.hpp>
#include <gtest/gtest.h>

#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <vector>

using namespace GameEngine;
namespace RG = GameEngine::Rendering::RenderGraph;

namespace
{

void EnableHeadlessEnv()
{
#if defined(_WIN32)
    _putenv_s("GE_HEADLESS_TEST", "1");
#else
    setenv("GE_HEADLESS_TEST", "1", 1);
#endif
}

std::unique_ptr<Rendering::IDevice> CreateHeadlessVulkanDevice()
{
    EnableHeadlessEnv();
    Rendering::DeviceDesc desc{};
    desc.preferredAPI = Rendering::GraphicsAPI::Vulkan;
    desc.enableDynamicRendering = true;
    desc.enableSwapchain = false;
    desc.enableDebugLayer = true;
    desc.applicationName = "ThreeppGpuPixelTests";

    auto device = Rendering::DeviceFactory::CreateDevice(desc);
    if (!device || !device->Initialize(desc))
        return nullptr;
    return device;
}

std::vector<uint8_t> ReadSpirvFile(const char* filename)
{
    const std::filesystem::path path = std::filesystem::path(GE_BUILD_SHADER_DIR) / filename;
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

Rendering::DescriptorBinding MakeBinding(uint32_t slot,
                                         Rendering::DescriptorType type,
                                         uint32_t stages,
                                         const char* name,
                                         bool filterableFloat = false)
{
    Rendering::DescriptorBinding b{};
    b.binding = slot;
    b.type = type;
    b.count = 1u;
    b.shaderStages = stages;
    b.imageFilterableFloat = filterableFloat;
    b.debugName = name;
    return b;
}

struct FramePools
{
    RG::RGResourcePool Persistent;
    RG::RGTransientPool Transient;
    RG::RGUploadRing Ring;
    explicit FramePools(Rendering::IDevice* d) : Persistent(d), Transient(d), Ring(d, 2u, 256u * 1024u) {}
};

struct GaussianRawGPU
{
    Mathematics::Vector4 PosOpacity;
    Mathematics::Vector4 ScalePad;
    Mathematics::Vector4 RotQuat;
    Mathematics::Vector4 ShDcPad;
};
static_assert(sizeof(GaussianRawGPU) == 64u, "Must match GaussianRaw in splat_project.comp");

struct ProjectedSplatGPU
{
    Mathematics::Vector2 CenterPx;
    Mathematics::Vector2 ConicAB;
    Mathematics::Vector4 ColorOpacity;
    float ConicC = 0.0f;
    float RadiusPx = 0.0f;
    float ReverseZDepth = 0.0f;
    float Pad = 0.0f;
};
static_assert(sizeof(ProjectedSplatGPU) == 48u, "Must match ProjectedSplatGPU in splat_project.comp");

struct SplatProjectParamsUBO
{
    Mathematics::Matrix4x4 ViewMatrix;
    Mathematics::Matrix4x4 ProjMatrix;
    Mathematics::Vector2 ViewportSize;
    float NearZ = 0.1f;
    uint32_t SplatCount = 0u;
};
static_assert(sizeof(SplatProjectParamsUBO) == 144u, "Must match SplatProjectParams in splat_project.comp");

struct SplatRenderPC
{
    Mathematics::Vector2 ViewportSize;
};
static_assert(sizeof(SplatRenderPC) == 8u, "Must match SplatRenderPC in splat_render.vert");

struct LensDistortionPC
{
    float K1 = 0.0f;
    float K2 = 0.0f;
    float K3 = 0.0f;
    float P1 = 0.0f;
    float P2 = 0.0f;
    float PrincipalOffsetX = 0.0f;
    float PrincipalOffsetY = 0.0f;
    float AspectRatio = 1.0f;
    float TanHalfFovY = 0.57735027f;
    uint32_t Enabled = 1u;
};
static_assert(sizeof(LensDistortionPC) == 40u, "Must match LensDistortionPC in lens_distortion.frag");

struct ParticleMediaParamsUBO
{
    Mathematics::Matrix4x4 InvViewProj;
    Mathematics::Vector4 CameraPosMaxDist;
    Mathematics::Vector4 BoundsMinExt;
    Mathematics::Vector4 BoundsMaxScat;
    Mathematics::Vector4 DirToLightG;
    Mathematics::Vector4 LightColorSteps;
};
static_assert(sizeof(ParticleMediaParamsUBO) == 144u, "Must match ParticleMediaParams in particle_media_raymarch.frag");

struct RtaoPC
{
    Mathematics::Matrix4x4 InvViewProj;
    Mathematics::Vector4 CameraPosBias;
    float RadiusMeters = 2.0f;
    float Intensity = 1.5f;
    uint32_t SampleCount = 16u;
    uint32_t FrameIndex = 1u;
};
static_assert(sizeof(RtaoPC) == 96u, "Must match RtaoPC in rtao_trace.comp");

struct RtReflectPC
{
    Mathematics::Matrix4x4 InvViewProj;
    Mathematics::Vector4 CameraPosRoughCutoff;
    Mathematics::Vector4 SunDirMaxDist;
    Mathematics::Vector4 SunColorRayBias;
    uint32_t FrameIndex = 1u;
};
static_assert(sizeof(RtReflectPC) == 116u, "Must match RtReflectPC in rt_reflections_trace.comp");

Rendering::TextureHandle UploadTexture2D(Rendering::IDevice& device,
                                         uint32_t width,
                                         uint32_t height,
                                         Rendering::TextureFormat format,
                                         const void* pixels,
                                         size_t bytes,
                                         const char* debugName)
{
    Rendering::TextureDesc td{};
    td.width = width;
    td.height = height;
    td.depth = 1u;
    td.mipLevels = 1u;
    td.arrayLayers = 1u;
    td.sampleCount = 1u;
    td.format = static_cast<uint32_t>(format);
    td.usage = static_cast<uint32_t>(Rendering::TextureUsage::ShaderResource | Rendering::TextureUsage::TransferDst);
    td.debugName = debugName;
    const Rendering::TextureHandle tex = device.CreateTexture(td);
    const Rendering::BufferHandle upload = device.CreateUploadBuffer(bytes, debugName);
    if (!tex.IsValid() || !upload.IsValid())
        return {};
    device.UpdateBuffer(upload, 0u, bytes, pixels);
    auto cl = device.CreateCommandList(Rendering::IDevice::QueueType::Graphics);
    cl->Begin();
    const size_t rowPitch = bytes / height;
    cl->CopyBufferToTextureSubresource(upload, tex, 0u, 0u, width, height, 0u, rowPitch);
    cl->Barrier(Rendering::ResourceBarrier::CreateTextureBarrier(
        tex, Rendering::ResourceState::CopyDest, Rendering::ResourceState::ShaderResource));
    cl->End();
    std::vector<Rendering::CommandList*> lists{cl.get()};
    device.ExecuteCommandLists(lists);
    device.WaitForIdle();
    device.DestroyBuffer(upload);
    return tex;
}

float ComputeReverseZDepthAtViewZ(const Mathematics::Matrix4x4& proj, float viewZ)
{
    const Mathematics::Vector4 clip = proj.Transform(Mathematics::Vector4{0.0f, 0.0f, viewZ, 1.0f});
    return clip.z / clip.w;
}

Mathematics::Vector4 UnpackHalf4At(const uint64_t* packed, uint32_t width, uint32_t x, uint32_t y)
{
    const glm::vec4 v = glm::unpackHalf4x16(packed[static_cast<size_t>(y) * width + x]);
    return Mathematics::Vector4{v.x, v.y, v.z, v.w};
}

TEST(ThreeppGpuPixelTests, GaussianSplattingProjectsAndDrawsVisiblePixels)
{
    std::unique_ptr<Rendering::IDevice> device = CreateHeadlessVulkanDevice();
    if (!device)
        GTEST_SKIP() << "No Vulkan device available";

    const std::vector<uint8_t> compSpv = ReadSpirvFile("splat_project.comp.spv");
    const std::vector<uint8_t> vertSpv = ReadSpirvFile("splat_render.vert.spv");
    const std::vector<uint8_t> fragSpv = ReadSpirvFile("splat_render.frag.spv");
    ASSERT_FALSE(compSpv.empty());
    ASSERT_FALSE(vertSpv.empty());
    ASSERT_FALSE(fragSpv.empty());

    constexpr uint32_t kSize = 64u;
    const Rendering::BufferHandle readback =
        device->CreateReadbackBuffer(static_cast<size_t>(kSize) * kSize * sizeof(Mathematics::Vector4), "Splat.Read");
    ASSERT_TRUE(readback.IsValid());

    {
        FramePools pools(device.get());
        RG::RGFrame frame(device.get(), &pools.Persistent, &pools.Transient, &pools.Ring);
        frame.BeginFrame(0u);

        Rendering::DescriptorSetLayoutDesc projLayout{};
        projLayout.debugName = "SplatTest.Project.Set0";
        projLayout.bindings = {
            MakeBinding(0u, Rendering::DescriptorType::StorageBuffer, Rendering::kShaderStageCompute, "InGaussians"),
            MakeBinding(1u, Rendering::DescriptorType::StorageBuffer, Rendering::kShaderStageCompute, "OutProjected"),
            MakeBinding(2u, Rendering::DescriptorType::UniformBuffer, Rendering::kShaderStageCompute,
                        "SplatProjectParams"),
        };
        Rendering::ComputePipelineDesc cpd{};
        cpd.ComputeShader = std::make_shared<const std::vector<uint8_t>>(compSpv);
        cpd.DescriptorSetLayouts.push_back(device->InternDescriptorSetLayout(projLayout));
        cpd.DebugName = "SplatTest.Project";
        const Rendering::ComputePipelineId projPipeId = device->InternComputePipeline(std::move(cpd));

        Rendering::DescriptorSetLayoutDesc renderLayout{};
        renderLayout.debugName = "SplatTest.Render.Set0";
        renderLayout.bindings = {
            MakeBinding(0u, Rendering::DescriptorType::StorageBuffer, Rendering::kShaderStageVertex, "ProjectedSplats"),
            MakeBinding(1u, Rendering::DescriptorType::StorageBuffer, Rendering::kShaderStageVertex, "SortedIndices"),
        };
        Rendering::GraphicsPipelineDesc gpd{};
        gpd.Kind = Rendering::GraphicsPipelineKind::VertexFragment;
        gpd.VertexShader = std::make_shared<const std::vector<uint8_t>>(vertSpv);
        gpd.PixelShader = std::make_shared<const std::vector<uint8_t>>(fragSpv);
        gpd.DescriptorSetLayouts.push_back(device->InternDescriptorSetLayout(renderLayout));
        gpd.Topology = Rendering::PrimitiveTopology::TriangleStrip;
        gpd.Rasterization.cullMode = Rendering::CullModeFlagBits::None;
        gpd.DepthStencil.depthTestEnable = false;
        gpd.DepthStencil.depthWriteEnable = false;
        Rendering::ColorBlendAttachmentState blend{};
        blend.blendEnable = true;
        blend.srcColorBlendFactor = Rendering::BlendFactor::One;
        blend.dstColorBlendFactor = Rendering::BlendFactor::OneMinusSrcAlpha;
        blend.colorBlendOp = Rendering::BlendOp::Add;
        blend.srcAlphaBlendFactor = Rendering::BlendFactor::One;
        blend.dstAlphaBlendFactor = Rendering::BlendFactor::OneMinusSrcAlpha;
        blend.alphaBlendOp = Rendering::BlendOp::Add;
        gpd.ColorBlend.attachments = {blend};
        gpd.PushConstants.Size = sizeof(SplatRenderPC);
        gpd.PushConstants.StageMask = Rendering::kShaderStageVertex;
        gpd.DebugName = "SplatTest.Render";
        const Rendering::GraphicsPipelineId renderPipeId = device->InternGraphicsPipeline(std::move(gpd));

        const auto rawUpload = frame.AllocUpload(sizeof(GaussianRawGPU), 16u);
        const auto sortUpload = frame.AllocUpload(sizeof(uint32_t), 16u);
        ASSERT_TRUE(rawUpload.Valid());
        ASSERT_TRUE(sortUpload.Valid());

        auto* splat = static_cast<GaussianRawGPU*>(rawUpload.Ptr);
        splat->PosOpacity = Mathematics::Vector4{0.0f, 0.0f, 5.0f, 0.92f};
        splat->ScalePad = Mathematics::Vector4{0.45f, 0.45f, 0.45f, 0.0f};
        splat->RotQuat = Mathematics::Vector4{1.0f, 0.0f, 0.0f, 0.0f};
        // SH DC for pure red (rgb = 0.5 + shDc * 0.28209479 -> 1, 0, 0)
        splat->ShDcPad = Mathematics::Vector4{1.77245385f, -1.77245385f, -1.77245385f, 0.0f};
        *static_cast<uint32_t*>(sortUpload.Ptr) = 0u;

        auto makeStorageDesc = [](size_t size, size_t stride, uint32_t extra, const char* name)
        {
            Rendering::BufferDesc bd{};
            bd.size = size;
            bd.stride = stride;
            bd.usage = static_cast<uint32_t>(Rendering::BufferUsage::Storage) | extra;
            bd.memoryUsage = Rendering::BufferMemoryUsage::DeviceLocal;
            bd.debugName = name;
            return bd;
        };
        const auto rawBuf = frame.CreateBuffer(
            "Splat.Raw",
            makeStorageDesc(sizeof(GaussianRawGPU), sizeof(GaussianRawGPU),
                            static_cast<uint32_t>(Rendering::BufferUsage::TransferDst), "Splat.Raw"));
        const auto projBuf = frame.CreateBuffer(
            "Splat.Proj", makeStorageDesc(sizeof(ProjectedSplatGPU), sizeof(ProjectedSplatGPU), 0u, "Splat.Proj"));
        const auto sortBuf = frame.CreateBuffer(
            "Splat.Sort",
            makeStorageDesc(sizeof(uint32_t), sizeof(uint32_t),
                            static_cast<uint32_t>(Rendering::BufferUsage::TransferDst), "Splat.Sort"));

        Rendering::TextureDesc td{};
        td.width = kSize;
        td.height = kSize;
        td.depth = 1u;
        td.mipLevels = 1u;
        td.arrayLayers = 1u;
        td.sampleCount = 1u;
        td.format = static_cast<uint32_t>(Rendering::TextureFormat::R32G32B32A32_FLOAT);
        td.usage = static_cast<uint32_t>(Rendering::TextureUsage::RenderTarget |
                                         Rendering::TextureUsage::ShaderResource |
                                         Rendering::TextureUsage::TransferSrc);
        td.debugName = "Splat.Color";
        const RG::RGTexture target = frame.CreateTexture("Splat.Color", td);

        frame.AddPass(
            "Splat.Upload", Rendering::PassPhase::kDefault,
            [&](RG::RGPassBuilder& p)
            {
                p.Write(rawBuf, RG::RGBufferWrite::CopyDst);
                p.Write(sortBuf, RG::RGBufferWrite::CopyDst);
            },
            [rawUpload, sortUpload, rawBuf, sortBuf](RG::RGContext& ctx)
            {
                ctx.Cmd->CopyBuffer(rawUpload.Buffer, ctx.GetBuffer(rawBuf), sizeof(GaussianRawGPU), rawUpload.Offset, 0u);
                ctx.Cmd->CopyBuffer(sortUpload.Buffer, ctx.GetBuffer(sortBuf), sizeof(uint32_t), sortUpload.Offset, 0u);
            });

        const auto paramsUpload = frame.AllocUpload(sizeof(SplatProjectParamsUBO), 256u);
        ASSERT_TRUE(paramsUpload.Valid());
        auto* projPc = static_cast<SplatProjectParamsUBO*>(paramsUpload.Ptr);
        projPc->ViewMatrix = Mathematics::MakeLookAtLH(
            Mathematics::Vector3{0.0f, 0.0f, 0.0f}, Mathematics::Vector3{0.0f, 0.0f, 1.0f},
            Mathematics::Vector3{0.0f, 1.0f, 0.0f});
        projPc->ProjMatrix = Mathematics::Matrix4x4::PerspectiveReverseZ(1.04719755f, 1.0f, 0.1f, 100.0f);
        projPc->ViewportSize = Mathematics::Vector2{static_cast<float>(kSize), static_cast<float>(kSize)};
        projPc->NearZ = 0.1f;
        projPc->SplatCount = 1u;

        Rendering::DescriptorSetDesc projSetDesc{};
        projSetDesc.layout = projLayout;
        projSetDesc.transient = true;
        frame.AddComputePass(
            "Splat.Project", Rendering::PassPhase::kDefault,
            [&](RG::RGPassBuilder& p)
            {
                p.UsePipeline(projPipeId);
                p.Read(rawBuf, RG::RGBufferRead::Storage);
                p.Write(projBuf, RG::RGBufferWrite::Storage);
            },
            [rawBuf, projBuf, projPipeId, projSetDesc, paramsUpload](RG::RGContext& ctx)
            {
                auto* dev = ctx.GetDevice();
                const auto pipe = ctx.GetOrCreatePipelineVariant(projPipeId);
                ASSERT_TRUE(pipe.IsValid()) << "Splat.Project pipeline invalid";
                auto ds = dev->CreateDescriptorSet(projSetDesc);
                ASSERT_TRUE(ds.IsValid()) << "Splat.Project ds invalid";
                dev->UpdateStorageBufferBinding(ds, 0u, ctx.GetBuffer(rawBuf), 0u, sizeof(GaussianRawGPU));
                dev->UpdateStorageBufferBinding(ds, 1u, ctx.GetBuffer(projBuf), 0u, sizeof(ProjectedSplatGPU));
                dev->UpdateBufferBinding(ds, 2u, paramsUpload.Buffer, paramsUpload.Offset,
                                         sizeof(SplatProjectParamsUBO));
                ctx.Cmd->SetPipeline(pipe);
                ctx.Cmd->BindDescriptorSet(0u, ds, pipe);
                ctx.Cmd->Dispatch(1u, 1u, 1u);
            });

        Rendering::DescriptorSetDesc renderSetDesc{};
        renderSetDesc.layout = renderLayout;
        renderSetDesc.transient = true;
        const SplatRenderPC renderPc{Mathematics::Vector2{static_cast<float>(kSize), static_cast<float>(kSize)}};
        frame.AddPass(
            "Splat.Draw", Rendering::PassPhase::kDefault,
            [&](RG::RGPassBuilder& p)
            {
                p.UsePipeline(renderPipeId);
                p.Read(projBuf, RG::RGBufferRead::Storage);
                p.Read(sortBuf, RG::RGBufferRead::Storage);
                RG::RGAttachmentOps ops{};
                ops.Load = RG::RGLoadOp::Clear;
                ops.Store = RG::RGStoreOp::Store;
                ops.Clear = RG::RGClearValue{ColorLinear{0.0f, 0.0f, 0.0f, 0.0f}};
                p.AttachColor(0u, target, ops);
            },
            [projBuf, sortBuf, renderPipeId, renderSetDesc, renderPc](RG::RGContext& ctx)
            {
                auto* dev = ctx.GetDevice();
                const auto pipe = ctx.GetOrCreatePipelineVariant(renderPipeId);
                ASSERT_TRUE(pipe.IsValid()) << "Splat.Draw pipeline invalid";
                auto ds = dev->CreateDescriptorSet(renderSetDesc);
                ASSERT_TRUE(ds.IsValid()) << "Splat.Draw ds invalid";
                dev->UpdateStorageBufferBinding(ds, 0u, ctx.GetBuffer(projBuf), 0u, sizeof(ProjectedSplatGPU));
                dev->UpdateStorageBufferBinding(ds, 1u, ctx.GetBuffer(sortBuf), 0u, sizeof(uint32_t));
                ctx.Cmd->SetViewport(0.0f, 0.0f, static_cast<float>(kSize), static_cast<float>(kSize));
                ctx.Cmd->SetScissor(0, 0, kSize, kSize);
                ctx.Cmd->SetPipeline(pipe);
                ctx.Cmd->SetPushConstants(renderPc);
                ctx.Cmd->BindDescriptorSet(0u, ds, pipe);
                ctx.Cmd->Draw(4u, 1u, 0u, 0u);
            });

        frame.AddPass(
            "Splat.Readback", Rendering::PassPhase::kFinalize,
            [&](RG::RGPassBuilder& p)
            {
                p.Read(target, RG::RGTextureRead::CopySrc);
                p.PreventCulling();
            },
            [target, readback](RG::RGContext& ctx)
            { ctx.Cmd->CopyTextureSubresourceToBuffer(ctx.GetTexture(target), 0u, 0u, readback, kSize, kSize); });

        frame.Execute();
        device->WaitForIdle();

        const auto* pixels = static_cast<const Mathematics::Vector4*>(device->MapBuffer(readback));
        ASSERT_NE(pixels, nullptr);
        const Mathematics::Vector4 center = pixels[32u * kSize + 32u];
        const Mathematics::Vector4 corner = pixels[0u];
        EXPECT_GT(center.x, 0.5f);
        EXPECT_LT(center.y, 0.1f);
        EXPECT_LT(center.z, 0.1f);
        EXPECT_GT(center.w, 0.5f);
        EXPECT_LT(corner.x, 0.05f);
        EXPECT_LT(corner.w, 0.05f);
        device->UnmapBuffer(readback);
    }

    EXPECT_EQ(device->GetValidationStats().ErrorCount, 0u);
    device->DestroyBuffer(readback);
    device->Shutdown();
}

TEST(ThreeppGpuPixelTests, LensDistortionShiftsPixelsUnderBarrelDistortion)
{
    std::unique_ptr<Rendering::IDevice> device = CreateHeadlessVulkanDevice();
    if (!device)
        GTEST_SKIP() << "No Vulkan device available";

    const std::vector<uint8_t> vertSpv = ReadSpirvFile("fullscreen_noinput.vert.spv");
    const std::vector<uint8_t> fragSpv = ReadSpirvFile("lens_distortion.frag.spv");
    ASSERT_FALSE(vertSpv.empty());
    ASSERT_FALSE(fragSpv.empty());

    constexpr uint32_t kSize = 64u;
    std::vector<Mathematics::Vector4> uvGradient(static_cast<size_t>(kSize) * kSize);
    for (uint32_t y = 0u; y < kSize; ++y)
    {
        for (uint32_t x = 0u; x < kSize; ++x)
        {
            uvGradient[static_cast<size_t>(y) * kSize + x] = Mathematics::Vector4{
                (static_cast<float>(x) + 0.5f) / static_cast<float>(kSize),
                (static_cast<float>(y) + 0.5f) / static_cast<float>(kSize),
                0.0f,
                1.0f,
            };
        }
    }

    const Rendering::TextureHandle srcTex = UploadTexture2D(
        *device, kSize, kSize, Rendering::TextureFormat::R32G32B32A32_FLOAT, uvGradient.data(),
        uvGradient.size() * sizeof(Mathematics::Vector4), "Lens.Src");
    const Rendering::SamplerHandle linearClamp =
        device->CreateSampler(Rendering::SamplerDesc::MaterialLinearClamp("Lens.LinearClamp"));
    const Rendering::BufferHandle readback =
        device->CreateReadbackBuffer(uvGradient.size() * sizeof(Mathematics::Vector4), "Lens.Readback");
    ASSERT_TRUE(srcTex.IsValid());
    ASSERT_TRUE(linearClamp.IsValid());
    ASSERT_TRUE(readback.IsValid());

    {
        FramePools pools(device.get());
        RG::RGFrame frame(device.get(), &pools.Persistent, &pools.Transient, &pools.Ring);
        frame.BeginFrame(0u);

        Rendering::DescriptorSetLayoutDesc layout{};
        layout.debugName = "LensTest.Set0";
        layout.bindings = {
            MakeBinding(0u, Rendering::DescriptorType::CombinedImageSampler, Rendering::kShaderStageFragment,
                        "uSceneColor", true),
        };
        Rendering::GraphicsPipelineDesc gpd{};
        gpd.Kind = Rendering::GraphicsPipelineKind::VertexFragment;
        gpd.VertexShader = std::make_shared<const std::vector<uint8_t>>(vertSpv);
        gpd.PixelShader = std::make_shared<const std::vector<uint8_t>>(fragSpv);
        gpd.DescriptorSetLayouts.push_back(device->InternDescriptorSetLayout(layout));
        gpd.Rasterization.cullMode = Rendering::CullModeFlagBits::None;
        gpd.DepthStencil.depthTestEnable = false;
        gpd.DepthStencil.depthWriteEnable = false;
        gpd.PushConstants.Size = sizeof(LensDistortionPC);
        gpd.PushConstants.StageMask = Rendering::kShaderStageFragment;
        gpd.DebugName = "LensTest.Draw";
        const Rendering::GraphicsPipelineId pipeId = device->InternGraphicsPipeline(std::move(gpd));

        const RG::RGTexture rgSrc = frame.ImportExternalTexture(
            "Lens.Src", srcTex, Rendering::ResourceState::ShaderResource, Rendering::TextureFormat::R32G32B32A32_FLOAT);
        Rendering::TextureDesc outDesc{};
        outDesc.width = kSize;
        outDesc.height = kSize;
        outDesc.depth = 1u;
        outDesc.mipLevels = 1u;
        outDesc.arrayLayers = 1u;
        outDesc.sampleCount = 1u;
        outDesc.format = static_cast<uint32_t>(Rendering::TextureFormat::R32G32B32A32_FLOAT);
        outDesc.usage = static_cast<uint32_t>(Rendering::TextureUsage::RenderTarget |
                                              Rendering::TextureUsage::ShaderResource |
                                              Rendering::TextureUsage::TransferSrc);
        outDesc.debugName = "Lens.Out";
        const RG::RGTexture rgOut = frame.CreateTexture("Lens.Out", outDesc);

        LensDistortionPC pc{};
        pc.K1 = -0.35f;
        pc.AspectRatio = 1.0f;
        pc.TanHalfFovY = 0.57735027f;
        pc.Enabled = 1u;

        Rendering::DescriptorSetDesc dsDesc{};
        dsDesc.layout = layout;
        dsDesc.transient = true;
        frame.AddPass(
            "Lens.Distort", Rendering::PassPhase::kDefault,
            [&](RG::RGPassBuilder& p)
            {
                p.UsePipeline(pipeId);
                p.Read(rgSrc, RG::RGTextureRead::Sampled);
                p.AttachColor(0u, rgOut, {.Load = RG::RGLoadOp::DontCare, .Store = RG::RGStoreOp::Store});
            },
            [rgSrc, pipeId, dsDesc, linearClamp, pc](RG::RGContext& ctx)
            {
                auto* dev = ctx.GetDevice();
                const auto pipe = ctx.GetOrCreatePipelineVariant(pipeId);
                ASSERT_TRUE(pipe.IsValid()) << "Media.Raymarch pipeline invalid";
                auto ds = dev->CreateDescriptorSet(dsDesc);
                ASSERT_TRUE(ds.IsValid()) << "Media.Raymarch ds invalid";
                dev->UpdateCombinedImageSamplers(ds, 0u, std::vector<Rendering::TextureHandle>{ctx.GetTexture(rgSrc)},
                                                 std::vector<Rendering::SamplerHandle>{linearClamp});
                ctx.Cmd->SetViewport(0.0f, 0.0f, static_cast<float>(kSize), static_cast<float>(kSize));
                ctx.Cmd->SetScissor(0, 0, kSize, kSize);
                ctx.Cmd->SetPipeline(pipe);
                ctx.Cmd->SetPushConstants(pc);
                ctx.Cmd->BindDescriptorSet(0u, ds, pipe);
                ctx.Cmd->Draw(3u, 1u);
            });

        frame.AddPass(
            "Lens.Readback", Rendering::PassPhase::kFinalize,
            [&](RG::RGPassBuilder& p)
            {
                p.Read(rgOut, RG::RGTextureRead::CopySrc);
                p.PreventCulling();
            },
            [rgOut, readback](RG::RGContext& ctx)
            { ctx.Cmd->CopyTextureSubresourceToBuffer(ctx.GetTexture(rgOut), 0u, 0u, readback, kSize, kSize); });

        frame.Execute();
        device->WaitForIdle();

        const auto* pixels = static_cast<const Mathematics::Vector4*>(device->MapBuffer(readback));
        ASSERT_NE(pixels, nullptr);
        const Mathematics::Vector4 center = pixels[32u * kSize + 32u];
        const Mathematics::Vector4 offCenter = pixels[32u * kSize + 52u];
        const float expectedCenter = 32.5f / static_cast<float>(kSize);
        const float expectedOffCenterX = 52.5f / static_cast<float>(kSize);
        EXPECT_NEAR(center.x, expectedCenter, 0.02f);
        EXPECT_NEAR(center.y, expectedCenter, 0.02f);
        EXPECT_GT(offCenter.x, 0.5f);
        EXPECT_LT(offCenter.x, expectedOffCenterX - 0.01f);
        device->UnmapBuffer(readback);
    }

    EXPECT_EQ(device->GetValidationStats().ErrorCount, 0u);
    device->DestroyBuffer(readback);
    device->DestroySampler(linearClamp);
    device->DestroyTexture(srcTex);
    device->Shutdown();
}

TEST(ThreeppGpuPixelTests, ParticleMediaRaymarchAttenuatesAndScatters)
{
    std::unique_ptr<Rendering::IDevice> device = CreateHeadlessVulkanDevice();
    if (!device)
        GTEST_SKIP() << "No Vulkan device available";

    const std::vector<uint8_t> vertSpv = ReadSpirvFile("fullscreen_noinput.vert.spv");
    const std::vector<uint8_t> fragSpv = ReadSpirvFile("particle_media_raymarch.frag.spv");
    ASSERT_FALSE(vertSpv.empty());
    ASSERT_FALSE(fragSpv.empty());

    constexpr uint32_t kVolRes = 8u;
    constexpr uint32_t kSize = 64u;
    std::vector<uint64_t> voxels(static_cast<size_t>(kVolRes) * kVolRes * kVolRes,
                                 glm::packHalf4x16(glm::vec4(1.0f, 0.5f, 0.1f, 0.5f)));

    Rendering::TextureDesc volDesc{};
    volDesc.width = kVolRes;
    volDesc.height = kVolRes;
    volDesc.depth = kVolRes;
    volDesc.mipLevels = 1u;
    volDesc.arrayLayers = 1u;
    volDesc.sampleCount = 1u;
    volDesc.flags = Rendering::TextureCreateFlags::Volume;
    volDesc.format = static_cast<uint32_t>(Rendering::TextureFormat::R16G16B16A16_FLOAT);
    volDesc.usage = static_cast<uint32_t>(Rendering::TextureUsage::ShaderResource | Rendering::TextureUsage::TransferDst);
    volDesc.debugName = "Media.Volume3D";
    const Rendering::TextureHandle volTex = device->CreateTexture(volDesc);
    const Rendering::BufferHandle volUpload =
        device->CreateUploadBuffer(voxels.size() * sizeof(uint64_t), "Media.VolUpload");
    ASSERT_TRUE(volTex.IsValid());
    ASSERT_TRUE(volUpload.IsValid());
    device->UpdateBuffer(volUpload, 0u, voxels.size() * sizeof(uint64_t), voxels.data());
    {
        auto cl = device->CreateCommandList(Rendering::IDevice::QueueType::Graphics);
        cl->Begin();
        const size_t rowPitch = static_cast<size_t>(kVolRes) * sizeof(uint64_t);
        const size_t slicePitch = rowPitch * kVolRes;
        cl->CopyBufferToTextureSubresource(volUpload, volTex, 0u, 0u, kVolRes, kVolRes, 0u, rowPitch, kVolRes,
                                           slicePitch);
        cl->Barrier(Rendering::ResourceBarrier::CreateTextureBarrier(
            volTex, Rendering::ResourceState::CopyDest, Rendering::ResourceState::ShaderResource));
        cl->End();
        std::vector<Rendering::CommandList*> lists{cl.get()};
        device->ExecuteCommandLists(lists);
        device->WaitForIdle();
    }
    device->DestroyBuffer(volUpload);

    const std::vector<float> farDepth(static_cast<size_t>(kSize) * kSize, 0.0f);
    const Rendering::TextureHandle depthTex = UploadTexture2D(
        *device, kSize, kSize, Rendering::TextureFormat::R32_FLOAT, farDepth.data(), farDepth.size() * sizeof(float),
        "Media.Depth");
    const Rendering::SamplerHandle linearClamp =
        device->CreateSampler(Rendering::SamplerDesc::MaterialLinearClamp("Media.LinearClamp"));
    const Rendering::SamplerHandle pointClamp =
        device->CreateSampler(Rendering::SamplerDesc::PointClamp("Media.PointClamp"));
    const Rendering::BufferHandle readback =
        device->CreateReadbackBuffer(static_cast<size_t>(kSize) * kSize * sizeof(Mathematics::Vector4), "Media.Read");
    ASSERT_TRUE(depthTex.IsValid());
    ASSERT_TRUE(linearClamp.IsValid());
    ASSERT_TRUE(pointClamp.IsValid());
    ASSERT_TRUE(readback.IsValid());

    {
        FramePools pools(device.get());
        RG::RGFrame frame(device.get(), &pools.Persistent, &pools.Transient, &pools.Ring);
        frame.BeginFrame(0u);

        Rendering::DescriptorSetLayoutDesc layout{};
        layout.debugName = "MediaTest.Set0";
        layout.bindings = {
            MakeBinding(0u, Rendering::DescriptorType::CombinedImageSampler, Rendering::kShaderStageFragment,
                        "uDensityAlbedoVolume", true),
            MakeBinding(1u, Rendering::DescriptorType::CombinedImageSampler, Rendering::kShaderStageFragment,
                        "uSceneDepth"),
            MakeBinding(2u, Rendering::DescriptorType::UniformBuffer, Rendering::kShaderStageFragment,
                        "ParticleMediaParams"),
        };
        Rendering::GraphicsPipelineDesc gpd{};
        gpd.Kind = Rendering::GraphicsPipelineKind::VertexFragment;
        gpd.VertexShader = std::make_shared<const std::vector<uint8_t>>(vertSpv);
        gpd.PixelShader = std::make_shared<const std::vector<uint8_t>>(fragSpv);
        gpd.DescriptorSetLayouts.push_back(device->InternDescriptorSetLayout(layout));
        gpd.Rasterization.cullMode = Rendering::CullModeFlagBits::None;
        gpd.DepthStencil.depthTestEnable = false;
        gpd.DepthStencil.depthWriteEnable = false;
        gpd.DebugName = "MediaTest.Raymarch";
        const Rendering::GraphicsPipelineId pipeId = device->InternGraphicsPipeline(std::move(gpd));

        const RG::RGTexture rgVol = frame.ImportExternalTexture(
            "Media.Volume3D", volTex, Rendering::ResourceState::ShaderResource,
            Rendering::TextureFormat::R16G16B16A16_FLOAT);
        const RG::RGTexture rgDepth = frame.ImportExternalTexture(
            "Media.Depth", depthTex, Rendering::ResourceState::ShaderResource, Rendering::TextureFormat::R32_FLOAT);
        Rendering::TextureDesc outDesc{};
        outDesc.width = kSize;
        outDesc.height = kSize;
        outDesc.depth = 1u;
        outDesc.mipLevels = 1u;
        outDesc.arrayLayers = 1u;
        outDesc.sampleCount = 1u;
        outDesc.format = static_cast<uint32_t>(Rendering::TextureFormat::R32G32B32A32_FLOAT);
        outDesc.usage = static_cast<uint32_t>(Rendering::TextureUsage::RenderTarget |
                                              Rendering::TextureUsage::ShaderResource |
                                              Rendering::TextureUsage::TransferSrc);
        outDesc.debugName = "Media.Out";
        const RG::RGTexture rgOut = frame.CreateTexture("Media.Out", outDesc);

        const Mathematics::Matrix4x4 view = Mathematics::MakeLookAtLH(
            Mathematics::Vector3{0.0f, 0.0f, 0.0f}, Mathematics::Vector3{0.0f, 0.0f, 1.0f},
            Mathematics::Vector3{0.0f, 1.0f, 0.0f});
        const Mathematics::Matrix4x4 proj =
            Mathematics::Matrix4x4::PerspectiveReverseZ(1.04719755f, 1.0f, 0.1f, 100.0f);

        const auto paramsUpload = frame.AllocUpload(sizeof(ParticleMediaParamsUBO), 256u);
        ASSERT_TRUE(paramsUpload.Valid());
        auto* pc = static_cast<ParticleMediaParamsUBO*>(paramsUpload.Ptr);
        pc->InvViewProj = Mathematics::Inverse(proj * view);
        pc->CameraPosMaxDist = Mathematics::Vector4{0.0f, 0.0f, 0.0f, 200.0f};
        pc->BoundsMinExt = Mathematics::Vector4{-0.5f, -0.5f, 3.0f, 0.6f};
        pc->BoundsMaxScat = Mathematics::Vector4{0.5f, 0.5f, 7.0f, 0.85f};
        pc->DirToLightG = Mathematics::Vector4{0.0f, 1.0f, 0.0f, 0.2f};
        pc->LightColorSteps = Mathematics::Vector4{8.0f, 8.0f, 8.0f, 16.0f};

        Rendering::DescriptorSetDesc dsDesc{};
        dsDesc.layout = layout;
        dsDesc.transient = true;
        frame.AddPass(
            "Media.Raymarch", Rendering::PassPhase::kDefault,
            [&](RG::RGPassBuilder& p)
            {
                p.UsePipeline(pipeId);
                p.Read(rgVol, RG::RGTextureRead::Sampled);
                p.Read(rgDepth, RG::RGTextureRead::Sampled);
                p.AttachColor(0u, rgOut, {.Load = RG::RGLoadOp::DontCare, .Store = RG::RGStoreOp::Store});
            },
            [rgVol, rgDepth, pipeId, dsDesc, linearClamp, pointClamp, paramsUpload](RG::RGContext& ctx)
            {
                auto* dev = ctx.GetDevice();
                const auto pipe = ctx.GetOrCreatePipelineVariant(pipeId);
                ASSERT_TRUE(pipe.IsValid()) << "Media.Raymarch pipeline invalid";
                auto ds = dev->CreateDescriptorSet(dsDesc);
                ASSERT_TRUE(ds.IsValid()) << "Media.Raymarch ds invalid";
                dev->UpdateCombinedImageSamplers(ds, 0u, std::vector<Rendering::TextureHandle>{ctx.GetTexture(rgVol)},
                                                 std::vector<Rendering::SamplerHandle>{linearClamp});
                dev->UpdateCombinedImageSamplers(ds, 1u, std::vector<Rendering::TextureHandle>{ctx.GetTexture(rgDepth)},
                                                 std::vector<Rendering::SamplerHandle>{pointClamp});
                dev->UpdateBufferBinding(ds, 2u, paramsUpload.Buffer, paramsUpload.Offset,
                                         sizeof(ParticleMediaParamsUBO));
                ctx.Cmd->SetViewport(0.0f, 0.0f, static_cast<float>(kSize), static_cast<float>(kSize));
                ctx.Cmd->SetScissor(0, 0, kSize, kSize);
                ctx.Cmd->SetPipeline(pipe);
                ctx.Cmd->BindDescriptorSet(0u, ds, pipe);
                ctx.Cmd->Draw(3u, 1u);
            });

        frame.AddPass(
            "Media.Readback", Rendering::PassPhase::kFinalize,
            [&](RG::RGPassBuilder& p)
            {
                p.Read(rgOut, RG::RGTextureRead::CopySrc);
                p.PreventCulling();
            },
            [rgOut, readback](RG::RGContext& ctx)
            { ctx.Cmd->CopyTextureSubresourceToBuffer(ctx.GetTexture(rgOut), 0u, 0u, readback, kSize, kSize); });

        frame.Execute();
        device->WaitForIdle();

        const auto* pixels = static_cast<const Mathematics::Vector4*>(device->MapBuffer(readback));
        ASSERT_NE(pixels, nullptr);
        const Mathematics::Vector4 center = pixels[32u * kSize + 32u];
        const Mathematics::Vector4 corner = pixels[0u];
        EXPECT_LT(center.w, 0.5f);
        EXPECT_GT(center.x, 0.05f);
        EXPECT_GT(center.x, center.y);
        EXPECT_GT(center.y, center.z);
        EXPECT_GT(corner.w, 0.99f);
        EXPECT_LT(corner.x, 1.0e-4f);
        EXPECT_LT(corner.y, 1.0e-4f);
        device->UnmapBuffer(readback);
    }

    EXPECT_EQ(device->GetValidationStats().ErrorCount, 0u);
    device->DestroyBuffer(readback);
    device->DestroySampler(pointClamp);
    device->DestroySampler(linearClamp);
    device->DestroyTexture(depthTex);
    device->DestroyTexture(volTex);
    device->Shutdown();
}

TEST(ThreeppGpuPixelTests, RtaoTraceDarkensOccludedPixelsOnRayQueryDevice)
{
    std::unique_ptr<Rendering::IDevice> device = CreateHeadlessVulkanDevice();
    auto* backend = device ? device->GetAccelerationStructureBackend() : nullptr;
    if (!device || !device->GetCapabilities().supportsRayQuery || !backend)
        GTEST_SKIP() << "No hardware ray-query Vulkan device available";

    const std::vector<uint8_t> compSpv = ReadSpirvFile("rtao_trace.comp.spv");
    ASSERT_FALSE(compSpv.empty());

    const uint32_t buildInput = static_cast<uint32_t>(Rendering::BufferUsage::AccelerationStructureBuildInput |
                                                      Rendering::BufferUsage::ShaderDeviceAddress |
                                                      Rendering::BufferUsage::Storage);
    const std::vector<Mathematics::Vector3> quadVerts{
        Mathematics::Vector3{0.8f, -4.0f, 4.7f},
        Mathematics::Vector3{6.0f, -4.0f, 4.7f},
        Mathematics::Vector3{6.0f, 4.0f, 4.7f},
        Mathematics::Vector3{0.8f, 4.0f, 4.7f},
    };
    const std::vector<uint16_t> quadIndices{0u, 1u, 2u, 0u, 2u, 3u};

    const Rendering::BufferHandle vb =
        device->CreateUploadBuffer(quadVerts.size() * sizeof(Mathematics::Vector3), "RTAO.VB");
    const Rendering::BufferHandle ib =
        device->CreateUploadBuffer(quadIndices.size() * sizeof(uint16_t), "RTAO.IB");
    Rendering::BufferDesc vbDesc{};
    vbDesc.size = quadVerts.size() * sizeof(Mathematics::Vector3);
    vbDesc.usage = buildInput | static_cast<uint32_t>(Rendering::BufferUsage::TransferDst);
    vbDesc.memoryUsage = Rendering::BufferMemoryUsage::DeviceLocal;
    vbDesc.debugName = "RTAO.VBDev";
    Rendering::BufferDesc ibDesc{};
    ibDesc.size = quadIndices.size() * sizeof(uint16_t);
    ibDesc.usage = buildInput | static_cast<uint32_t>(Rendering::BufferUsage::TransferDst);
    ibDesc.memoryUsage = Rendering::BufferMemoryUsage::DeviceLocal;
    ibDesc.debugName = "RTAO.IBDev";
    const Rendering::BufferHandle vbDev = device->CreateBuffer(vbDesc);
    const Rendering::BufferHandle ibDev = device->CreateBuffer(ibDesc);
    ASSERT_TRUE(vb.IsValid() && ib.IsValid() && vbDev.IsValid() && ibDev.IsValid());
    device->UpdateBuffer(vb, 0u, vbDesc.size, quadVerts.data());
    device->UpdateBuffer(ib, 0u, ibDesc.size, quadIndices.data());

    {
        auto copyCl = device->CreateCommandList(Rendering::IDevice::QueueType::Graphics);
        copyCl->Begin();
        copyCl->CopyBuffer(vb, vbDev, vbDesc.size, 0u, 0u);
        copyCl->CopyBuffer(ib, ibDev, ibDesc.size, 0u, 0u);
        copyCl->End();
        std::vector<Rendering::CommandList*> lists{copyCl.get()};
        device->ExecuteCommandLists(lists);
        device->WaitForIdle();
    }
    device->DestroyBuffer(vb);
    device->DestroyBuffer(ib);

    Rendering::BlasTriangleGeometry geom{};
    geom.VertexAddress = device->GetBufferDeviceAddress(vbDev);
    geom.VertexStrideBytes = sizeof(Mathematics::Vector3);
    geom.MaxVertex = 3u;
    geom.IndexAddress = device->GetBufferDeviceAddress(ibDev);
    geom.IndexCount = 6u;
    geom.IndexKind = Rendering::IndexType::Uint16;
    const Rendering::AccelerationStructureHandle blas = backend->CreateBlas(geom);
    ASSERT_TRUE(blas.IsValid());
    ASSERT_TRUE(backend->ReserveBlasScratch(blas));
    const Rendering::TlasSlotHandle tlas = backend->AcquireTlasSlot("RTAO.TestTlas");
    ASSERT_TRUE(backend->PrepareTlas(tlas, 1u));

    Rendering::TlasInstanceData inst{};
    inst.Transform[0] = inst.Transform[5] = inst.Transform[10] = 1.0f;
    inst.CustomIndexAndMask = (0xFFu << 24);
    inst.SbtOffsetAndFlags =
        (Rendering::kTlasInstanceFlagTriangleFacingCullDisable | Rendering::kTlasInstanceFlagForceOpaque) << 24;
    inst.BlasAddress = backend->GetBlasDeviceAddress(blas);
    Rendering::BufferDesc instDesc{};
    instDesc.size = sizeof(inst);
    instDesc.usage = buildInput;
    instDesc.memoryUsage = Rendering::BufferMemoryUsage::Upload;
    instDesc.debugName = "RTAO.Inst";
    const Rendering::BufferHandle instBuf = device->CreateBuffer(instDesc);
    ASSERT_TRUE(instBuf.IsValid());
    device->UpdateBuffer(instBuf, 0u, sizeof(inst), &inst);

    {
        auto buildCl = device->CreateCommandList(Rendering::IDevice::QueueType::Graphics);
        buildCl->Begin();
        backend->RecordPreBuildBarrier(*buildCl);
        backend->RecordBlasBuild(*buildCl, blas, geom);
        backend->RecordTlasBuild(*buildCl, tlas, instBuf, 0u, 1u);
        buildCl->End();
        std::vector<Rendering::CommandList*> lists{buildCl.get()};
        device->ExecuteCommandLists(lists);
        device->WaitForIdle();
    }

    constexpr uint32_t kSize = 16u;
    const Mathematics::Matrix4x4 view = Mathematics::MakeLookAtLH(
        Mathematics::Vector3{0.0f, 0.0f, 0.0f}, Mathematics::Vector3{0.0f, 0.0f, 1.0f},
        Mathematics::Vector3{0.0f, 1.0f, 0.0f});
    const Mathematics::Matrix4x4 proj =
        Mathematics::Matrix4x4::PerspectiveReverseZ(1.04719755f, 1.0f, 0.1f, 100.0f);
    const float depth5 = ComputeReverseZDepthAtViewZ(proj, 5.0f);

    const std::vector<float> depthPixels(static_cast<size_t>(kSize) * kSize, depth5);
    const std::vector<uint64_t> normalPixels(static_cast<size_t>(kSize) * kSize,
                                             glm::packHalf4x16(glm::vec4(0.5f, 0.5f, 0.0f, 1.0f)));
    const Rendering::TextureHandle depthTex = UploadTexture2D(
        *device, kSize, kSize, Rendering::TextureFormat::R32_FLOAT, depthPixels.data(),
        depthPixels.size() * sizeof(float), "RTAO.Depth");
    const Rendering::TextureHandle normalTex = UploadTexture2D(
        *device, kSize, kSize, Rendering::TextureFormat::R16G16B16A16_FLOAT, normalPixels.data(),
        normalPixels.size() * sizeof(uint64_t), "RTAO.Normal");
    const Rendering::SamplerHandle pointClamp =
        device->CreateSampler(Rendering::SamplerDesc::PointClamp("RTAO.PointClamp"));
    const Rendering::BufferHandle readback =
        device->CreateReadbackBuffer(static_cast<size_t>(kSize) * kSize * sizeof(uint64_t), "RTAO.Read");
    ASSERT_TRUE(depthTex.IsValid() && normalTex.IsValid() && pointClamp.IsValid() && readback.IsValid());

    {
        FramePools pools(device.get());
        RG::RGFrame frame(device.get(), &pools.Persistent, &pools.Transient, &pools.Ring);
        frame.BeginFrame(0u);

        Rendering::DescriptorSetLayoutDesc layout{};
        layout.debugName = "RTAOTest.Set0";
        layout.bindings = {
            MakeBinding(0u, Rendering::DescriptorType::AccelerationStructure, Rendering::kShaderStageCompute, "uTlas"),
            MakeBinding(1u, Rendering::DescriptorType::CombinedImageSampler, Rendering::kShaderStageCompute, "uDepth"),
            MakeBinding(2u, Rendering::DescriptorType::CombinedImageSampler, Rendering::kShaderStageCompute,
                        "uNormalGuide"),
            MakeBinding(3u, Rendering::DescriptorType::StorageImage, Rendering::kShaderStageCompute, "uAOOut"),
        };
        Rendering::ComputePipelineDesc cpd{};
        cpd.ComputeShader = std::make_shared<const std::vector<uint8_t>>(compSpv);
        cpd.DescriptorSetLayouts.push_back(device->InternDescriptorSetLayout(layout));
        cpd.PushConstants.Size = sizeof(RtaoPC);
        cpd.PushConstants.StageMask = Rendering::kShaderStageCompute;
        cpd.DebugName = "RTAOTest.Trace";
        const Rendering::ComputePipelineId pipeId = device->InternComputePipeline(std::move(cpd));

        const RG::RGTexture rgDepth = frame.ImportExternalTexture(
            "RTAO.Depth", depthTex, Rendering::ResourceState::ShaderResource, Rendering::TextureFormat::R32_FLOAT);
        const RG::RGTexture rgNormal = frame.ImportExternalTexture(
            "RTAO.Normal", normalTex, Rendering::ResourceState::ShaderResource,
            Rendering::TextureFormat::R16G16B16A16_FLOAT);

        Rendering::TextureDesc aoDesc{};
        aoDesc.width = kSize;
        aoDesc.height = kSize;
        aoDesc.depth = 1u;
        aoDesc.mipLevels = 1u;
        aoDesc.arrayLayers = 1u;
        aoDesc.sampleCount = 1u;
        aoDesc.format = static_cast<uint32_t>(Rendering::TextureFormat::R16G16B16A16_FLOAT);
        aoDesc.usage = static_cast<uint32_t>(Rendering::TextureUsage::UnorderedAccess |
                                             Rendering::TextureUsage::ShaderResource |
                                             Rendering::TextureUsage::TransferSrc);
        aoDesc.debugName = "RTAO.Out";
        const RG::RGTexture rgAoOut = frame.CreateTexture("RTAO.Out", aoDesc);

        RtaoPC pc{};
        pc.InvViewProj = Mathematics::Inverse(proj * view);
        pc.CameraPosBias = Mathematics::Vector4{0.0f, 0.0f, 0.0f, 0.01f};
        pc.RadiusMeters = 2.0f;
        pc.Intensity = 1.5f;
        pc.SampleCount = 16u;
        pc.FrameIndex = 1u;

        Rendering::DescriptorSetDesc dsDesc{};
        dsDesc.layout = layout;
        dsDesc.transient = true;
        frame.AddComputePass(
            "RTAO.Trace", Rendering::PassPhase::kDefault,
            [&](RG::RGPassBuilder& p)
            {
                p.UsePipeline(pipeId);
                p.Read(rgDepth, RG::RGTextureRead::SampledCompute);
                p.Read(rgNormal, RG::RGTextureRead::SampledCompute);
                p.Write(rgAoOut, RG::RGTextureWrite::Storage);
            },
            [rgDepth, rgNormal, rgAoOut, tlas, pipeId, dsDesc, pointClamp, pc](RG::RGContext& ctx)
            {
                auto* dev = ctx.GetDevice();
                const auto pipe = ctx.GetOrCreatePipelineVariant(pipeId);
                ASSERT_TRUE(pipe.IsValid()) << "Media.Raymarch pipeline invalid";
                auto ds = dev->CreateDescriptorSet(dsDesc);
                ASSERT_TRUE(ds.IsValid()) << "Media.Raymarch ds invalid";
                Rendering::DescriptorSetUpdate tlasUpd{};
                tlasUpd.binding = 0u;
                tlasUpd.type = Rendering::DescriptorType::AccelerationStructure;
                tlasUpd.accelerationStructures = {tlas};
                dev->UpdateDescriptorSet(ds, tlasUpd);
                dev->UpdateCombinedImageSamplers(ds, 1u, std::vector<Rendering::TextureHandle>{ctx.GetTexture(rgDepth)},
                                                 std::vector<Rendering::SamplerHandle>{pointClamp});
                dev->UpdateCombinedImageSamplers(
                    ds, 2u, std::vector<Rendering::TextureHandle>{ctx.GetTexture(rgNormal)},
                    std::vector<Rendering::SamplerHandle>{pointClamp});
                dev->UpdateStorageImageBinding(ds, 3u, ctx.GetTexture(rgAoOut));

                ctx.Cmd->SetPipeline(pipe);
                ctx.Cmd->SetPushConstants(pc);
                ctx.Cmd->BindDescriptorSet(0u, ds, pipe);
                ctx.Cmd->Dispatch((kSize + 7u) / 8u, (kSize + 7u) / 8u, 1u);
            });

        frame.AddPass(
            "RTAO.Readback", Rendering::PassPhase::kFinalize,
            [&](RG::RGPassBuilder& p)
            {
                p.Read(rgAoOut, RG::RGTextureRead::CopySrc);
                p.PreventCulling();
            },
            [rgAoOut, readback](RG::RGContext& ctx)
            { ctx.Cmd->CopyTextureSubresourceToBuffer(ctx.GetTexture(rgAoOut), 0u, 0u, readback, kSize, kSize); });

        frame.Execute();
        device->WaitForIdle();

        const auto* packed = static_cast<const uint64_t*>(device->MapBuffer(readback));
        ASSERT_NE(packed, nullptr);
        const Mathematics::Vector4 unoccluded = UnpackHalf4At(packed, kSize, 1u, 8u);
        const Mathematics::Vector4 occluded = UnpackHalf4At(packed, kSize, 13u, 8u);
        EXPECT_GT(unoccluded.w, 0.90f);
        EXPECT_LT(occluded.w + 0.15f, unoccluded.w);
        device->UnmapBuffer(readback);
    }

    EXPECT_EQ(device->GetValidationStats().ErrorCount, 0u);
    device->DestroyBuffer(readback);
    device->DestroySampler(pointClamp);
    device->DestroyTexture(normalTex);
    device->DestroyTexture(depthTex);
    backend->ReleaseTlasSlot(tlas);
    backend->DestroyBlas(blas);
    device->DestroyBuffer(instBuf);
    device->DestroyBuffer(ibDev);
    device->DestroyBuffer(vbDev);
    device->Shutdown();
}

TEST(ThreeppGpuPixelTests, RtReflectionsTraceProducesHitRadianceOnRayQueryDevice)
{
    std::unique_ptr<Rendering::IDevice> device = CreateHeadlessVulkanDevice();
    auto* backend = device ? device->GetAccelerationStructureBackend() : nullptr;
    if (!device || !device->GetCapabilities().supportsRayQuery || !backend)
        GTEST_SKIP() << "No hardware ray-query Vulkan device available";

    const std::vector<uint8_t> compSpv = ReadSpirvFile("rt_reflections_trace.comp.spv");
    ASSERT_FALSE(compSpv.empty());

    const uint32_t buildInput = static_cast<uint32_t>(Rendering::BufferUsage::AccelerationStructureBuildInput |
                                                      Rendering::BufferUsage::ShaderDeviceAddress |
                                                      Rendering::BufferUsage::Storage);
    // Horizontal ceiling quad at y = 2.0 covering reflection rays along +Y from (0, 0, 5).
    const std::vector<Mathematics::Vector3> ceilingVerts{
        Mathematics::Vector3{-8.0f, 2.0f, 0.0f},
        Mathematics::Vector3{8.0f, 2.0f, 0.0f},
        Mathematics::Vector3{8.0f, 2.0f, 12.0f},
        Mathematics::Vector3{-8.0f, 2.0f, 12.0f},
    };
    const std::vector<uint16_t> ceilingIndices{0u, 1u, 2u, 0u, 2u, 3u};

    Rendering::BufferDesc vbDesc{};
    vbDesc.size = ceilingVerts.size() * sizeof(Mathematics::Vector3);
    vbDesc.usage = buildInput | static_cast<uint32_t>(Rendering::BufferUsage::TransferDst);
    vbDesc.memoryUsage = Rendering::BufferMemoryUsage::DeviceLocal;
    vbDesc.debugName = "RtRefl.VBDev";
    Rendering::BufferDesc ibDesc{};
    ibDesc.size = ceilingIndices.size() * sizeof(uint16_t);
    ibDesc.usage = buildInput | static_cast<uint32_t>(Rendering::BufferUsage::TransferDst);
    ibDesc.memoryUsage = Rendering::BufferMemoryUsage::DeviceLocal;
    ibDesc.debugName = "RtRefl.IBDev";
    const Rendering::BufferHandle vbUp = device->CreateUploadBuffer(vbDesc.size, "RtRefl.VBUp");
    const Rendering::BufferHandle ibUp = device->CreateUploadBuffer(ibDesc.size, "RtRefl.IBUp");
    const Rendering::BufferHandle vbDev = device->CreateBuffer(vbDesc);
    const Rendering::BufferHandle ibDev = device->CreateBuffer(ibDesc);
    ASSERT_TRUE(vbUp.IsValid() && ibUp.IsValid() && vbDev.IsValid() && ibDev.IsValid());
    device->UpdateBuffer(vbUp, 0u, vbDesc.size, ceilingVerts.data());
    device->UpdateBuffer(ibUp, 0u, ibDesc.size, ceilingIndices.data());

    {
        auto copyCl = device->CreateCommandList(Rendering::IDevice::QueueType::Graphics);
        copyCl->Begin();
        copyCl->CopyBuffer(vbUp, vbDev, vbDesc.size, 0u, 0u);
        copyCl->CopyBuffer(ibUp, ibDev, ibDesc.size, 0u, 0u);
        copyCl->End();
        std::vector<Rendering::CommandList*> lists{copyCl.get()};
        device->ExecuteCommandLists(lists);
        device->WaitForIdle();
    }
    device->DestroyBuffer(vbUp);
    device->DestroyBuffer(ibUp);

    Rendering::BlasTriangleGeometry geom{};
    geom.VertexAddress = device->GetBufferDeviceAddress(vbDev);
    geom.VertexStrideBytes = sizeof(Mathematics::Vector3);
    geom.MaxVertex = 3u;
    geom.IndexAddress = device->GetBufferDeviceAddress(ibDev);
    geom.IndexCount = 6u;
    geom.IndexKind = Rendering::IndexType::Uint16;
    const Rendering::AccelerationStructureHandle blas = backend->CreateBlas(geom);
    ASSERT_TRUE(blas.IsValid());
    ASSERT_TRUE(backend->ReserveBlasScratch(blas));
    const Rendering::TlasSlotHandle tlas = backend->AcquireTlasSlot("RtRefl.TestTlas");
    ASSERT_TRUE(backend->PrepareTlas(tlas, 1u));

    Rendering::TlasInstanceData inst{};
    inst.Transform[0] = inst.Transform[5] = inst.Transform[10] = 1.0f;
    inst.CustomIndexAndMask = (0xFFu << 24);
    inst.SbtOffsetAndFlags =
        (Rendering::kTlasInstanceFlagTriangleFacingCullDisable | Rendering::kTlasInstanceFlagForceOpaque) << 24;
    inst.BlasAddress = backend->GetBlasDeviceAddress(blas);
    Rendering::BufferDesc instDesc{};
    instDesc.size = sizeof(inst);
    instDesc.usage = buildInput;
    instDesc.memoryUsage = Rendering::BufferMemoryUsage::Upload;
    instDesc.debugName = "RtRefl.Inst";
    const Rendering::BufferHandle instBuf = device->CreateBuffer(instDesc);
    ASSERT_TRUE(instBuf.IsValid());
    device->UpdateBuffer(instBuf, 0u, sizeof(inst), &inst);

    {
        auto buildCl = device->CreateCommandList(Rendering::IDevice::QueueType::Graphics);
        buildCl->Begin();
        backend->RecordPreBuildBarrier(*buildCl);
        backend->RecordBlasBuild(*buildCl, blas, geom);
        backend->RecordTlasBuild(*buildCl, tlas, instBuf, 0u, 1u);
        buildCl->End();
        std::vector<Rendering::CommandList*> lists{buildCl.get()};
        device->ExecuteCommandLists(lists);
        device->WaitForIdle();
    }

    constexpr uint32_t kSize = 16u;
    const Mathematics::Matrix4x4 view = Mathematics::MakeLookAtLH(
        Mathematics::Vector3{0.0f, 0.0f, 0.0f}, Mathematics::Vector3{0.0f, 0.0f, 1.0f},
        Mathematics::Vector3{0.0f, 1.0f, 0.0f});
    const Mathematics::Matrix4x4 proj =
        Mathematics::Matrix4x4::PerspectiveReverseZ(1.04719755f, 1.0f, 0.1f, 100.0f);
    const float depth5 = ComputeReverseZDepthAtViewZ(proj, 5.0f);

    const Mathematics::Vector3 nMirror = Mathematics::Vector3{0.0f, 1.0f, -1.0f}.Normalize();
    const glm::vec4 encodedMirror(nMirror.x * 0.5f + 0.5f, nMirror.y * 0.5f + 0.5f, nMirror.z * 0.5f + 0.5f, 0.02f);
    const glm::vec4 encodedRough(nMirror.x * 0.5f + 0.5f, nMirror.y * 0.5f + 0.5f, nMirror.z * 0.5f + 0.5f, 0.90f);

    std::vector<float> depthPixels(static_cast<size_t>(kSize) * kSize, depth5);
    std::vector<uint64_t> normalRoughPixels(static_cast<size_t>(kSize) * kSize, glm::packHalf4x16(encodedMirror));
    normalRoughPixels[0u] = glm::packHalf4x16(encodedRough);
    const std::vector<uint64_t> envPixels(static_cast<size_t>(kSize) * kSize,
                                          glm::packHalf4x16(glm::vec4(0.02f, 0.04f, 0.08f, 1.0f)));

    const Rendering::TextureHandle depthTex = UploadTexture2D(
        *device, kSize, kSize, Rendering::TextureFormat::R32_FLOAT, depthPixels.data(),
        depthPixels.size() * sizeof(float), "RtRefl.Depth");
    const Rendering::TextureHandle nrTex = UploadTexture2D(
        *device, kSize, kSize, Rendering::TextureFormat::R16G16B16A16_FLOAT, normalRoughPixels.data(),
        normalRoughPixels.size() * sizeof(uint64_t), "RtRefl.NormalRough");
    const Rendering::TextureHandle envTex = UploadTexture2D(
        *device, kSize, kSize, Rendering::TextureFormat::R16G16B16A16_FLOAT, envPixels.data(),
        envPixels.size() * sizeof(uint64_t), "RtRefl.Env");
    const Rendering::SamplerHandle pointClamp =
        device->CreateSampler(Rendering::SamplerDesc::PointClamp("RtRefl.PointClamp"));
    const Rendering::SamplerHandle linearClamp =
        device->CreateSampler(Rendering::SamplerDesc::MaterialLinearClamp("RtRefl.LinearClamp"));
    const Rendering::BufferHandle radReadback =
        device->CreateReadbackBuffer(static_cast<size_t>(kSize) * kSize * sizeof(uint64_t), "RtRefl.RadRead");
    const Rendering::BufferHandle hitReadback =
        device->CreateReadbackBuffer(static_cast<size_t>(kSize) * kSize * sizeof(uint64_t), "RtRefl.HitRead");
    ASSERT_TRUE(depthTex.IsValid() && nrTex.IsValid() && envTex.IsValid() && pointClamp.IsValid() &&
                linearClamp.IsValid() && radReadback.IsValid() && hitReadback.IsValid());

    {
        FramePools pools(device.get());
        RG::RGFrame frame(device.get(), &pools.Persistent, &pools.Transient, &pools.Ring);
        frame.BeginFrame(0u);

        Rendering::DescriptorSetLayoutDesc layout{};
        layout.debugName = "RtReflTest.Set0";
        layout.bindings = {
            MakeBinding(0u, Rendering::DescriptorType::AccelerationStructure, Rendering::kShaderStageCompute, "uTlas"),
            MakeBinding(1u, Rendering::DescriptorType::CombinedImageSampler, Rendering::kShaderStageCompute, "uDepth"),
            MakeBinding(2u, Rendering::DescriptorType::CombinedImageSampler, Rendering::kShaderStageCompute,
                        "uNormalRoughness"),
            MakeBinding(3u, Rendering::DescriptorType::CombinedImageSampler, Rendering::kShaderStageCompute,
                        "uEnvFallback", true),
            MakeBinding(4u, Rendering::DescriptorType::StorageImage, Rendering::kShaderStageCompute, "uRadianceOut"),
            MakeBinding(5u, Rendering::DescriptorType::StorageImage, Rendering::kShaderStageCompute, "uHitDataOut"),
        };
        Rendering::ComputePipelineDesc cpd{};
        cpd.ComputeShader = std::make_shared<const std::vector<uint8_t>>(compSpv);
        cpd.DescriptorSetLayouts.push_back(device->InternDescriptorSetLayout(layout));
        cpd.PushConstants.Size = sizeof(RtReflectPC);
        cpd.PushConstants.StageMask = Rendering::kShaderStageCompute;
        cpd.DebugName = "RtReflTest.Trace";
        const Rendering::ComputePipelineId pipeId = device->InternComputePipeline(std::move(cpd));

        const RG::RGTexture rgDepth = frame.ImportExternalTexture(
            "RtRefl.Depth", depthTex, Rendering::ResourceState::ShaderResource, Rendering::TextureFormat::R32_FLOAT);
        const RG::RGTexture rgNr = frame.ImportExternalTexture(
            "RtRefl.NormalRough", nrTex, Rendering::ResourceState::ShaderResource,
            Rendering::TextureFormat::R16G16B16A16_FLOAT);
        const RG::RGTexture rgEnv = frame.ImportExternalTexture(
            "RtRefl.Env", envTex, Rendering::ResourceState::ShaderResource,
            Rendering::TextureFormat::R16G16B16A16_FLOAT);

        Rendering::TextureDesc outDesc{};
        outDesc.width = kSize;
        outDesc.height = kSize;
        outDesc.depth = 1u;
        outDesc.mipLevels = 1u;
        outDesc.arrayLayers = 1u;
        outDesc.sampleCount = 1u;
        outDesc.format = static_cast<uint32_t>(Rendering::TextureFormat::R16G16B16A16_FLOAT);
        outDesc.usage = static_cast<uint32_t>(Rendering::TextureUsage::UnorderedAccess |
                                              Rendering::TextureUsage::ShaderResource |
                                              Rendering::TextureUsage::TransferSrc);
        outDesc.debugName = "RtRefl.RadOut";
        const RG::RGTexture rgRad = frame.CreateTexture("RtRefl.RadOut", outDesc);
        outDesc.debugName = "RtRefl.HitOut";
        const RG::RGTexture rgHit = frame.CreateTexture("RtRefl.HitOut", outDesc);

        const Mathematics::Vector3 sunDir = Mathematics::Vector3{0.0f, 1.0f, -1.0f}.Normalize();
        RtReflectPC pc{};
        pc.InvViewProj = Mathematics::Inverse(proj * view);
        pc.CameraPosRoughCutoff = Mathematics::Vector4{0.0f, 0.0f, 0.0f, 0.45f};
        pc.SunDirMaxDist = Mathematics::Vector4{sunDir.x, sunDir.y, sunDir.z, 50.0f};
        pc.SunColorRayBias = Mathematics::Vector4{3.0f, 2.5f, 2.0f, 0.01f};
        pc.FrameIndex = 1u;

        Rendering::DescriptorSetDesc dsDesc{};
        dsDesc.layout = layout;
        dsDesc.transient = true;
        frame.AddComputePass(
            "RtRefl.Trace", Rendering::PassPhase::kDefault,
            [&](RG::RGPassBuilder& p)
            {
                p.UsePipeline(pipeId);
                p.Read(rgDepth, RG::RGTextureRead::SampledCompute);
                p.Read(rgNr, RG::RGTextureRead::SampledCompute);
                p.Read(rgEnv, RG::RGTextureRead::SampledCompute);
                p.Write(rgRad, RG::RGTextureWrite::Storage);
                p.Write(rgHit, RG::RGTextureWrite::Storage);
            },
            [rgDepth, rgNr, rgEnv, rgRad, rgHit, tlas, pipeId, dsDesc, pointClamp, linearClamp, pc](
                RG::RGContext& ctx)
            {
                auto* dev = ctx.GetDevice();
                const auto pipe = ctx.GetOrCreatePipelineVariant(pipeId);
                ASSERT_TRUE(pipe.IsValid()) << "Media.Raymarch pipeline invalid";
                auto ds = dev->CreateDescriptorSet(dsDesc);
                ASSERT_TRUE(ds.IsValid()) << "Media.Raymarch ds invalid";
                Rendering::DescriptorSetUpdate tlasUpd{};
                tlasUpd.binding = 0u;
                tlasUpd.type = Rendering::DescriptorType::AccelerationStructure;
                tlasUpd.accelerationStructures = {tlas};
                dev->UpdateDescriptorSet(ds, tlasUpd);
                dev->UpdateCombinedImageSamplers(ds, 1u, std::vector<Rendering::TextureHandle>{ctx.GetTexture(rgDepth)},
                                                 std::vector<Rendering::SamplerHandle>{pointClamp});
                dev->UpdateCombinedImageSamplers(ds, 2u, std::vector<Rendering::TextureHandle>{ctx.GetTexture(rgNr)},
                                                 std::vector<Rendering::SamplerHandle>{pointClamp});
                dev->UpdateCombinedImageSamplers(ds, 3u, std::vector<Rendering::TextureHandle>{ctx.GetTexture(rgEnv)},
                                                 std::vector<Rendering::SamplerHandle>{linearClamp});
                dev->UpdateStorageImageBinding(ds, 4u, ctx.GetTexture(rgRad));
                dev->UpdateStorageImageBinding(ds, 5u, ctx.GetTexture(rgHit));

                ctx.Cmd->SetPipeline(pipe);
                ctx.Cmd->SetPushConstants(pc);
                ctx.Cmd->BindDescriptorSet(0u, ds, pipe);
                ctx.Cmd->Dispatch((kSize + 7u) / 8u, (kSize + 7u) / 8u, 1u);
            });

        frame.AddPass(
            "RtRefl.Readback", Rendering::PassPhase::kFinalize,
            [&](RG::RGPassBuilder& p)
            {
                p.Read(rgRad, RG::RGTextureRead::CopySrc);
                p.Read(rgHit, RG::RGTextureRead::CopySrc);
                p.PreventCulling();
            },
            [rgRad, rgHit, radReadback, hitReadback](RG::RGContext& ctx)
            {
                ctx.Cmd->CopyTextureSubresourceToBuffer(ctx.GetTexture(rgRad), 0u, 0u, radReadback, kSize, kSize);
                ctx.Cmd->CopyTextureSubresourceToBuffer(ctx.GetTexture(rgHit), 0u, 0u, hitReadback, kSize, kSize);
            });

        frame.Execute();
        device->WaitForIdle();

        const auto* radPacked = static_cast<const uint64_t*>(device->MapBuffer(radReadback));
        const auto* hitPacked = static_cast<const uint64_t*>(device->MapBuffer(hitReadback));
        ASSERT_NE(radPacked, nullptr);
        ASSERT_NE(hitPacked, nullptr);

        const Mathematics::Vector4 mirrorRad = UnpackHalf4At(radPacked, kSize, 8u, 8u);
        const Mathematics::Vector4 mirrorHit = UnpackHalf4At(hitPacked, kSize, 8u, 8u);
        const Mathematics::Vector4 fallbackRad = UnpackHalf4At(radPacked, kSize, 0u, 0u);
        EXPECT_NEAR(mirrorRad.w, 1.0f, 0.05f);
        EXPECT_TRUE(std::isfinite(mirrorRad.x) && mirrorRad.x > 0.01f);
        EXPECT_GT(mirrorHit.w, 1.0f);
        EXPECT_NEAR(mirrorHit.y, 2.0f, 0.25f);
        EXPECT_NEAR(fallbackRad.w, 0.4f, 0.05f);

        device->UnmapBuffer(radReadback);
        device->UnmapBuffer(hitReadback);
    }

    EXPECT_EQ(device->GetValidationStats().ErrorCount, 0u);
    device->DestroyBuffer(hitReadback);
    device->DestroyBuffer(radReadback);
    device->DestroySampler(linearClamp);
    device->DestroySampler(pointClamp);
    device->DestroyTexture(envTex);
    device->DestroyTexture(nrTex);
    device->DestroyTexture(depthTex);
    backend->ReleaseTlasSlot(tlas);
    backend->DestroyBlas(blas);
    device->DestroyBuffer(instBuf);
    device->DestroyBuffer(ibDev);
    device->DestroyBuffer(vbDev);
    device->Shutdown();
}

} // namespace
