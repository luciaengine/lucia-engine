#include "Mathematics/Interpolation.h"
#include "Mathematics/Matrix4x4.h"
#include "Mathematics/MatrixOps.h"
#include "Mathematics/Octahedral.h"
#include "Mathematics/Vector2.h"
#include "Mathematics/Vector3.h"
#include "Mathematics/Vector4.h"
#include "Rendering/Core/AccelerationStructure.h"
#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/PassPhase.h"
#include "Rendering/Core/ViewParamsLayout.h"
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
    Mathematics::Vector4 CameraPosWS{0.0f, 0.0f, 0.0f, 0.0f};
    uint32_t ShDegree = 0u;
    uint32_t RegionCount = 0u;
    uint32_t RegionBaseIndex = 0u;
    uint32_t MaxProjectedCount = 0u;
    Mathematics::Vector4 RenderOriginWS{0.0f, 0.0f, 0.0f, 0.0f};
    Mathematics::Vector4 WdfSunDirAndTanAngle{0.0f, 1.0f, 0.0f, 0.06f};
    Mathematics::Vector4 WdfParams{0.0f, 0.0f, 24.0f, 48.0f};
    Mathematics::Vector4 SunColorAndRim{1.0f, 0.96f, 0.88f, 0.0f};
    Mathematics::Vector4 FogColorAndDensity{0.55f, 0.60f, 0.65f, 0.0f};
    Mathematics::Vector4 FogHeightParams{25.0f, 220.0f, 0.0f, 40.0f};
};
static_assert(sizeof(SplatProjectParamsUBO) == 272u, "Must match SplatProjectParams in splat_project.comp");

struct SplatIndirectArgsGPU
{
    uint32_t VertexCount = 4u;
    uint32_t InstanceCount = 0u;
    uint32_t FirstVertex = 0u;
    uint32_t FirstInstance = 0u;
    uint32_t SortGroupsX = 0u;
    uint32_t SortGroupsY = 1u;
    uint32_t SortGroupsZ = 1u;
    uint32_t VisibleCount = 0u;
    uint32_t ScanGroupsX = 0u;
    uint32_t ScanGroupsY = 1u;
    uint32_t ScanGroupsZ = 1u;
    uint32_t TotalHistEntries = 0u;
};
static_assert(sizeof(SplatIndirectArgsGPU) == 48u, "Must match SplatIndirectArgs in splat_common.glsl");

struct SplatModifierParamsUBO
{
    Mathematics::Matrix4x4 WorldMatrix{glm::mat4(1.0f)};
    float TimeSeconds = 0.0f;
    float DeltaTimeSeconds = 0.0f;
    uint32_t SplatCount = 0u;
    uint32_t Seed = 1337u;
    Mathematics::Vector4 WindVelocityAndStrength{0.82f, 0.0f, 0.57f, 1.0f};
    Mathematics::Vector4 WindGustParams{0.35f, 0.5f, 70.0f, 1.0f};
    Mathematics::Vector4 SunDirAndIntensity{0.0f, 0.16f, 0.987f, 1.0f};
    Mathematics::Vector4 SunColorAndRim{1.0f, 0.96f, 0.88f, 1.0f};
    Mathematics::Vector4 CameraPosAndFog{0.0f, 0.0f, 0.0f, 1.0f};
    Mathematics::Vector4 CustomParams{1.0f, 1.0f, 0.0f, 0.0f};
};
static_assert(sizeof(SplatModifierParamsUBO) == 176u, "Must match SplatModifierParams in splat_gen/mod shaders");

struct SplatRadixPC
{
    uint32_t ShiftBits = 0u;
};
static_assert(sizeof(SplatRadixPC) == 4u, "Must match SplatRadixPC in splat_radix_*.comp");

struct SplatPreparePC
{
    uint32_t MaxProjectedCount = 0u;
};
static_assert(sizeof(SplatPreparePC) == 4u, "Must match SplatPreparePC in splat_prepare_indirect.comp");

struct SplatSortPC
{
    uint32_t j = 1u;
    uint32_t k = 2u;
    uint32_t paddedCount = 2u;
    uint32_t rawCount = 0u;
};
static_assert(sizeof(SplatSortPC) == 16u, "Must match SplatSortPC in splat_sort.comp");

struct SplatRenderPC
{
    Mathematics::Vector2 ViewportSize;
};
static_assert(sizeof(SplatRenderPC) == 8u, "Must match SplatRenderPC in splat_render.vert/.frag");

struct WorldSpaceUIParamsUBO
{
    Mathematics::Matrix4x4 ViewProjRel;
    Mathematics::Vector4 CenterRelWidth;
    Mathematics::Vector4 RightHeight;
    Mathematics::Vector4 UpLit;
    Mathematics::Vector4 TintOpacity;
    Mathematics::Vector4 ViewportSizePad;
};
static_assert(sizeof(WorldSpaceUIParamsUBO) == 144u,
              "Must match WorldSpaceUIParams in world_space_ui.vert/.frag");

struct RtInstanceMaterialGPU
{
    Mathematics::Vector3 Albedo;
    uint32_t TransmissionArgb;
    Mathematics::Vector4 EmissiveMetallic;
};
static_assert(sizeof(RtInstanceMaterialGPU) == 32u,
              "Must match RtInstanceMaterialGPU in rt_reflections_trace.comp");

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
    Mathematics::Vector4 SunDirMaxDist;
    Mathematics::Vector4 SunColorRayBias;
    float RoughnessCutoff;
    float EdgeFade;
    uint32_t FrameIndex;
    uint32_t PolishedOnly;
    Mathematics::Vector4 ViewportRect;
};
static_assert(sizeof(RtReflectPC) == 64u, "Must match RtReflectPC in rt_reflections_trace.comp");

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
    const std::vector<uint8_t> sortSpv = ReadSpirvFile("splat_sort.comp.spv");
    const std::vector<uint8_t> vertSpv = ReadSpirvFile("splat_render.vert.spv");
    const std::vector<uint8_t> fragSpv = ReadSpirvFile("splat_render.frag.spv");
    ASSERT_FALSE(compSpv.empty());
    ASSERT_FALSE(sortSpv.empty());
    ASSERT_FALSE(vertSpv.empty());
    ASSERT_FALSE(fragSpv.empty());

    constexpr uint32_t kSize = 64u;
    constexpr uint32_t kRawCount = 3u;
    constexpr uint32_t kPaddedCount = 4u;

    const Rendering::BufferHandle readback =
        device->CreateReadbackBuffer(static_cast<size_t>(kSize) * kSize * sizeof(Mathematics::Vector4), "Splat.Read");
    ASSERT_TRUE(readback.IsValid());

    const Mathematics::Matrix4x4 view = Mathematics::MakeLookAtLH(
        Mathematics::Vector3{0.0f, 0.0f, 0.0f}, Mathematics::Vector3{0.0f, 0.0f, 1.0f},
        Mathematics::Vector3{0.0f, 1.0f, 0.0f});
    const Mathematics::Matrix4x4 proj =
        Mathematics::Matrix4x4::PerspectiveReverseZ(1.04719755f, 1.0f, 0.1f, 100.0f);

    // Reverse-Z depth map: left/center = far (0.0), right half (x >= 44) = near occluder (0.95).
    std::vector<float> sceneDepthPixels(static_cast<size_t>(kSize) * kSize, 0.0f);
    for (uint32_t y = 0; y < kSize; ++y)
    {
        for (uint32_t x = 44u; x < kSize; ++x)
            sceneDepthPixels[static_cast<size_t>(y) * kSize + x] = 0.95f;
    }
    const Rendering::TextureHandle depthTex = UploadTexture2D(
        *device, kSize, kSize, Rendering::TextureFormat::R32_FLOAT, sceneDepthPixels.data(),
        sceneDepthPixels.size() * sizeof(float), "Splat.SceneDepth");
    const Rendering::SamplerHandle pointClamp =
        device->CreateSampler(Rendering::SamplerDesc::PointClamp("Splat.PointClamp"));
    ASSERT_TRUE(depthTex.IsValid() && pointClamp.IsValid());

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
            MakeBinding(3u, Rendering::DescriptorType::StorageBuffer, Rendering::kShaderStageCompute, "InShRest"),
            MakeBinding(4u, Rendering::DescriptorType::StorageBuffer, Rendering::kShaderStageCompute, "InRegions"),
            MakeBinding(5u, Rendering::DescriptorType::StorageBuffer, Rendering::kShaderStageCompute, "WdfCascades"),
            MakeBinding(6u, Rendering::DescriptorType::StorageBuffer, Rendering::kShaderStageCompute, "WorldDF"),
            MakeBinding(7u, Rendering::DescriptorType::StorageBuffer, Rendering::kShaderStageCompute, "Counter"),
            MakeBinding(8u, Rendering::DescriptorType::StorageBuffer, Rendering::kShaderStageCompute, "OutSortKeys"),
            MakeBinding(9u, Rendering::DescriptorType::StorageBuffer, Rendering::kShaderStageCompute, "OutSortedIdx"),
        };
        Rendering::ComputePipelineDesc cpd{};
        cpd.ComputeShader = std::make_shared<const std::vector<uint8_t>>(compSpv);
        cpd.DescriptorSetLayouts.push_back(device->InternDescriptorSetLayout(projLayout));
        cpd.DebugName = "SplatTest.Project";
        const Rendering::ComputePipelineId projPipeId = device->InternComputePipeline(std::move(cpd));

        Rendering::DescriptorSetLayoutDesc sortLayout{};
        sortLayout.debugName = "SplatTest.Sort.Set0";
        sortLayout.bindings = {
            MakeBinding(0u, Rendering::DescriptorType::StorageBuffer, Rendering::kShaderStageCompute,
                        "ProjectedSplats"),
            MakeBinding(1u, Rendering::DescriptorType::StorageBuffer, Rendering::kShaderStageCompute, "SortedIndices"),
        };
        Rendering::ComputePipelineDesc spd{};
        spd.ComputeShader = std::make_shared<const std::vector<uint8_t>>(sortSpv);
        spd.DescriptorSetLayouts.push_back(device->InternDescriptorSetLayout(sortLayout));
        spd.PushConstants.Size = sizeof(SplatSortPC);
        spd.PushConstants.StageMask = Rendering::kShaderStageCompute;
        spd.DebugName = "SplatTest.Sort";
        const Rendering::ComputePipelineId sortPipeId = device->InternComputePipeline(std::move(spd));

        Rendering::DescriptorSetLayoutDesc renderLayout{};
        renderLayout.debugName = "SplatTest.Render.Set0";
        renderLayout.bindings = {
            MakeBinding(0u, Rendering::DescriptorType::StorageBuffer, Rendering::kShaderStageVertex, "ProjectedSplats"),
            MakeBinding(1u, Rendering::DescriptorType::StorageBuffer, Rendering::kShaderStageVertex, "SortedIndices"),
            MakeBinding(2u, Rendering::DescriptorType::CombinedImageSampler, Rendering::kShaderStageFragment,
                        "uSceneDepth", true),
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
        gpd.PushConstants.StageMask = Rendering::kShaderStageVertex | Rendering::kShaderStageFragment;
        gpd.DebugName = "SplatTest.Render";
        const Rendering::GraphicsPipelineId renderPipeId = device->InternGraphicsPipeline(std::move(gpd));

        const size_t rawBytes = kRawCount * sizeof(GaussianRawGPU);
        const size_t shRestBytes = kRawCount * 12u * sizeof(Mathematics::Vector4);
        const size_t projBytes = kRawCount * sizeof(ProjectedSplatGPU);
        const size_t sortBytes = kPaddedCount * sizeof(uint32_t);
        const auto rawUpload = frame.AllocUpload(rawBytes, 16u);
        const auto shRestUpload = frame.AllocUpload(shRestBytes, 16u);
        const auto sortUpload = frame.AllocUpload(sortBytes, 16u);
        ASSERT_TRUE(rawUpload.Valid());
        ASSERT_TRUE(shRestUpload.Valid());
        ASSERT_TRUE(sortUpload.Valid());
        std::memset(shRestUpload.Ptr, 0, shRestBytes);

        auto* splats = static_cast<GaussianRawGPU*>(rawUpload.Ptr);
        // Intentionally reversed input order: index 0 is NEAR RED (z = 4), index 1 is FAR GREEN (z = 8).
        // Without GPU bitonic sort, far green would paint OVER near red; sorted back-to-front gives RED.
        splats[0].PosOpacity = Mathematics::Vector4{0.0f, 0.0f, 4.0f, 0.92f};
        splats[0].ScalePad = Mathematics::Vector4{0.35f, 0.35f, 0.35f, 0.0f};
        splats[0].RotQuat = Mathematics::Vector4{1.0f, 0.0f, 0.0f, 0.0f};
        splats[0].ShDcPad = Mathematics::Vector4{1.77245385f, -1.77245385f, -1.77245385f, 0.0f};

        splats[1].PosOpacity = Mathematics::Vector4{0.0f, 0.0f, 8.0f, 0.92f};
        splats[1].ScalePad = Mathematics::Vector4{0.70f, 0.70f, 0.70f, 0.0f};
        splats[1].RotQuat = Mathematics::Vector4{1.0f, 0.0f, 0.0f, 0.0f};
        splats[1].ShDcPad = Mathematics::Vector4{-1.77245385f, 1.77245385f, -1.77245385f, 0.0f};

        // Index 2: right-side BLUE splat at z = 6 (Reverse-Z ~ 0.015), occluded by foreground scene depth 0.95.
        splats[2].PosOpacity = Mathematics::Vector4{2.2f, 0.0f, 6.0f, 0.95f};
        splats[2].ScalePad = Mathematics::Vector4{0.45f, 0.45f, 0.45f, 0.0f};
        splats[2].RotQuat = Mathematics::Vector4{1.0f, 0.0f, 0.0f, 0.0f};
        splats[2].ShDcPad = Mathematics::Vector4{-1.77245385f, -1.77245385f, 1.77245385f, 0.0f};

        auto* sortInit = static_cast<uint32_t*>(sortUpload.Ptr);
        for (uint32_t i = 0u; i < kPaddedCount; ++i)
            sortInit[i] = i;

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
            makeStorageDesc(rawBytes, sizeof(GaussianRawGPU),
                            static_cast<uint32_t>(Rendering::BufferUsage::TransferDst), "Splat.Raw"));
        const auto shRestBuf = frame.CreateBuffer(
            "Splat.ShRest",
            makeStorageDesc(shRestBytes, sizeof(Mathematics::Vector4),
                            static_cast<uint32_t>(Rendering::BufferUsage::TransferDst), "Splat.ShRest"));
        const auto projBuf = frame.CreateBuffer(
            "Splat.Proj", makeStorageDesc(projBytes, sizeof(ProjectedSplatGPU), 0u, "Splat.Proj"));
        const auto sortBuf = frame.CreateBuffer(
            "Splat.Sort",
            makeStorageDesc(sortBytes, sizeof(uint32_t),
                            static_cast<uint32_t>(Rendering::BufferUsage::TransferDst), "Splat.Sort"));
        const auto dummyBuf = frame.CreateBuffer(
            "Splat.Dummy", makeStorageDesc(64u, sizeof(uint32_t), 0u, "Splat.Dummy"));
        const auto keysBuf = frame.CreateBuffer(
            "Splat.Keys", makeStorageDesc(sortBytes, sizeof(uint32_t), 0u, "Splat.Keys"));
        const auto outIdxBuf = frame.CreateBuffer(
            "Splat.OutIdx", makeStorageDesc(sortBytes, sizeof(uint32_t), 0u, "Splat.OutIdx"));

        const RG::RGTexture rgDepth = frame.ImportExternalTexture(
            "Splat.SceneDepth", depthTex, Rendering::ResourceState::ShaderResource, Rendering::TextureFormat::R32_FLOAT);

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
                p.Write(shRestBuf, RG::RGBufferWrite::CopyDst);
                p.Write(sortBuf, RG::RGBufferWrite::CopyDst);
            },
            [rawUpload, shRestUpload, sortUpload, rawBuf, shRestBuf, sortBuf, rawBytes, shRestBytes,
             sortBytes](RG::RGContext& ctx)
            {
                ctx.Cmd->CopyBuffer(rawUpload.Buffer, ctx.GetBuffer(rawBuf), rawBytes, rawUpload.Offset, 0u);
                ctx.Cmd->CopyBuffer(shRestUpload.Buffer, ctx.GetBuffer(shRestBuf), shRestBytes, shRestUpload.Offset, 0u);
                ctx.Cmd->CopyBuffer(sortUpload.Buffer, ctx.GetBuffer(sortBuf), sortBytes, sortUpload.Offset, 0u);
            });

        const auto paramsUpload = frame.AllocUpload(sizeof(SplatProjectParamsUBO), 256u);
        ASSERT_TRUE(paramsUpload.Valid());
        auto* projPc = static_cast<SplatProjectParamsUBO*>(paramsUpload.Ptr);
        *projPc = SplatProjectParamsUBO{};
        projPc->ViewMatrix = view;
        projPc->ProjMatrix = proj;
        projPc->ViewportSize = Mathematics::Vector2{static_cast<float>(kSize), static_cast<float>(kSize)};
        projPc->NearZ = 0.1f;
        projPc->SplatCount = kRawCount;
        projPc->MaxProjectedCount = kRawCount;
        projPc->CameraPosWS = Mathematics::Vector4{0.0f, 0.0f, 0.0f, 0.0f};
        projPc->ShDegree = 0u;

        Rendering::DescriptorSetDesc projSetDesc{};
        projSetDesc.layout = projLayout;
        projSetDesc.transient = true;
        frame.AddComputePass(
            "Splat.Project", Rendering::PassPhase::kDefault,
            [&](RG::RGPassBuilder& p)
            {
                p.UsePipeline(projPipeId);
                p.Read(rawBuf, RG::RGBufferRead::Storage);
                p.Read(shRestBuf, RG::RGBufferRead::Storage);
                p.Write(projBuf, RG::RGBufferWrite::Storage);
                p.Write(dummyBuf, RG::RGBufferWrite::Storage);
                p.Write(keysBuf, RG::RGBufferWrite::Storage);
                p.Write(outIdxBuf, RG::RGBufferWrite::Storage);
            },
            [rawBuf, shRestBuf, projBuf, dummyBuf, keysBuf, outIdxBuf, rawBytes, shRestBytes, projBytes, sortBytes,
             projPipeId, projSetDesc, paramsUpload](RG::RGContext& ctx)
            {
                auto* dev = ctx.GetDevice();
                const auto pipe = ctx.GetOrCreatePipelineVariant(projPipeId);
                ASSERT_TRUE(pipe.IsValid()) << "Splat.Project pipeline invalid";
                auto ds = dev->CreateDescriptorSet(projSetDesc);
                ASSERT_TRUE(ds.IsValid()) << "Splat.Project ds invalid";
                dev->UpdateStorageBufferBinding(ds, 0u, ctx.GetBuffer(rawBuf), 0u, rawBytes);
                dev->UpdateStorageBufferBinding(ds, 1u, ctx.GetBuffer(projBuf), 0u, projBytes);
                dev->UpdateBufferBinding(ds, 2u, paramsUpload.Buffer, paramsUpload.Offset,
                                         sizeof(SplatProjectParamsUBO));
                dev->UpdateStorageBufferBinding(ds, 3u, ctx.GetBuffer(shRestBuf), 0u, shRestBytes);
                dev->UpdateStorageBufferBinding(ds, 4u, ctx.GetBuffer(dummyBuf), 0u, 64u);
                dev->UpdateStorageBufferBinding(ds, 5u, ctx.GetBuffer(dummyBuf), 0u, 64u);
                dev->UpdateStorageBufferBinding(ds, 6u, ctx.GetBuffer(dummyBuf), 0u, 64u);
                dev->UpdateStorageBufferBinding(ds, 7u, ctx.GetBuffer(dummyBuf), 0u, 64u);
                dev->UpdateStorageBufferBinding(ds, 8u, ctx.GetBuffer(keysBuf), 0u, sortBytes);
                dev->UpdateStorageBufferBinding(ds, 9u, ctx.GetBuffer(outIdxBuf), 0u, sortBytes);
                ctx.Cmd->SetPipeline(pipe);
                ctx.Cmd->BindDescriptorSet(0u, ds, pipe);
                ctx.Cmd->Dispatch(1u, 1u, 1u);
            });

        Rendering::DescriptorSetDesc sortSetDesc{};
        sortSetDesc.layout = sortLayout;
        sortSetDesc.transient = true;
        frame.AddComputePass(
            "Splat.Sort", Rendering::PassPhase::kDefault,
            [&](RG::RGPassBuilder& p)
            {
                p.UsePipeline(sortPipeId);
                p.Read(projBuf, RG::RGBufferRead::Storage);
                p.Write(sortBuf, RG::RGBufferWrite::Storage);
            },
            [projBuf, sortBuf, projBytes, sortBytes, sortPipeId, sortSetDesc](RG::RGContext& ctx)
            {
                auto* dev = ctx.GetDevice();
                const auto pipe = ctx.GetOrCreatePipelineVariant(sortPipeId);
                ASSERT_TRUE(pipe.IsValid()) << "Splat.Sort pipeline invalid";
                auto ds = dev->CreateDescriptorSet(sortSetDesc);
                ASSERT_TRUE(ds.IsValid()) << "Splat.Sort ds invalid";
                const Rendering::BufferHandle sortHw = ctx.GetBuffer(sortBuf);
                dev->UpdateStorageBufferBinding(ds, 0u, ctx.GetBuffer(projBuf), 0u, projBytes);
                dev->UpdateStorageBufferBinding(ds, 1u, sortHw, 0u, sortBytes);
                ctx.Cmd->SetPipeline(pipe);
                ctx.Cmd->BindDescriptorSet(0u, ds, pipe);
                for (uint32_t k = 2u; k <= kPaddedCount; k <<= 1u)
                {
                    for (uint32_t j = k >> 1u; j >= 1u; j >>= 1u)
                    {
                        const SplatSortPC spc{j, k, kPaddedCount, kRawCount};
                        ctx.Cmd->SetPushConstants(spc);
                        ctx.Cmd->Dispatch(1u, 1u, 1u);
                        ctx.Cmd->Barrier(Rendering::ResourceBarrier::CreateBufferBarrier(
                            sortHw, Rendering::ResourceState::UnorderedAccess,
                            Rendering::ResourceState::UnorderedAccess));
                    }
                }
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
                p.Read(rgDepth, RG::RGTextureRead::Sampled);
                RG::RGAttachmentOps ops{};
                ops.Load = RG::RGLoadOp::Clear;
                ops.Store = RG::RGStoreOp::Store;
                ops.Clear = RG::RGClearValue{ColorLinear{0.0f, 0.0f, 0.0f, 0.0f}};
                p.AttachColor(0u, target, ops);
            },
            [projBuf, sortBuf, rgDepth, projBytes, sortBytes, renderPipeId, renderSetDesc, pointClamp, renderPc](
                RG::RGContext& ctx)
            {
                auto* dev = ctx.GetDevice();
                const auto pipe = ctx.GetOrCreatePipelineVariant(renderPipeId);
                ASSERT_TRUE(pipe.IsValid()) << "Splat.Draw pipeline invalid";
                auto ds = dev->CreateDescriptorSet(renderSetDesc);
                ASSERT_TRUE(ds.IsValid()) << "Splat.Draw ds invalid";
                dev->UpdateStorageBufferBinding(ds, 0u, ctx.GetBuffer(projBuf), 0u, projBytes);
                dev->UpdateStorageBufferBinding(ds, 1u, ctx.GetBuffer(sortBuf), 0u, sortBytes);
                dev->UpdateCombinedImageSamplers(ds, 2u, std::vector<Rendering::TextureHandle>{ctx.GetTexture(rgDepth)},
                                                 std::vector<Rendering::SamplerHandle>{pointClamp});
                ctx.Cmd->SetViewport(0.0f, 0.0f, static_cast<float>(kSize), static_cast<float>(kSize));
                ctx.Cmd->SetScissor(0, 0, kSize, kSize);
                ctx.Cmd->SetPipeline(pipe);
                ctx.Cmd->SetPushConstants(renderPc);
                ctx.Cmd->BindDescriptorSet(0u, ds, pipe);
                ctx.Cmd->Draw(4u, kRawCount, 0u, 0u);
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
        const Mathematics::Vector4 occludedRight = pixels[32u * kSize + 54u];
        const Mathematics::Vector4 corner = pixels[0u];
        // Center pixel: near red splat (drawn after far green thanks to bitonic sort) dominates green!
        EXPECT_GT(center.x, 0.65f);
        EXPECT_LT(center.y, 0.15f);
        EXPECT_GT(center.w, 0.80f);
        // Right pixel: blue splat discarded by Reverse-Z scene depth occluder (0.95).
        EXPECT_LT(occludedRight.w, 0.05f);
        EXPECT_LT(corner.w, 0.05f);
        device->UnmapBuffer(readback);
    }

    EXPECT_EQ(device->GetValidationStats().ErrorCount, 0u);
    device->DestroySampler(pointClamp);
    device->DestroyTexture(depthTex);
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
    ASSERT_TRUE(backend->PrepareTlas(tlas, 2u));

    Rendering::TlasInstanceData inst{};
    inst.Transform[0] = inst.Transform[5] = inst.Transform[10] = 1.0f;
    inst.CustomIndexAndMask = (0xFFu << 24);
    inst.SbtOffsetAndFlags =
        (Rendering::kTlasInstanceFlagTriangleFacingCullDisable | Rendering::kTlasInstanceFlagForceOpaque) << 24;
    inst.BlasAddress = backend->GetBlasDeviceAddress(blas);
    Rendering::BufferDesc instDesc{};
    // A tinted pane covers the left half, one unit below the emitter.
    // The screen depth there contains neither surface.
    Rendering::TlasInstanceData instances[2]{inst, inst};
    instances[0].Transform[0] = 0.375f; // Leave sky beyond the edge of the emitter.
    instances[1].Transform[3] = -8.0f;
    instances[1].Transform[7] = -1.0f;
    instances[1].CustomIndexAndMask = (2u << 24) | 1u;
    instDesc.size = sizeof(instances);
    instDesc.usage = buildInput;
    instDesc.memoryUsage = Rendering::BufferMemoryUsage::Upload;
    instDesc.debugName = "RtRefl.Inst";
    const Rendering::BufferHandle instBuf = device->CreateBuffer(instDesc);
    ASSERT_TRUE(instBuf.IsValid());
    device->UpdateBuffer(instBuf, 0u, sizeof(instances), instances);

    {
        auto buildCl = device->CreateCommandList(Rendering::IDevice::QueueType::Graphics);
        buildCl->Begin();
        backend->RecordPreBuildBarrier(*buildCl);
        backend->RecordBlasBuild(*buildCl, blas, geom);
        backend->RecordTlasBuild(*buildCl, tlas, instBuf, 0u, 2u);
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
    // Match the forward pass. Alpha is planar coverage and stays zero on both surfaces.
    const auto oct = Mathematics::OctahedralEncode(nMirror);
    const glm::vec4 encodedMirror(oct.x, oct.y, 0.02f, 0.0f);
    const glm::vec4 encodedRough(oct.x, oct.y, 0.90f, 0.0f);

    std::vector<float> depthPixels(static_cast<size_t>(kSize) * kSize, depth5);
    // The projected ceiling lands in row 2 around z=4.91. Other rows contain the receiver.
    for (uint32_t x = 0; x < kSize; ++x)
        depthPixels[2 * kSize + x] = ComputeReverseZDepthAtViewZ(proj, 4.91f);
    std::vector<uint64_t> normalRoughPixels(static_cast<size_t>(kSize) * kSize, glm::packHalf4x16(encodedMirror));
    normalRoughPixels[0u] = glm::packHalf4x16(encodedRough);
    // Reflect down, away from the ceiling. This ray observes the environment.
    const auto down = Mathematics::OctahedralEncode(Mathematics::Vector3{0.0f, -1.0f, -1.0f}.Normalize());
    normalRoughPixels[8 * kSize + 7] = glm::packHalf4x16(glm::vec4(down.x, down.y, 0.02f, 0.0f));
    // A bright receiver borders the dark ceiling. Only ceiling texels can
    // contribute to its reflection, including the red gradient along row 2.
    std::vector<uint64_t> envPixels(static_cast<size_t>(kSize) * kSize,
                                    glm::packHalf4x16(glm::vec4(0.0f, 4.0f, 0.0f, 1.0f)));
    for (uint32_t x = 0; x < kSize; ++x)
        envPixels[2 * kSize + x] = glm::packHalf4x16(glm::vec4(float(x) / kSize, 0.18f, 0.08f, 1.0f));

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
                        "uSceneColor", true),
            MakeBinding(4u, Rendering::DescriptorType::StorageImage, Rendering::kShaderStageCompute, "uRadianceOut"),
            MakeBinding(5u, Rendering::DescriptorType::StorageImage, Rendering::kShaderStageCompute, "uHitDataOut"),
            MakeBinding(6u, Rendering::DescriptorType::StorageBuffer, Rendering::kShaderStageCompute,
                        "RtMaterialTable"),
            MakeBinding(7u, Rendering::DescriptorType::UniformBuffer, Rendering::kShaderStageCompute, "ViewParams"),
            MakeBinding(8u, Rendering::DescriptorType::StorageBuffer, Rendering::kShaderStageCompute, "uExposure"),
            MakeBinding(9u, Rendering::DescriptorType::CombinedImageSampler, Rendering::kShaderStageCompute, "uBlueNoise"),
            MakeBinding(10u, Rendering::DescriptorType::CombinedImageSampler, Rendering::kShaderStageCompute,
                        "uSpecularRadiance"),
        };
        Rendering::ComputePipelineDesc cpd{};
        cpd.ComputeShader = std::make_shared<const std::vector<uint8_t>>(compSpv);
        cpd.DescriptorSetLayouts.push_back(device->InternDescriptorSetLayout(layout));
        cpd.PushConstants.Size = sizeof(RtReflectPC);
        cpd.PushConstants.StageMask = Rendering::kShaderStageCompute;
        cpd.DebugName = "RtReflTest.Trace";
        const Rendering::ComputePipelineId pipeId = device->InternComputePipeline(std::move(cpd));

        constexpr size_t kMaterialBytes = 2 * sizeof(RtInstanceMaterialGPU);
        const auto matUpload = frame.AllocUpload(kMaterialBytes, 16u);
        ASSERT_TRUE(matUpload.Valid());
        auto* matRow = static_cast<RtInstanceMaterialGPU*>(matUpload.Ptr);
        matRow->Albedo = Mathematics::Vector3{0.10f, 0.92f, 0.18f};
        matRow->TransmissionArgb = 0u;
        matRow->EmissiveMetallic = Mathematics::Vector4{0.25f, 0.90f, 0.10f, 0.25f};
        matRow[1] = {};
        // Linear ARGB, full transmission, half red, quarter green, full blue.
        matRow[1].TransmissionArgb = 0xFF8040FFu;
        Rendering::BufferDesc matBd{};
        matBd.size = kMaterialBytes;
        matBd.stride = sizeof(RtInstanceMaterialGPU);
        matBd.usage = static_cast<uint32_t>(Rendering::BufferUsage::Storage | Rendering::BufferUsage::TransferDst);
        matBd.memoryUsage = Rendering::BufferMemoryUsage::DeviceLocal;
        matBd.debugName = "RtRefl.MatTable";
        const auto matBuf = frame.CreateBuffer("RtRefl.MatTable", matBd);

        frame.AddPass(
            "RtRefl.MatUpload", Rendering::PassPhase::kDefault,
            [&](RG::RGPassBuilder& p) { p.Write(matBuf, RG::RGBufferWrite::CopyDst); },
            [matUpload, matBuf](RG::RGContext& ctx)
            {
                ctx.Cmd->CopyBuffer(matUpload.Buffer, ctx.GetBuffer(matBuf), kMaterialBytes,
                                    matUpload.Offset, 0u);
            });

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
        pc.ViewportRect = Mathematics::Vector4{0.0f, 0.0f, 1.0f, 1.0f};
        pc.RoughnessCutoff = 0.45f;
        const auto vp = frame.AllocUpload(sizeof(Rendering::ViewParamsUBO), 256u);
        const auto exposure = frame.AllocUpload(16u, 256u);
        ASSERT_TRUE(vp.Valid() && exposure.Valid());
        Rendering::ViewParamsUBO params{};
        std::memcpy(params.ge_proj, proj.Data(), sizeof(params.ge_proj));
        std::memcpy(params.ge_invProj, Mathematics::Inverse(proj).Data(), sizeof(params.ge_invProj));
        std::memcpy(params.ge_invViewRel, Mathematics::Inverse(view).Data(), sizeof(params.ge_invViewRel));
        std::memcpy(vp.Ptr, &params, sizeof(params));
        std::memset(exposure.Ptr, 0, 16u);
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
                p.Read(matBuf, RG::RGBufferRead::Storage);
                p.Write(rgRad, RG::RGTextureWrite::Storage);
                p.Write(rgHit, RG::RGTextureWrite::Storage);
            },
            [rgDepth, rgNr, rgEnv, rgRad, rgHit, matBuf, tlas, pipeId, dsDesc, pointClamp, linearClamp, pc, vp, exposure](
                RG::RGContext& ctx)
            {
                auto* dev = ctx.GetDevice();
                const auto pipe = ctx.GetOrCreatePipelineVariant(pipeId);
                ASSERT_TRUE(pipe.IsValid()) << "RtRefl.Trace pipeline invalid";
                auto ds = dev->CreateDescriptorSet(dsDesc);
                ASSERT_TRUE(ds.IsValid()) << "RtRefl.Trace ds invalid";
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
                dev->UpdateStorageBufferBinding(ds, 6u, ctx.GetBuffer(matBuf), 0u, kMaterialBytes);

                dev->UpdateBufferBinding(ds, 7u, vp.Buffer, vp.Offset, sizeof(Rendering::ViewParamsUBO));
                dev->UpdateStorageBufferBinding(ds, 8u, exposure.Buffer, exposure.Offset, 16u);
                dev->UpdateCombinedImageSamplers(ds, 9u, std::vector<Rendering::TextureHandle>{ctx.GetTexture(rgEnv)},
                                                 std::vector<Rendering::SamplerHandle>{pointClamp});
                dev->UpdateCombinedImageSamplers(ds, 10u, std::vector<Rendering::TextureHandle>{ctx.GetTexture(rgEnv)},
                                                 std::vector<Rendering::SamplerHandle>{pointClamp});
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
        EXPECT_NEAR(mirrorRad.x, mirrorHit.x - 0.5f / kSize, 0.001f);
        EXPECT_NEAR(mirrorRad.y, 0.18f, 0.001f);
        // Reprojection consumes hit UV, distance and confidence.
        EXPECT_NEAR(mirrorHit.x, 0.55f, 0.05f);
        EXPECT_NEAR(mirrorHit.y, 0.15f, 0.05f);
        EXPECT_NEAR(mirrorHit.z, 2.18f, 0.1f);
        EXPECT_NEAR(mirrorHit.w, 1.0f, 0.01f);
        EXPECT_FLOAT_EQ(fallbackRad.w, 0.0f);
        EXPECT_FLOAT_EQ(UnpackHalf4At(radPacked, kSize, 7u, 8u).w, -1.0f);

        // A ray from the row above reaches a different part of the ceiling.
        // No matching depth is present there, so it has no screen endpoint.
        const auto hiddenHit = UnpackHalf4At(hitPacked, kSize, 8u, 6u);
        EXPECT_LT(hiddenHit.x, 0.0f);
        EXPECT_LT(hiddenHit.y, 0.0f);
        EXPECT_GT(hiddenHit.z, 1.0f);
        EXPECT_FLOAT_EQ(hiddenHit.w, 1.0f);

        const auto throughGlass = UnpackHalf4At(radPacked, kSize, 4u, 10u);
        EXPECT_NEAR(throughGlass.x, 0.25f * 128.0f / 255.0f, 0.002f);
        EXPECT_NEAR(throughGlass.y, 0.90f * 64.0f / 255.0f, 0.002f);
        EXPECT_NEAR(throughGlass.z, 0.10f, 0.002f);
        EXPECT_GT(UnpackHalf4At(hitPacked, kSize, 4u, 10u).z, 2.5f);
        // The leftmost ray sees the same pane with only a green probe behind it.
        const auto tintedSky = UnpackHalf4At(radPacked, kSize, 0u, 10u);
        EXPECT_NEAR(tintedSky.y, 4.0f * 64.0f / 255.0f, 0.002f);
        EXPECT_FLOAT_EQ(tintedSky.w, 1.0f);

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

TEST(ThreeppGpuPixelTests, WorldSpaceUiQuadRendersAndOccludesWithReverseZDepth)
{
    std::unique_ptr<Rendering::IDevice> device = CreateHeadlessVulkanDevice();
    if (!device)
        GTEST_SKIP() << "No Vulkan device available";

    const std::vector<uint8_t> vertSpv = ReadSpirvFile("world_space_ui.vert.spv");
    const std::vector<uint8_t> fragSpv = ReadSpirvFile("world_space_ui.frag.spv");
    ASSERT_FALSE(vertSpv.empty());
    ASSERT_FALSE(fragSpv.empty());

    constexpr uint32_t kSize = 64u;
    std::vector<uint32_t> panelPixels(16u * 16u, 0xFFFFFF00u); // RGBA8 little-endian: R=0, G=255, B=255, A=255 (cyan)
    std::vector<float> sceneDepthPixels(static_cast<size_t>(kSize) * kSize, 0.0f);
    for (uint32_t y = 0; y < kSize; ++y)
    {
        for (uint32_t x = kSize / 2u; x < kSize; ++x)
            sceneDepthPixels[static_cast<size_t>(y) * kSize + x] = 0.95f;
    }

    const Rendering::TextureHandle panelTex = UploadTexture2D(
        *device, 16u, 16u, Rendering::TextureFormat::RGBA8_UNORM, panelPixels.data(),
        panelPixels.size() * sizeof(uint32_t), "WorldUI.Panel");
    const Rendering::TextureHandle depthTex = UploadTexture2D(
        *device, kSize, kSize, Rendering::TextureFormat::R32_FLOAT, sceneDepthPixels.data(),
        sceneDepthPixels.size() * sizeof(float), "WorldUI.Depth");
    const Rendering::SamplerHandle linearClamp =
        device->CreateSampler(Rendering::SamplerDesc::MaterialLinearClamp("WorldUI.Linear"));
    const Rendering::SamplerHandle pointClamp =
        device->CreateSampler(Rendering::SamplerDesc::PointClamp("WorldUI.Point"));
    const Rendering::BufferHandle readback =
        device->CreateReadbackBuffer(static_cast<size_t>(kSize) * kSize * sizeof(Mathematics::Vector4), "WorldUI.Read");
    ASSERT_TRUE(panelTex.IsValid() && depthTex.IsValid() && linearClamp.IsValid() && pointClamp.IsValid() &&
                readback.IsValid());

    {
        FramePools pools(device.get());
        RG::RGFrame frame(device.get(), &pools.Persistent, &pools.Transient, &pools.Ring);
        frame.BeginFrame(0u);

        Rendering::DescriptorSetLayoutDesc setLayout{};
        setLayout.debugName = "WorldUITest.Set0";
        setLayout.bindings = {
            MakeBinding(0u, Rendering::DescriptorType::UniformBuffer,
                        Rendering::kShaderStageVertex | Rendering::kShaderStageFragment, "WorldSpaceUIParams"),
            MakeBinding(1u, Rendering::DescriptorType::CombinedImageSampler, Rendering::kShaderStageFragment,
                        "uPanelTex", true),
            MakeBinding(2u, Rendering::DescriptorType::CombinedImageSampler, Rendering::kShaderStageFragment,
                        "uSceneDepth", true),
        };
        Rendering::GraphicsPipelineDesc gp{};
        gp.Kind = Rendering::GraphicsPipelineKind::VertexFragment;
        gp.VertexShader = std::make_shared<const std::vector<uint8_t>>(vertSpv);
        gp.PixelShader = std::make_shared<const std::vector<uint8_t>>(fragSpv);
        gp.DescriptorSetLayouts.push_back(device->InternDescriptorSetLayout(setLayout));
        gp.Topology = Rendering::PrimitiveTopology::TriangleStrip;
        gp.Rasterization.cullMode = Rendering::CullModeFlagBits::None;
        gp.DepthStencil.depthTestEnable = false;
        gp.DepthStencil.depthWriteEnable = false;
        Rendering::ColorBlendAttachmentState blend{};
        blend.blendEnable = true;
        blend.srcColorBlendFactor = Rendering::BlendFactor::SrcAlpha;
        blend.dstColorBlendFactor = Rendering::BlendFactor::OneMinusSrcAlpha;
        blend.colorBlendOp = Rendering::BlendOp::Add;
        blend.srcAlphaBlendFactor = Rendering::BlendFactor::One;
        blend.dstAlphaBlendFactor = Rendering::BlendFactor::OneMinusSrcAlpha;
        blend.alphaBlendOp = Rendering::BlendOp::Add;
        gp.ColorBlend.attachments = {blend};
        gp.DebugName = "WorldUITest.Draw";
        const Rendering::GraphicsPipelineId pipeId = device->InternGraphicsPipeline(std::move(gp));

        const RG::RGTexture rgPanel = frame.ImportExternalTexture(
            "WorldUI.Panel", panelTex, Rendering::ResourceState::ShaderResource,
            Rendering::TextureFormat::RGBA8_UNORM);
        const RG::RGTexture rgDepth = frame.ImportExternalTexture(
            "WorldUI.Depth", depthTex, Rendering::ResourceState::ShaderResource, Rendering::TextureFormat::R32_FLOAT);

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
        outDesc.debugName = "WorldUI.Color";
        const RG::RGTexture target = frame.CreateTexture("WorldUI.Color", outDesc);

        const Mathematics::Matrix4x4 view = Mathematics::MakeLookAtLH(
            Mathematics::Vector3{0.0f, 0.0f, 0.0f}, Mathematics::Vector3{0.0f, 0.0f, 1.0f},
            Mathematics::Vector3{0.0f, 1.0f, 0.0f});
        const Mathematics::Matrix4x4 proj =
            Mathematics::Matrix4x4::PerspectiveReverseZ(1.04719755f, 1.0f, 0.1f, 100.0f);

        const auto uboUpload = frame.AllocUpload(sizeof(WorldSpaceUIParamsUBO), 256u);
        ASSERT_TRUE(uboUpload.Valid());
        auto* ubo = static_cast<WorldSpaceUIParamsUBO*>(uboUpload.Ptr);
        ubo->ViewProjRel = proj * view;
        ubo->CenterRelWidth = Mathematics::Vector4{0.0f, 0.0f, 4.0f, 3.0f};
        ubo->RightHeight = Mathematics::Vector4{1.0f, 0.0f, 0.0f, 2.0f};
        ubo->UpLit = Mathematics::Vector4{0.0f, 1.0f, 0.0f, 0.0f};
        ubo->TintOpacity = Mathematics::Vector4{1.0f, 1.0f, 1.0f, 1.0f};
        ubo->ViewportSizePad =
            Mathematics::Vector4{static_cast<float>(kSize), static_cast<float>(kSize), 0.0f, 0.0f};

        Rendering::DescriptorSetDesc dsDesc{};
        dsDesc.layout = setLayout;
        dsDesc.transient = true;
        frame.AddPass(
            "WorldUI.Draw", Rendering::PassPhase::kDefault,
            [&](RG::RGPassBuilder& p)
            {
                p.UsePipeline(pipeId);
                p.Read(rgPanel, RG::RGTextureRead::Sampled);
                p.Read(rgDepth, RG::RGTextureRead::Sampled);
                RG::RGAttachmentOps ops{};
                ops.Load = RG::RGLoadOp::Clear;
                ops.Store = RG::RGStoreOp::Store;
                ops.Clear = RG::RGClearValue{ColorLinear{0.0f, 0.0f, 0.0f, 0.0f}};
                p.AttachColor(0u, target, ops);
            },
            [rgPanel, rgDepth, uboUpload, pipeId, dsDesc, linearClamp, pointClamp](RG::RGContext& ctx)
            {
                auto* dev = ctx.GetDevice();
                const auto pipe = ctx.GetOrCreatePipelineVariant(pipeId);
                ASSERT_TRUE(pipe.IsValid()) << "WorldUI.Draw pipeline invalid";
                auto ds = dev->CreateDescriptorSet(dsDesc);
                ASSERT_TRUE(ds.IsValid()) << "WorldUI.Draw ds invalid";
                dev->UpdateBufferBinding(ds, 0u, uboUpload.Buffer, uboUpload.Offset, sizeof(WorldSpaceUIParamsUBO));
                dev->UpdateCombinedImageSamplers(ds, 1u, std::vector<Rendering::TextureHandle>{ctx.GetTexture(rgPanel)},
                                                 std::vector<Rendering::SamplerHandle>{linearClamp});
                dev->UpdateCombinedImageSamplers(ds, 2u, std::vector<Rendering::TextureHandle>{ctx.GetTexture(rgDepth)},
                                                 std::vector<Rendering::SamplerHandle>{pointClamp});
                ctx.Cmd->SetViewport(0.0f, 0.0f, static_cast<float>(kSize), static_cast<float>(kSize));
                ctx.Cmd->SetScissor(0, 0, kSize, kSize);
                ctx.Cmd->SetPipeline(pipe);
                ctx.Cmd->BindDescriptorSet(0u, ds, pipe);
                ctx.Cmd->Draw(4u, 1u, 0u, 0u);
            });

        frame.AddPass(
            "WorldUI.Readback", Rendering::PassPhase::kFinalize,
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
        const Mathematics::Vector4 leftHit = pixels[32u * kSize + 24u];
        const Mathematics::Vector4 rightOccluded = pixels[32u * kSize + 40u];
        EXPECT_LT(leftHit.x, 0.05f);
        EXPECT_GT(leftHit.y, 0.90f);
        EXPECT_GT(leftHit.z, 0.90f);
        EXPECT_GT(leftHit.w, 0.90f);
        EXPECT_LT(rightOccluded.w, 0.05f);
        device->UnmapBuffer(readback);
    }

    EXPECT_EQ(device->GetValidationStats().ErrorCount, 0u);
    device->DestroyBuffer(readback);
    device->DestroySampler(pointClamp);
    device->DestroySampler(linearClamp);
    device->DestroyTexture(depthTex);
    device->DestroyTexture(panelTex);
    device->Shutdown();
}

TEST(ThreeppGpuPixelTests, GaussianSplattingEvaluatesShBandsViewDependently)
{
    auto device = CreateHeadlessVulkanDevice();
    if (!device)
        GTEST_SKIP() << "Headless Vulkan device unavailable";

    const std::vector<uint8_t> compSpv = ReadSpirvFile("splat_project.comp.spv");
    ASSERT_FALSE(compSpv.empty()) << "Missing splat_project.comp.spv";

    Rendering::DescriptorSetLayoutDesc projLayout{};
    projLayout.debugName = "SplatShTest.Set0";
    projLayout.bindings = {
        MakeBinding(0u, Rendering::DescriptorType::StorageBuffer, Rendering::kShaderStageCompute, "InGaussians"),
        MakeBinding(1u, Rendering::DescriptorType::StorageBuffer, Rendering::kShaderStageCompute, "OutProjected"),
        MakeBinding(2u, Rendering::DescriptorType::UniformBuffer, Rendering::kShaderStageCompute,
                    "SplatProjectParams"),
        MakeBinding(3u, Rendering::DescriptorType::StorageBuffer, Rendering::kShaderStageCompute, "InShRest"),
        MakeBinding(4u, Rendering::DescriptorType::StorageBuffer, Rendering::kShaderStageCompute, "InRegions"),
        MakeBinding(5u, Rendering::DescriptorType::StorageBuffer, Rendering::kShaderStageCompute, "WdfCascades"),
        MakeBinding(6u, Rendering::DescriptorType::StorageBuffer, Rendering::kShaderStageCompute, "WorldDF"),
        MakeBinding(7u, Rendering::DescriptorType::StorageBuffer, Rendering::kShaderStageCompute, "Counter"),
        MakeBinding(8u, Rendering::DescriptorType::StorageBuffer, Rendering::kShaderStageCompute, "OutSortKeys"),
        MakeBinding(9u, Rendering::DescriptorType::StorageBuffer, Rendering::kShaderStageCompute, "OutSortedIdx"),
    };
    Rendering::ComputePipelineDesc cpd{};
    cpd.ComputeShader = std::make_shared<const std::vector<uint8_t>>(compSpv);
    cpd.DescriptorSetLayouts.push_back(device->InternDescriptorSetLayout(projLayout));
    cpd.DebugName = "SplatShTest.Project";
    const Rendering::ComputePipelineId projPipeId = device->InternComputePipeline(std::move(cpd));

    auto runFromCameraZ = [&](float camZ) -> Mathematics::Vector4
    {
        const Rendering::BufferHandle readback =
            device->CreateReadbackBuffer(sizeof(ProjectedSplatGPU), "SplatSh.Readback");
        FramePools pools(device.get());
        RG::RGFrame frame(device.get(), &pools.Persistent, &pools.Transient, &pools.Ring);
        frame.BeginFrame(0u);
        const RG::RGBuffer rgReadback =
            frame.ImportExternalBuffer("SplatSh.Readback", readback, sizeof(ProjectedSplatGPU));

        const auto rawUpload = frame.AllocUpload(sizeof(GaussianRawGPU), 16u);
        const auto shUpload = frame.AllocUpload(12u * sizeof(Mathematics::Vector4), 16u);
        auto* raw = static_cast<GaussianRawGPU*>(rawUpload.Ptr);
        raw->PosOpacity = Mathematics::Vector4{0.0f, 0.0f, 4.0f, 0.95f};
        raw->ScalePad = Mathematics::Vector4{0.4f, 0.4f, 0.4f, 0.0f};
        raw->RotQuat = Mathematics::Vector4{1.0f, 0.0f, 0.0f, 0.0f};
        raw->ShDcPad = Mathematics::Vector4{0.0f, 0.0f, 0.0f, 0.0f};

        std::memset(shUpload.Ptr, 0, 12u * sizeof(Mathematics::Vector4));
        auto* shVecs = static_cast<Mathematics::Vector4*>(shUpload.Ptr);
        // Channel 0 (R) f_rest[1] (z-axis band-1) = +0.9, Channel 2 (B) f_rest[1] (flat index 31) = -0.9.
        shVecs[0].y = 0.9f;
        shVecs[7].w = -0.9f;

        Rendering::BufferDesc rawBd{};
        rawBd.size = sizeof(GaussianRawGPU);
        rawBd.stride = sizeof(GaussianRawGPU);
        rawBd.usage = static_cast<uint32_t>(Rendering::BufferUsage::Storage | Rendering::BufferUsage::TransferDst);
        rawBd.memoryUsage = Rendering::BufferMemoryUsage::DeviceLocal;
        const auto rawBuf = frame.CreateBuffer("SplatSh.Raw", rawBd);

        Rendering::BufferDesc shBd = rawBd;
        shBd.size = 12u * sizeof(Mathematics::Vector4);
        shBd.stride = sizeof(Mathematics::Vector4);
        const auto shBuf = frame.CreateBuffer("SplatSh.Rest", shBd);

        Rendering::BufferDesc projBd{};
        projBd.size = sizeof(ProjectedSplatGPU);
        projBd.stride = sizeof(ProjectedSplatGPU);
        projBd.usage = static_cast<uint32_t>(Rendering::BufferUsage::Storage | Rendering::BufferUsage::TransferSrc);
        projBd.memoryUsage = Rendering::BufferMemoryUsage::DeviceLocal;
        const auto projBuf = frame.CreateBuffer("SplatSh.Proj", projBd);

        Rendering::BufferDesc auxBd{};
        auxBd.size = 64u;
        auxBd.stride = sizeof(uint32_t);
        auxBd.usage = static_cast<uint32_t>(Rendering::BufferUsage::Storage);
        auxBd.memoryUsage = Rendering::BufferMemoryUsage::DeviceLocal;
        const auto dummyBuf = frame.CreateBuffer("SplatSh.Dummy", auxBd);
        const auto keysBuf = frame.CreateBuffer("SplatSh.Keys", auxBd);
        const auto idxBuf = frame.CreateBuffer("SplatSh.Idx", auxBd);

        const Mathematics::Matrix4x4 view = Mathematics::MakeLookAtLH(
            Mathematics::Vector3{0.0f, 0.0f, camZ}, Mathematics::Vector3{0.0f, 0.0f, 4.0f},
            Mathematics::Vector3{0.0f, 1.0f, 0.0f});
        const Mathematics::Matrix4x4 proj =
            Mathematics::Matrix4x4::PerspectiveReverseZ(1.04719755f, 1.0f, 0.1f, 50.0f);

        const auto paramsUpload = frame.AllocUpload(sizeof(SplatProjectParamsUBO), 256u);
        auto* ubo = static_cast<SplatProjectParamsUBO*>(paramsUpload.Ptr);
        *ubo = SplatProjectParamsUBO{};
        ubo->ViewMatrix = view;
        ubo->ProjMatrix = proj;
        ubo->ViewportSize = Mathematics::Vector2{64.0f, 64.0f};
        ubo->NearZ = 0.1f;
        ubo->SplatCount = 1u;
        ubo->MaxProjectedCount = 1u;
        ubo->CameraPosWS = Mathematics::Vector4{0.0f, 0.0f, camZ, 0.0f};
        ubo->ShDegree = 1u;

        frame.AddPass(
            "SplatSh.Upload", Rendering::PassPhase::kDefault,
            [&](RG::RGPassBuilder& p)
            {
                p.Write(rawBuf, RG::RGBufferWrite::CopyDst);
                p.Write(shBuf, RG::RGBufferWrite::CopyDst);
            },
            [rawUpload, shUpload, rawBuf, shBuf](RG::RGContext& ctx)
            {
                ctx.Cmd->CopyBuffer(rawUpload.Buffer, ctx.GetBuffer(rawBuf), sizeof(GaussianRawGPU), rawUpload.Offset,
                                    0u);
                ctx.Cmd->CopyBuffer(shUpload.Buffer, ctx.GetBuffer(shBuf), 12u * sizeof(Mathematics::Vector4),
                                    shUpload.Offset, 0u);
            });

        Rendering::DescriptorSetDesc dsDesc{};
        dsDesc.layout = projLayout;
        dsDesc.transient = true;
        frame.AddComputePass(
            "SplatSh.Project", Rendering::PassPhase::kDefault,
            [&](RG::RGPassBuilder& p)
            {
                p.UsePipeline(projPipeId);
                p.Read(rawBuf, RG::RGBufferRead::Storage);
                p.Read(shBuf, RG::RGBufferRead::Storage);
                p.Write(projBuf, RG::RGBufferWrite::Storage);
                p.Write(dummyBuf, RG::RGBufferWrite::Storage);
                p.Write(keysBuf, RG::RGBufferWrite::Storage);
                p.Write(idxBuf, RG::RGBufferWrite::Storage);
            },
            [rawBuf, shBuf, projBuf, dummyBuf, keysBuf, idxBuf, projPipeId, dsDesc, paramsUpload](RG::RGContext& ctx)
            {
                auto* dev = ctx.GetDevice();
                const auto pipe = ctx.GetOrCreatePipelineVariant(projPipeId);
                auto ds = dev->CreateDescriptorSet(dsDesc);
                dev->UpdateStorageBufferBinding(ds, 0u, ctx.GetBuffer(rawBuf), 0u, sizeof(GaussianRawGPU));
                dev->UpdateStorageBufferBinding(ds, 1u, ctx.GetBuffer(projBuf), 0u, sizeof(ProjectedSplatGPU));
                dev->UpdateBufferBinding(ds, 2u, paramsUpload.Buffer, paramsUpload.Offset,
                                         sizeof(SplatProjectParamsUBO));
                dev->UpdateStorageBufferBinding(ds, 3u, ctx.GetBuffer(shBuf), 0u, 12u * sizeof(Mathematics::Vector4));
                dev->UpdateStorageBufferBinding(ds, 4u, ctx.GetBuffer(dummyBuf), 0u, 64u);
                dev->UpdateStorageBufferBinding(ds, 5u, ctx.GetBuffer(dummyBuf), 0u, 64u);
                dev->UpdateStorageBufferBinding(ds, 6u, ctx.GetBuffer(dummyBuf), 0u, 64u);
                dev->UpdateStorageBufferBinding(ds, 7u, ctx.GetBuffer(dummyBuf), 0u, 64u);
                dev->UpdateStorageBufferBinding(ds, 8u, ctx.GetBuffer(keysBuf), 0u, 64u);
                dev->UpdateStorageBufferBinding(ds, 9u, ctx.GetBuffer(idxBuf), 0u, 64u);
                ctx.Cmd->SetPipeline(pipe);
                ctx.Cmd->BindDescriptorSet(0u, ds, pipe);
                ctx.Cmd->Dispatch(1u, 1u, 1u);
            });

        frame.AddPass(
            "SplatSh.Readback", Rendering::PassPhase::kFinalize,
            [&](RG::RGPassBuilder& p)
            {
                p.Read(projBuf, RG::RGBufferRead::CopySrc);
                p.Write(rgReadback, RG::RGBufferWrite::CopyDst);
                p.PreventCulling();
            },
            [projBuf, rgReadback](RG::RGContext& ctx)
            { ctx.Cmd->CopyBuffer(ctx.GetBuffer(projBuf), ctx.GetBuffer(rgReadback), sizeof(ProjectedSplatGPU), 0u, 0u); });

        frame.Execute();
        device->WaitForIdle();

        const auto* out = static_cast<const ProjectedSplatGPU*>(device->MapBuffer(readback));
        const Mathematics::Vector4 c = out->ColorOpacity;
        device->UnmapBuffer(readback);
        device->DestroyBuffer(readback);
        return c;
    };

    const Mathematics::Vector4 frontColor = runFromCameraZ(0.0f);
    const Mathematics::Vector4 backColor = runFromCameraZ(8.0f);
    EXPECT_GT(frontColor.x, 0.85f);
    EXPECT_LT(frontColor.z, 0.15f);
    EXPECT_LT(backColor.x, 0.15f);
    EXPECT_GT(backColor.z, 0.85f);
    EXPECT_EQ(device->GetValidationStats().ErrorCount, 0u);
    device->Shutdown();
}

TEST(ThreeppGpuPixelTests, GaussianSplattingRadixSortOrders300SplatsBackToFront)
{
    auto device = CreateHeadlessVulkanDevice();
    if (!device)
        GTEST_SKIP() << "Headless Vulkan device unavailable";

    const std::vector<uint8_t> histSpv = ReadSpirvFile("splat_radix_hist.comp.spv");
    const std::vector<uint8_t> scanBlocksSpv = ReadSpirvFile("splat_radix_scan_blocks.comp.spv");
    const std::vector<uint8_t> scanSpv = ReadSpirvFile("splat_radix_scan.comp.spv");
    const std::vector<uint8_t> scanApplySpv = ReadSpirvFile("splat_radix_scan_apply.comp.spv");
    const std::vector<uint8_t> scatterSpv = ReadSpirvFile("splat_radix_scatter.comp.spv");
    ASSERT_FALSE(histSpv.empty());
    ASSERT_FALSE(scanBlocksSpv.empty());
    ASSERT_FALSE(scanSpv.empty());
    ASSERT_FALSE(scanApplySpv.empty());
    ASSERT_FALSE(scatterSpv.empty());

    // Exercises multi-workgroup histogram + multi-block hierarchical prefix scan (16 * 18 = 288 > 256).
    constexpr uint32_t kCount = 4400u;
    constexpr uint32_t kGroups = (kCount + 255u) / 256u;
    constexpr uint32_t kHistEntries = 16u * kGroups;
    constexpr uint32_t kScanGroups = (kHistEntries + 255u) / 256u;
    static_assert(kScanGroups >= 2u, "Test must exercise multi-block hierarchical scan");

    Rendering::DescriptorSetLayoutDesc histLayout{};
    histLayout.debugName = "SplatRadixTest.Hist";
    histLayout.bindings = {
        MakeBinding(0u, Rendering::DescriptorType::StorageBuffer, Rendering::kShaderStageCompute, "SortKeys"),
        MakeBinding(1u, Rendering::DescriptorType::StorageBuffer, Rendering::kShaderStageCompute, "InIndices"),
        MakeBinding(2u, Rendering::DescriptorType::StorageBuffer, Rendering::kShaderStageCompute, "Histograms"),
        MakeBinding(3u, Rendering::DescriptorType::StorageBuffer, Rendering::kShaderStageCompute, "IndirectArgs"),
    };
    Rendering::ComputePipelineDesc histCpd{};
    histCpd.ComputeShader = std::make_shared<const std::vector<uint8_t>>(histSpv);
    histCpd.DescriptorSetLayouts.push_back(device->InternDescriptorSetLayout(histLayout));
    histCpd.PushConstants.Size = sizeof(SplatRadixPC);
    histCpd.PushConstants.StageMask = Rendering::kShaderStageCompute;
    const Rendering::ComputePipelineId histPipe = device->InternComputePipeline(std::move(histCpd));

    Rendering::DescriptorSetLayoutDesc scanBlocksLayout{};
    scanBlocksLayout.debugName = "SplatRadixTest.ScanBlocks";
    scanBlocksLayout.bindings = {
        MakeBinding(0u, Rendering::DescriptorType::StorageBuffer, Rendering::kShaderStageCompute, "Histograms"),
        MakeBinding(1u, Rendering::DescriptorType::StorageBuffer, Rendering::kShaderStageCompute, "BlockSums"),
        MakeBinding(2u, Rendering::DescriptorType::StorageBuffer, Rendering::kShaderStageCompute, "IndirectArgs"),
    };
    Rendering::ComputePipelineDesc scanBlocksCpd{};
    scanBlocksCpd.ComputeShader = std::make_shared<const std::vector<uint8_t>>(scanBlocksSpv);
    scanBlocksCpd.DescriptorSetLayouts.push_back(device->InternDescriptorSetLayout(scanBlocksLayout));
    const Rendering::ComputePipelineId scanBlocksPipe = device->InternComputePipeline(std::move(scanBlocksCpd));

    Rendering::DescriptorSetLayoutDesc scanLayout{};
    scanLayout.debugName = "SplatRadixTest.Scan";
    scanLayout.bindings = {
        MakeBinding(0u, Rendering::DescriptorType::StorageBuffer, Rendering::kShaderStageCompute, "BlockSums"),
        MakeBinding(1u, Rendering::DescriptorType::StorageBuffer, Rendering::kShaderStageCompute, "IndirectArgs"),
    };
    Rendering::ComputePipelineDesc scanCpd{};
    scanCpd.ComputeShader = std::make_shared<const std::vector<uint8_t>>(scanSpv);
    scanCpd.DescriptorSetLayouts.push_back(device->InternDescriptorSetLayout(scanLayout));
    const Rendering::ComputePipelineId scanPipe = device->InternComputePipeline(std::move(scanCpd));

    Rendering::ComputePipelineDesc scanApplyCpd{};
    scanApplyCpd.ComputeShader = std::make_shared<const std::vector<uint8_t>>(scanApplySpv);
    scanApplyCpd.DescriptorSetLayouts.push_back(device->InternDescriptorSetLayout(scanBlocksLayout));
    const Rendering::ComputePipelineId scanApplyPipe = device->InternComputePipeline(std::move(scanApplyCpd));

    Rendering::DescriptorSetLayoutDesc scatterLayout{};
    scatterLayout.debugName = "SplatRadixTest.Scatter";
    scatterLayout.bindings = {
        MakeBinding(0u, Rendering::DescriptorType::StorageBuffer, Rendering::kShaderStageCompute, "SortKeys"),
        MakeBinding(1u, Rendering::DescriptorType::StorageBuffer, Rendering::kShaderStageCompute, "InIndices"),
        MakeBinding(2u, Rendering::DescriptorType::StorageBuffer, Rendering::kShaderStageCompute, "GlobalOffsets"),
        MakeBinding(3u, Rendering::DescriptorType::StorageBuffer, Rendering::kShaderStageCompute, "OutIndices"),
        MakeBinding(4u, Rendering::DescriptorType::StorageBuffer, Rendering::kShaderStageCompute, "IndirectArgs"),
    };
    Rendering::ComputePipelineDesc scatterCpd{};
    scatterCpd.ComputeShader = std::make_shared<const std::vector<uint8_t>>(scatterSpv);
    scatterCpd.DescriptorSetLayouts.push_back(device->InternDescriptorSetLayout(scatterLayout));
    scatterCpd.PushConstants.Size = sizeof(SplatRadixPC);
    scatterCpd.PushConstants.StageMask = Rendering::kShaderStageCompute;
    const Rendering::ComputePipelineId scatterPipe = device->InternComputePipeline(std::move(scatterCpd));

    const Rendering::BufferHandle readback =
        device->CreateReadbackBuffer(kCount * sizeof(uint32_t), "SplatRadixTest.Readback");

    std::vector<uint32_t> expectedKeys(kCount, 0u);
    {
        FramePools pools(device.get());
        RG::RGFrame frame(device.get(), &pools.Persistent, &pools.Transient, &pools.Ring);
        frame.BeginFrame(0u);
        const RG::RGBuffer rgReadback =
            frame.ImportExternalBuffer("SplatRadixTest.Readback", readback, kCount * sizeof(uint32_t));

        const size_t idxBytes = kCount * sizeof(uint32_t);
        const size_t histBytes = kHistEntries * sizeof(uint32_t);
        const size_t blockSumsBytes = kScanGroups * sizeof(uint32_t);
        const size_t argsBytes = sizeof(SplatIndirectArgsGPU);

        const auto keysUpload = frame.AllocUpload(idxBytes, 16u);
        const auto idxUpload = frame.AllocUpload(idxBytes, 16u);
        const auto argsUpload = frame.AllocUpload(argsBytes, 16u);
        auto* keysPtr = static_cast<uint32_t*>(keysUpload.Ptr);
        auto* idxPtr = static_cast<uint32_t*>(idxUpload.Ptr);
        for (uint32_t i = 0u; i < kCount; ++i)
        {
            const uint32_t key = ((i * 2654435761u) >> 16u) & 0xFFFFu;
            expectedKeys[i] = key;
            keysPtr[i] = key;
            idxPtr[i] = i;
        }
        auto* argsPtr = static_cast<SplatIndirectArgsGPU*>(argsUpload.Ptr);
        *argsPtr = SplatIndirectArgsGPU{};
        argsPtr->InstanceCount = kCount;
        argsPtr->SortGroupsX = kGroups;
        argsPtr->VisibleCount = kCount;
        argsPtr->ScanGroupsX = kScanGroups;
        argsPtr->TotalHistEntries = kHistEntries;

        auto makeBuf = [&](size_t bytes, size_t stride, const char* name)
        {
            Rendering::BufferDesc bd{};
            bd.size = bytes;
            bd.stride = stride;
            bd.usage = static_cast<uint32_t>(Rendering::BufferUsage::Storage |
                                             Rendering::BufferUsage::Indirect |
                                             Rendering::BufferUsage::TransferDst |
                                             Rendering::BufferUsage::TransferSrc);
            bd.memoryUsage = Rendering::BufferMemoryUsage::DeviceLocal;
            bd.debugName = name;
            return frame.CreateBuffer(name, bd);
        };
        const auto keysBuf = makeBuf(idxBytes, sizeof(uint32_t), "SplatRadix.Keys");
        const auto idxA = makeBuf(idxBytes, sizeof(uint32_t), "SplatRadix.IdxA");
        const auto idxB = makeBuf(idxBytes, sizeof(uint32_t), "SplatRadix.IdxB");
        const auto histBuf = makeBuf(histBytes, sizeof(uint32_t), "SplatRadix.Hist");
        const auto blockSumsBuf = makeBuf(blockSumsBytes, sizeof(uint32_t), "SplatRadix.BlockSums");
        const auto argsBuf = makeBuf(argsBytes, sizeof(uint32_t), "SplatRadix.Args");

        frame.AddPass(
            "SplatRadix.Upload", Rendering::PassPhase::kDefault,
            [&](RG::RGPassBuilder& p)
            {
                p.Write(keysBuf, RG::RGBufferWrite::CopyDst);
                p.Write(idxA, RG::RGBufferWrite::CopyDst);
                p.Write(argsBuf, RG::RGBufferWrite::CopyDst);
            },
            [keysUpload, idxUpload, argsUpload, keysBuf, idxA, argsBuf, idxBytes, argsBytes](RG::RGContext& ctx)
            {
                ctx.Cmd->CopyBuffer(keysUpload.Buffer, ctx.GetBuffer(keysBuf), idxBytes, keysUpload.Offset, 0u);
                ctx.Cmd->CopyBuffer(idxUpload.Buffer, ctx.GetBuffer(idxA), idxBytes, idxUpload.Offset, 0u);
                ctx.Cmd->CopyBuffer(argsUpload.Buffer, ctx.GetBuffer(argsBuf), argsBytes, argsUpload.Offset, 0u);
            });

        Rendering::DescriptorSetDesc histDsDesc{.layout = histLayout, .transient = true};
        Rendering::DescriptorSetDesc scanBlocksDsDesc{.layout = scanBlocksLayout, .transient = true};
        Rendering::DescriptorSetDesc scanDsDesc{.layout = scanLayout, .transient = true};
        Rendering::DescriptorSetDesc scatterDsDesc{.layout = scatterLayout, .transient = true};

        frame.AddComputePass(
            "SplatRadix.Sort", Rendering::PassPhase::kDefault,
            [&](RG::RGPassBuilder& p)
            {
                p.UsePipeline(histPipe);
                p.UsePipeline(scanBlocksPipe);
                p.UsePipeline(scanPipe);
                p.UsePipeline(scanApplyPipe);
                p.UsePipeline(scatterPipe);
                p.Read(keysBuf, RG::RGBufferRead::Storage);
                p.Read(argsBuf, RG::RGBufferRead::Indirect);
                p.Read(argsBuf, RG::RGBufferRead::Storage);
                p.Write(idxA, RG::RGBufferWrite::Storage);
                p.Write(idxB, RG::RGBufferWrite::Storage);
                p.Write(histBuf, RG::RGBufferWrite::Storage);
                p.Write(blockSumsBuf, RG::RGBufferWrite::Storage);
            },
            [=](RG::RGContext& ctx)
            {
                auto* dev = ctx.GetDevice();
                const auto pHist = ctx.GetOrCreatePipelineVariant(histPipe);
                const auto pScanBlocks = ctx.GetOrCreatePipelineVariant(scanBlocksPipe);
                const auto pScan = ctx.GetOrCreatePipelineVariant(scanPipe);
                const auto pScanApply = ctx.GetOrCreatePipelineVariant(scanApplyPipe);
                const auto pScatter = ctx.GetOrCreatePipelineVariant(scatterPipe);
                const auto hwKeys = ctx.GetBuffer(keysBuf);
                const auto hwHist = ctx.GetBuffer(histBuf);
                const auto hwBlockSums = ctx.GetBuffer(blockSumsBuf);
                const auto hwArgs = ctx.GetBuffer(argsBuf);
                Rendering::BufferHandle hwIn = ctx.GetBuffer(idxA);
                Rendering::BufferHandle hwOut = ctx.GetBuffer(idxB);

                for (uint32_t pass = 0u; pass < 4u; ++pass)
                {
                    const SplatRadixPC rpc{pass * 4u};
                    auto dsHist = dev->CreateDescriptorSet(histDsDesc);
                    dev->UpdateStorageBufferBinding(dsHist, 0u, hwKeys, 0u, idxBytes);
                    dev->UpdateStorageBufferBinding(dsHist, 1u, hwIn, 0u, idxBytes);
                    dev->UpdateStorageBufferBinding(dsHist, 2u, hwHist, 0u, histBytes);
                    dev->UpdateStorageBufferBinding(dsHist, 3u, hwArgs, 0u, argsBytes);
                    ctx.Cmd->SetPipeline(pHist);
                    ctx.Cmd->SetPushConstants(rpc);
                    ctx.Cmd->BindDescriptorSet(0u, dsHist, pHist);
                    ctx.Cmd->DispatchIndirect(hwArgs, 16u);
                    ctx.Cmd->Barrier(Rendering::ResourceBarrier::CreateBufferBarrier(
                        hwHist, Rendering::ResourceState::UnorderedAccess,
                        Rendering::ResourceState::UnorderedAccess));

                    auto dsScanBlocks = dev->CreateDescriptorSet(scanBlocksDsDesc);
                    dev->UpdateStorageBufferBinding(dsScanBlocks, 0u, hwHist, 0u, histBytes);
                    dev->UpdateStorageBufferBinding(dsScanBlocks, 1u, hwBlockSums, 0u, blockSumsBytes);
                    dev->UpdateStorageBufferBinding(dsScanBlocks, 2u, hwArgs, 0u, argsBytes);
                    ctx.Cmd->SetPipeline(pScanBlocks);
                    ctx.Cmd->BindDescriptorSet(0u, dsScanBlocks, pScanBlocks);
                    ctx.Cmd->DispatchIndirect(hwArgs, 32u);
                    ctx.Cmd->Barrier(Rendering::ResourceBarrier::CreateBufferBarrier(
                        hwBlockSums, Rendering::ResourceState::UnorderedAccess,
                        Rendering::ResourceState::UnorderedAccess));

                    auto dsScan = dev->CreateDescriptorSet(scanDsDesc);
                    dev->UpdateStorageBufferBinding(dsScan, 0u, hwBlockSums, 0u, blockSumsBytes);
                    dev->UpdateStorageBufferBinding(dsScan, 1u, hwArgs, 0u, argsBytes);
                    ctx.Cmd->SetPipeline(pScan);
                    ctx.Cmd->BindDescriptorSet(0u, dsScan, pScan);
                    ctx.Cmd->Dispatch(1u, 1u, 1u);
                    ctx.Cmd->Barrier(Rendering::ResourceBarrier::CreateBufferBarrier(
                        hwBlockSums, Rendering::ResourceState::UnorderedAccess,
                        Rendering::ResourceState::UnorderedAccess));

                    auto dsScanApply = dev->CreateDescriptorSet(scanBlocksDsDesc);
                    dev->UpdateStorageBufferBinding(dsScanApply, 0u, hwHist, 0u, histBytes);
                    dev->UpdateStorageBufferBinding(dsScanApply, 1u, hwBlockSums, 0u, blockSumsBytes);
                    dev->UpdateStorageBufferBinding(dsScanApply, 2u, hwArgs, 0u, argsBytes);
                    ctx.Cmd->SetPipeline(pScanApply);
                    ctx.Cmd->BindDescriptorSet(0u, dsScanApply, pScanApply);
                    ctx.Cmd->DispatchIndirect(hwArgs, 32u);
                    ctx.Cmd->Barrier(Rendering::ResourceBarrier::CreateBufferBarrier(
                        hwHist, Rendering::ResourceState::UnorderedAccess,
                        Rendering::ResourceState::UnorderedAccess));

                    auto dsScatter = dev->CreateDescriptorSet(scatterDsDesc);
                    dev->UpdateStorageBufferBinding(dsScatter, 0u, hwKeys, 0u, idxBytes);
                    dev->UpdateStorageBufferBinding(dsScatter, 1u, hwIn, 0u, idxBytes);
                    dev->UpdateStorageBufferBinding(dsScatter, 2u, hwHist, 0u, histBytes);
                    dev->UpdateStorageBufferBinding(dsScatter, 3u, hwOut, 0u, idxBytes);
                    dev->UpdateStorageBufferBinding(dsScatter, 4u, hwArgs, 0u, argsBytes);
                    ctx.Cmd->SetPipeline(pScatter);
                    ctx.Cmd->SetPushConstants(rpc);
                    ctx.Cmd->BindDescriptorSet(0u, dsScatter, pScatter);
                    ctx.Cmd->DispatchIndirect(hwArgs, 16u);
                    ctx.Cmd->Barrier(Rendering::ResourceBarrier::CreateBufferBarrier(
                        hwOut, Rendering::ResourceState::UnorderedAccess,
                        Rendering::ResourceState::UnorderedAccess));
                    std::swap(hwIn, hwOut);
                }
            });

        frame.AddPass(
            "SplatRadix.Readback", Rendering::PassPhase::kFinalize,
            [&](RG::RGPassBuilder& p)
            {
                p.Read(idxA, RG::RGBufferRead::CopySrc);
                p.Write(rgReadback, RG::RGBufferWrite::CopyDst);
                p.PreventCulling();
            },
            [idxA, rgReadback, idxBytes](RG::RGContext& ctx)
            { ctx.Cmd->CopyBuffer(ctx.GetBuffer(idxA), ctx.GetBuffer(rgReadback), idxBytes, 0u, 0u); });

        frame.Execute();
        device->WaitForIdle();

        const auto* sorted = static_cast<const uint32_t*>(device->MapBuffer(readback));
        ASSERT_NE(sorted, nullptr);
        uint32_t prevKey = 0u;
        for (uint32_t i = 0u; i < kCount; ++i)
        {
            ASSERT_LT(sorted[i], kCount);
            const uint32_t k = expectedKeys[sorted[i]];
            EXPECT_GE(k, prevKey);
            prevKey = k;
        }
        device->UnmapBuffer(readback);
    }

    EXPECT_EQ(device->GetValidationStats().ErrorCount, 0u);
    device->DestroyBuffer(readback);
    device->Shutdown();
}

TEST(ThreeppGpuPixelTests, GaussianSplattingStormMeadowGeneratorAndWindModifierAnimateSplats)
{
    auto device = CreateHeadlessVulkanDevice();
    if (!device)
        GTEST_SKIP() << "Headless Vulkan device unavailable";

    const std::vector<uint8_t> genSpv = ReadSpirvFile("splat_gen_storm_meadow.comp.spv");
    const std::vector<uint8_t> modSpv = ReadSpirvFile("splat_mod_storm_meadow.comp.spv");
    ASSERT_FALSE(genSpv.empty()) << "Missing splat_gen_storm_meadow.comp.spv";
    ASSERT_FALSE(modSpv.empty()) << "Missing splat_mod_storm_meadow.comp.spv";

    constexpr uint32_t kCount = 4096u;
    const size_t splatBytes = kCount * sizeof(GaussianRawGPU);
    const size_t attrBytes = kCount * sizeof(Mathematics::Vector4);

    Rendering::DescriptorSetLayoutDesc genLayout{};
    genLayout.debugName = "StormMeadowTest.Gen";
    genLayout.bindings = {
        MakeBinding(0u, Rendering::DescriptorType::StorageBuffer, Rendering::kShaderStageCompute, "OutSplats"),
        MakeBinding(1u, Rendering::DescriptorType::StorageBuffer, Rendering::kShaderStageCompute, "OutAttrs"),
        MakeBinding(2u, Rendering::DescriptorType::UniformBuffer, Rendering::kShaderStageCompute, "Params"),
    };
    Rendering::ComputePipelineDesc genCpd{};
    genCpd.ComputeShader = std::make_shared<const std::vector<uint8_t>>(genSpv);
    genCpd.DescriptorSetLayouts.push_back(device->InternDescriptorSetLayout(genLayout));
    const Rendering::ComputePipelineId genPipe = device->InternComputePipeline(std::move(genCpd));

    Rendering::DescriptorSetLayoutDesc modLayout{};
    modLayout.debugName = "StormMeadowTest.Mod";
    modLayout.bindings = {
        MakeBinding(0u, Rendering::DescriptorType::StorageBuffer, Rendering::kShaderStageCompute, "InSplats"),
        MakeBinding(1u, Rendering::DescriptorType::StorageBuffer, Rendering::kShaderStageCompute, "OutSplats"),
        MakeBinding(2u, Rendering::DescriptorType::StorageBuffer, Rendering::kShaderStageCompute, "InAttrs"),
        MakeBinding(3u, Rendering::DescriptorType::UniformBuffer, Rendering::kShaderStageCompute, "Params"),
    };
    Rendering::ComputePipelineDesc modCpd{};
    modCpd.ComputeShader = std::make_shared<const std::vector<uint8_t>>(modSpv);
    modCpd.DescriptorSetLayouts.push_back(device->InternDescriptorSetLayout(modLayout));
    const Rendering::ComputePipelineId modPipe = device->InternComputePipeline(std::move(modCpd));

    const Rendering::BufferHandle readBase = device->CreateReadbackBuffer(splatBytes, "StormMeadowTest.ReadBase");
    const Rendering::BufferHandle readMod0 = device->CreateReadbackBuffer(splatBytes, "StormMeadowTest.ReadMod0");
    const Rendering::BufferHandle readMod1 = device->CreateReadbackBuffer(splatBytes, "StormMeadowTest.ReadMod1");
    const Rendering::BufferHandle readAttr = device->CreateReadbackBuffer(attrBytes, "StormMeadowTest.ReadAttr");

    {
        FramePools pools(device.get());
        RG::RGFrame frame(device.get(), &pools.Persistent, &pools.Transient, &pools.Ring);
        frame.BeginFrame(0u);

        auto makeBuf = [&](size_t bytes, size_t stride, const char* name)
        {
            Rendering::BufferDesc bd{};
            bd.size = bytes;
            bd.stride = stride;
            bd.usage = static_cast<uint32_t>(Rendering::BufferUsage::Storage | Rendering::BufferUsage::TransferSrc);
            bd.memoryUsage = Rendering::BufferMemoryUsage::DeviceLocal;
            bd.debugName = name;
            return frame.CreateBuffer(name, bd);
        };
        const auto baseBuf = makeBuf(splatBytes, sizeof(GaussianRawGPU), "StormMeadow.Base");
        const auto attrBuf = makeBuf(attrBytes, sizeof(Mathematics::Vector4), "StormMeadow.Attr");
        const auto modBuf0 = makeBuf(splatBytes, sizeof(GaussianRawGPU), "StormMeadow.Mod0");
        const auto modBuf1 = makeBuf(splatBytes, sizeof(GaussianRawGPU), "StormMeadow.Mod1");

        const auto rgReadBase = frame.ImportExternalBuffer("ReadBase", readBase, splatBytes);
        const auto rgReadMod0 = frame.ImportExternalBuffer("ReadMod0", readMod0, splatBytes);
        const auto rgReadMod1 = frame.ImportExternalBuffer("ReadMod1", readMod1, splatBytes);
        const auto rgReadAttr = frame.ImportExternalBuffer("ReadAttr", readAttr, attrBytes);

        const auto ubo0 = frame.AllocUpload(sizeof(SplatModifierParamsUBO), 256u);
        const auto ubo1 = frame.AllocUpload(sizeof(SplatModifierParamsUBO), 256u);
        auto* p0 = static_cast<SplatModifierParamsUBO*>(ubo0.Ptr);
        *p0 = SplatModifierParamsUBO{};
        p0->TimeSeconds = 0.0f;
        p0->SplatCount = kCount;
        p0->WindVelocityAndStrength = Mathematics::Vector4{0.82f, 0.0f, 0.57f, 1.5f};

        auto* p1 = static_cast<SplatModifierParamsUBO*>(ubo1.Ptr);
        *p1 = *p0;
        p1->TimeSeconds = 2.5f;

        Rendering::DescriptorSetDesc genDsDesc{.layout = genLayout, .transient = true};
        Rendering::DescriptorSetDesc modDsDesc{.layout = modLayout, .transient = true};

        frame.AddComputePass(
            "StormMeadow.Gen", Rendering::PassPhase::kDefault,
            [&](RG::RGPassBuilder& p)
            {
                p.UsePipeline(genPipe);
                p.Write(baseBuf, RG::RGBufferWrite::Storage);
                p.Write(attrBuf, RG::RGBufferWrite::Storage);
            },
            [baseBuf, attrBuf, splatBytes, attrBytes, genPipe, genDsDesc, ubo0](RG::RGContext& ctx)
            {
                auto* dev = ctx.GetDevice();
                const auto pipe = ctx.GetOrCreatePipelineVariant(genPipe);
                auto ds = dev->CreateDescriptorSet(genDsDesc);
                dev->UpdateStorageBufferBinding(ds, 0u, ctx.GetBuffer(baseBuf), 0u, splatBytes);
                dev->UpdateStorageBufferBinding(ds, 1u, ctx.GetBuffer(attrBuf), 0u, attrBytes);
                dev->UpdateBufferBinding(ds, 2u, ubo0.Buffer, ubo0.Offset, sizeof(SplatModifierParamsUBO));
                ctx.Cmd->SetPipeline(pipe);
                ctx.Cmd->BindDescriptorSet(0u, ds, pipe);
                ctx.Cmd->Dispatch((kCount + 255u) / 256u, 1u, 1u);
            });

        auto addModPass = [&](const char* name, RG::RGBuffer outBuf, const RG::RGUploadRing::Alloc& ubo)
        {
            frame.AddComputePass(
                name, Rendering::PassPhase::kDefault,
                [&](RG::RGPassBuilder& p)
                {
                    p.UsePipeline(modPipe);
                    p.Read(baseBuf, RG::RGBufferRead::Storage);
                    p.Read(attrBuf, RG::RGBufferRead::Storage);
                    p.Write(outBuf, RG::RGBufferWrite::Storage);
                },
                [baseBuf, attrBuf, outBuf, splatBytes, attrBytes, modPipe, modDsDesc, ubo](RG::RGContext& ctx)
                {
                    auto* dev = ctx.GetDevice();
                    const auto pipe = ctx.GetOrCreatePipelineVariant(modPipe);
                    auto ds = dev->CreateDescriptorSet(modDsDesc);
                    dev->UpdateStorageBufferBinding(ds, 0u, ctx.GetBuffer(baseBuf), 0u, splatBytes);
                    dev->UpdateStorageBufferBinding(ds, 1u, ctx.GetBuffer(outBuf), 0u, splatBytes);
                    dev->UpdateStorageBufferBinding(ds, 2u, ctx.GetBuffer(attrBuf), 0u, attrBytes);
                    dev->UpdateBufferBinding(ds, 3u, ubo.Buffer, ubo.Offset, sizeof(SplatModifierParamsUBO));
                    ctx.Cmd->SetPipeline(pipe);
                    ctx.Cmd->BindDescriptorSet(0u, ds, pipe);
                    ctx.Cmd->Dispatch((kCount + 255u) / 256u, 1u, 1u);
                });
        };
        addModPass("StormMeadow.ModT0", modBuf0, ubo0);
        addModPass("StormMeadow.ModT1", modBuf1, ubo1);

        frame.AddPass(
            "StormMeadow.Readback", Rendering::PassPhase::kFinalize,
            [&](RG::RGPassBuilder& p)
            {
                p.Read(baseBuf, RG::RGBufferRead::CopySrc);
                p.Read(modBuf0, RG::RGBufferRead::CopySrc);
                p.Read(modBuf1, RG::RGBufferRead::CopySrc);
                p.Read(attrBuf, RG::RGBufferRead::CopySrc);
                p.Write(rgReadBase, RG::RGBufferWrite::CopyDst);
                p.Write(rgReadMod0, RG::RGBufferWrite::CopyDst);
                p.Write(rgReadMod1, RG::RGBufferWrite::CopyDst);
                p.Write(rgReadAttr, RG::RGBufferWrite::CopyDst);
                p.PreventCulling();
            },
            [=](RG::RGContext& ctx)
            {
                ctx.Cmd->CopyBuffer(ctx.GetBuffer(baseBuf), ctx.GetBuffer(rgReadBase), splatBytes, 0u, 0u);
                ctx.Cmd->CopyBuffer(ctx.GetBuffer(modBuf0), ctx.GetBuffer(rgReadMod0), splatBytes, 0u, 0u);
                ctx.Cmd->CopyBuffer(ctx.GetBuffer(modBuf1), ctx.GetBuffer(rgReadMod1), splatBytes, 0u, 0u);
                ctx.Cmd->CopyBuffer(ctx.GetBuffer(attrBuf), ctx.GetBuffer(rgReadAttr), attrBytes, 0u, 0u);
            });

        frame.Execute();
        device->WaitForIdle();

        const auto* base = static_cast<const GaussianRawGPU*>(device->MapBuffer(readBase));
        const auto* mod0 = static_cast<const GaussianRawGPU*>(device->MapBuffer(readMod0));
        const auto* mod1 = static_cast<const GaussianRawGPU*>(device->MapBuffer(readMod1));
        const auto* attrs = static_cast<const Mathematics::Vector4*>(device->MapBuffer(readAttr));
        ASSERT_NE(base, nullptr);
        ASSERT_NE(mod0, nullptr);
        ASSERT_NE(mod1, nullptr);
        ASSERT_NE(attrs, nullptr);

        uint32_t layerCounts[4] = {0u, 0u, 0u, 0u};
        uint32_t movedGrass = 0u;
        uint32_t advectedDust = 0u;
        for (uint32_t i = 0u; i < kCount; ++i)
        {
            const int layer = static_cast<int>(attrs[i].x + 0.5f);
            ASSERT_GE(layer, 0);
            ASSERT_LE(layer, 3);
            ++layerCounts[layer];

            const float delta =
                (Mathematics::Vector3{mod1[i].PosOpacity.x, mod1[i].PosOpacity.y, mod1[i].PosOpacity.z} -
                 Mathematics::Vector3{mod0[i].PosOpacity.x, mod0[i].PosOpacity.y, mod0[i].PosOpacity.z})
                    .Length();
            if (layer == 1 && delta > 0.01f)
                ++movedGrass;
            if (layer == 2 && delta > 0.5f)
                ++advectedDust;
        }
        EXPECT_GT(layerCounts[0], 400u);
        EXPECT_GT(layerCounts[1], 2500u);
        EXPECT_GT(layerCounts[2], 80u);
        EXPECT_GT(layerCounts[3], 30u);
        EXPECT_GT(movedGrass, 1000u);
        EXPECT_GT(advectedDust, 50u);

        device->UnmapBuffer(readBase);
        device->UnmapBuffer(readMod0);
        device->UnmapBuffer(readMod1);
        device->UnmapBuffer(readAttr);
    }

    EXPECT_EQ(device->GetValidationStats().ErrorCount, 0u);
    device->DestroyBuffer(readBase);
    device->DestroyBuffer(readMod0);
    device->DestroyBuffer(readMod1);
    device->DestroyBuffer(readAttr);
    device->Shutdown();
}

} // namespace
