#include "Engine/Rendering/VirtualMaterial/VirtualMaterialAssetCook.h"
#include "Engine/Rendering/VirtualMaterial/VirtualMaterialGpuPool.h"
#include "Engine/Rendering/VirtualMaterial/VirtualMaterialRenderFeature.h"
#include "Engine/Rendering/VirtualMaterial/VirtualMaterialWorldPass.h"

#include "Assets/MaterialAsset.h"
#include "Engine/Rendering/DrawCommand.h"
#include "Engine/Rendering/Material.h"
#include "Engine/Rendering/MaterialBinder.h"
#include "Engine/Rendering/MaterialSsboLayout.h"
#include "Engine/Rendering/MaterialSystem.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/ViewReadbackUtils.h"
#include "Image/Encode.h"
#include "JobSystem/WorkStealingThreadPool.h"
#include "PageStreaming/VirtualMaterial/VirtualMaterialCooker.h"
#include "PageStreaming/VirtualMaterial/VirtualMaterialResidency.h"
#include "Rendering/Camera/CameraTypes.h"
#include "Rendering/Common/Utils.h"
#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/GPUInstanceWorldKey.h"
#include "Rendering/Core/GPUScene.h"
#include "Rendering/Core/Pipeline/PipelineTypes.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
#include "Rendering/Core/RenderGraph/RGResourcePool.h"
#include "Rendering/Core/RenderGraph/RGTransientPool.h"
#include "Rendering/Core/RenderGraph/RGUploadRing.h"
#include "Rendering/Geometry/VertexAttributeFlags.h"
#include "Rendering/Materials/MaterialBuildContext.h"
#include "Rendering/Materials/MaterialBuildService.h"
#include "Rendering/Materials/MaterialBuilder.h"
#include "Rendering/Materials/MaterialDocument.h"
#include "Rendering/Materials/Shader/ShaderCompileService.h"
#include "Rendering/Materials/Shader/ShaderMeta.h"
#include "Rendering/Materials/Shader/ShaderReflection.h"
#include "Rendering/Materials/Shader/ShaderVariantKey.h"
#include "Rendering/ShaderCache/ShaderPackageIO.h"
#include <nlohmann/json.hpp>
#include "StagedTestPaths.h"
#include "TestCameraEye.h"
#include "TestDeviceHelper.h"
#include "TestTempDir.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <thread>
#include <vector>

using namespace GameEngine;
using namespace GameEngine::Engine::Renderer;
using namespace GameEngine::PageStreaming;
using namespace GameEngine::Rendering;

namespace
{

const char* kProbeShaderSource = R"(#version 450

layout(std430, set = 0, binding = 0) readonly buffer VirtualMaterialPageTableBuffer
{
    uint ge_virtualMaterialTable[];
};
#define GE_VIRTUAL_MATERIAL_TABLE_BUFFER_DEFINED
#include "virtual_material_lookup.glsl"

layout(set = 0, binding = 1) uniform texture2DArray uColorTex;
layout(set = 0, binding = 2) uniform texture2DArray uNormalTex;
layout(set = 0, binding = 3) uniform texture2DArray uOrmTex;
layout(set = 0, binding = 4) uniform sampler uPoolSampler;

struct ProbeInput
{
    vec4 UvLodBase; // xy = uv, z = mipLod, w = uint baseWord
};

struct ProbeOutput
{
    vec4 Color;
    vec4 Normal;
    vec4 Orm;
    uvec4 Meta; // x = FineLayer, y = CoarseLayer, z = FineMip, w = CollapsedSingleSample
};

layout(std430, set = 0, binding = 5) readonly buffer ProbeInputs { ProbeInput inputs[]; };
layout(std430, set = 0, binding = 6) writeonly buffer ProbeOutputs { ProbeOutput outputs[]; };

layout(local_size_x = 1, local_size_y = 1, local_size_z = 1) in;

void main()
{
    const uint idx = gl_GlobalInvocationID.x;
    const ProbeInput p = inputs[idx];
    const GE_VirtualMaterialSample s = GE_VirtualMaterialSampleTrilinear(
        uColorTex,
        uNormalTex,
        uOrmTex,
        uPoolSampler,
        uint(p.UvLodBase.w),
        p.UvLodBase.xy,
        p.UvLodBase.z);

    ProbeOutput o;
    o.Color = s.Color;
    o.Normal = s.Normal;
    o.Orm = s.Orm;
    o.Meta = uvec4(s.FineLayer, s.CoarseLayer, s.FineMip, s.CollapsedSingleSample ? 1u : 0u);
    outputs[idx] = o;
}
)";

const char* kLiveSet0ProbeShaderSource = R"(#version 450

#define GE_VIRTUAL_MATERIAL_TEXTURES 1
#include "virtual_material_lookup.glsl"

struct ProbeInput
{
    vec4 UvLodBase; // xy = uv, z = mipLod, w = uint baseWord
};

layout(std430, set = 0, binding = 78) readonly buffer ProbeInputBuffer
{
    ProbeInput inputs[];
};

struct ProbeOutput
{
    vec4 Color;
    vec4 Normal;
    vec4 Orm;
    uvec4 Meta;
};

layout(std430, set = 0, binding = 79) writeonly buffer ProbeOutputBuffer
{
    ProbeOutput outputs[];
};

layout(local_size_x = 1, local_size_y = 1, local_size_z = 1) in;

void main()
{
    const uint idx = gl_GlobalInvocationID.x;
    const ProbeInput p = inputs[idx];
    const GE_VirtualMaterialSample s = GE_VirtualMaterialSampleBound(
        uint(p.UvLodBase.w),
        p.UvLodBase.xy,
        p.UvLodBase.z);

    outputs[idx].Color = s.Color;
    outputs[idx].Normal = s.Normal;
    outputs[idx].Orm = s.Orm;
    outputs[idx].Meta = uvec4(s.FineLayer, s.CoarseLayer, s.FineMip, s.CollapsedSingleSample ? 1u : 0u);
}
)";

const char* kDirectoryLookupProbeShaderSource = R"(#version 450

#define GE_VIRTUAL_MATERIAL_TEXTURES 1
#include "virtual_material_lookup.glsl"

struct ProbeInput
{
    vec4 UvBundle; // xy = uv, z = mipBias, w = uint bundleId
};

struct ProbeOutput
{
    vec4 Color;
    vec4 Normal;
    vec4 Orm;
    uvec4 Meta; // x=FineLayer, y=CoarseLayer, z=FineMip, w=resolved
};

layout(std430, set = 0, binding = 78) readonly buffer InBuffer
{
    ProbeInput ProbeInputs[];
};

layout(std430, set = 0, binding = 79) writeonly buffer OutBuffer
{
    ProbeOutput ProbeOutputs[];
};

layout(local_size_x = 1, local_size_y = 1, local_size_z = 1) in;
void main()
{
    const uint idx = gl_GlobalInvocationID.x;
    const ProbeInput inputData = ProbeInputs[idx];
    const uint bundleId = uint(inputData.UvBundle.w + 0.5);
    bool resolved = false;
    // Zero UV derivatives select mip 0 cleanly through GE_VirtualMaterialComputeMipLod.
    const GE_VirtualMaterialSample s = GE_VirtualMaterialSampleByBundleId(
        bundleId, inputData.UvBundle.xy, vec2(0.0), vec2(0.0), inputData.UvBundle.z, resolved);
    ProbeOutputs[idx].Color = s.Color;
    ProbeOutputs[idx].Normal = s.Normal;
    ProbeOutputs[idx].Orm = s.Orm;
    ProbeOutputs[idx].Meta = uvec4(s.FineLayer, s.CoarseLayer, s.FineMip, resolved ? 1u : 0u);
}
)";

const char* kFeedbackWriteShaderSource = R"(#version 450

#define GE_VIRTUAL_MATERIAL_TEXTURES 1
#define GE_VIRTUAL_MATERIAL_FEEDBACK_WRITE 1
#include "virtual_material_lookup.glsl"

struct FeedbackRequestInput
{
    uvec4 Request; // x=BundleId, y=MipLevel, z=PageX, w=PageY
};

layout(std430, set = 0, binding = 79) readonly buffer RequestBuffer
{
    FeedbackRequestInput Requests[];
};

layout(local_size_x = 1, local_size_y = 1, local_size_z = 1) in;
void main()
{
    const uint idx = gl_GlobalInvocationID.x;
    const uvec4 req = Requests[idx].Request;
    GE_VirtualMaterialRecordFeedback(req.x, req.y, req.z, req.w);
}
)";

struct alignas(16) ProbeInputGpu
{
    float U = 0.0f;
    float V = 0.0f;
    float MipLod = 0.0f;
    float BaseWord = 0.0f;
};
static_assert(sizeof(ProbeInputGpu) == 16);

struct alignas(16) ProbeOutputGpu
{
    float Color[4]{};
    float Normal[4]{};
    float Orm[4]{};
    uint32 Meta[4]{};
};
static_assert(sizeof(ProbeOutputGpu) == 64);

float SrgbByteToLinear(uint8 v)
{
    const float s = static_cast<float>(v) / 255.0f;
    return s <= 0.04045f ? (s / 12.92f) : std::pow((s + 0.055f) / 1.055f, 2.4f);
}

ResolvedPassResources::BufferEntry FindResolvedBuffer(const ResolvedPassResources& resolved,
                                                      const char* name)
{
    const StringId id = HashStringId(name);
    for (const auto& entry : resolved.Buffers)
    {
        if (entry.Name == id)
            return entry;
    }
    return ResolvedPassResources::BufferEntry{};
}

ResolvedPassResources::TextureEntry FindResolvedTexture(const ResolvedPassResources& resolved,
                                                        const char* name)
{
    const StringId id = HashStringId(name);
    for (const auto& entry : resolved.Textures)
    {
        if (entry.Name == id)
            return entry;
    }
    return ResolvedPassResources::TextureEntry{};
}

CookedVirtualMaterialBundle FinishSolidBundle(uint32 bundleId, uint32 width, uint32 height,
                                                 const std::vector<uint8>& color,
                                                 const std::vector<uint8>& normal,
                                                 const std::vector<uint8>& orm)
{
    VirtualMaterialCookInput in;
    in.BundleId = bundleId;
    in.Width = width;
    in.Height = height;
    in.ColorRgba8 = color;
    in.NormalRgba8 = normal;
    in.OrmRgba8 = orm;
    in.Encoding = VirtualMaterialEncoding::Rgba8;
    in.PreserveNormalVariance = false;

    CookedVirtualMaterialBundle cooked;
    std::string err;
    const bool ok = CookVirtualMaterialBundle(in, cooked, err);
    EXPECT_TRUE(ok) << err;
    return cooked;
}

CookedVirtualMaterialBundle CookUniformColorBundle(uint32 bundleId, uint32 width, uint32 height,
                                                   uint8 r, uint8 g, uint8 b)
{
    const size_t pixels = static_cast<size_t>(width) * height;
    std::vector<uint8> color(pixels * 4u);
    std::vector<uint8> normal(pixels * 4u);
    std::vector<uint8> orm(pixels * 4u);
    for (size_t i = 0; i < pixels; ++i)
    {
        const size_t idx = i * 4u;
        color[idx + 0u] = r;
        color[idx + 1u] = g;
        color[idx + 2u] = b;
        color[idx + 3u] = 255u;
        normal[idx + 0u] = 128u;
        normal[idx + 1u] = 128u;
        normal[idx + 2u] = 255u;
        normal[idx + 3u] = 255u;
        orm[idx + 0u] = 200u;
        orm[idx + 1u] = 128u;
        orm[idx + 2u] = 0u;
        orm[idx + 3u] = 255u;
    }
    return FinishSolidBundle(bundleId, width, height, color, normal, orm);
}

CookedVirtualMaterialBundle CookSolidRegionBundle(uint32 bundleId, uint32 width, uint32 height)
{
    const size_t pixels = static_cast<size_t>(width) * height;
    std::vector<uint8> color(pixels * 4u);
    std::vector<uint8> normal(pixels * 4u);
    std::vector<uint8> orm(pixels * 4u);

    for (uint32 y = 0; y < height; ++y)
    {
        for (uint32 x = 0; x < width; ++x)
        {
            const size_t idx = (static_cast<size_t>(y) * width + x) * 4u;
            // Quadrant colors:
            //   tile (0,0) -> bright red
            //   tile (1,0) -> emerald green
            //   right/bottom edge tile (2,1) -> pure blue
            if (x < 128u && y < 128u)
            {
                color[idx + 0u] = 220u;
                color[idx + 1u] = 40u;
                color[idx + 2u] = 40u;
            }
            else if (x >= 256u && y >= 128u)
            {
                color[idx + 0u] = 40u;
                color[idx + 1u] = 80u;
                color[idx + 2u] = 230u;
            }
            else
            {
                color[idx + 0u] = 50u;
                color[idx + 1u] = 200u;
                color[idx + 2u] = 90u;
            }
            color[idx + 3u] = 255u;

            normal[idx + 0u] = 128u;
            normal[idx + 1u] = 128u;
            normal[idx + 2u] = 255u;
            normal[idx + 3u] = 255u;

            orm[idx + 0u] = 200u;
            orm[idx + 1u] = 128u;
            orm[idx + 2u] = 0u;
            orm[idx + 3u] = 255u;
        }
    }

    return FinishSolidBundle(bundleId, width, height, color, normal, orm);
}

bool CompileVirtualMaterialCompute(const char* source, const char* debugName,
                                   std::vector<uint8_t>& outSpv, ShaderMeta* outMeta,
                                   std::string& outError)
{
    const std::filesystem::path shaderRoot =
        std::filesystem::path(GE_RENDERER_REPO_ROOT) / "Engine" / "Modules" / "Rendering" /
        "Shaders";
    const TestUtils::ScopedTempDir cacheDir{
        TestUtils::MakeUniqueTempDirectory("ge_vmt_gpu_shader_cache")};

    ShaderProgramCompileRequest req{};
    req.debugName = debugName;
    req.baseDirectory = shaderRoot;
    req.cacheRoot = cacheDir.Path();
    req.includeDirs = {shaderRoot / "Includes"};

    ShaderStageCompileSpec cs{};
    cs.stage = "cs";
    cs.sourcePath = shaderRoot / (std::string(debugName) + ".comp");
    cs.inlineSource = source;
    req.stages = {cs};

    ShaderProgramCompileResult result{};
    if (!ShaderCompileService::CompileProgramToCache(req, ShaderSourceKind::SpirV, result,
                                                     &outError))
    {
        return false;
    }
    const auto it = result.stageBytes.find("cs");
    if (it == result.stageBytes.end())
    {
        outError = "probe shader missing cs stage";
        return false;
    }
    outSpv = it->second;
    if (outMeta)
        *outMeta = std::move(result.meta);
    return true;
}

bool CompileProbeShader(std::vector<uint8_t>& outSpv, std::string& outError)
{
    return CompileVirtualMaterialCompute(kProbeShaderSource, "virtual_material_lookup_probe",
                                         outSpv, nullptr, outError);
}

struct LiveVirtualMaterialHarness
{
    std::unique_ptr<IDevice> Device{};
    RenderServices Services{};
    CameraId Camera{0};
    ViewId View{0};
    std::unique_ptr<RenderGraph::RGResourcePool> PersistentPool{};
    std::unique_ptr<RenderGraph::RGTransientPool> TransientPool{};
    std::unique_ptr<RenderGraph::RGUploadRing> UploadRing{};
    std::unique_ptr<RenderGraph::RGFrame> Frame{};
    bool ServicesInitialized = false;

    ~LiveVirtualMaterialHarness() { Shutdown(); }

    bool Initialize()
    {
        Device = CreateVulkanDeviceFast();
        if (!Device)
            return false;
        if (!Services.Initialize(Device.get()))
            return false;
        ServicesInitialized = true;

        Camera = Services.Views().AllocateCamera("VirtualMaterialLive.Camera");
        CameraData camData{};
        camData.view = Matrix4x4::Identity();
        camData.proj = Matrix4x4::Identity();
        camData.viewProj = Matrix4x4::Identity();
        Services.Views().SetCameraData(Camera, ::GameEngine::Tests::TestCameraWithEye(camData),
                                       {0.1f, 1000.0f});
        View = Services.Views().AllocateView("VirtualMaterialLive.View", Camera);
        Services.Views().SetViewRenderLayerMask(View, RenderLayerMask::Default());
        Services.Views().SetViewWorldId(View, 42u);

        PersistentPool = std::make_unique<RenderGraph::RGResourcePool>(Device.get());
        TransientPool = std::make_unique<RenderGraph::RGTransientPool>(Device.get());
        UploadRing = std::make_unique<RenderGraph::RGUploadRing>(Device.get(), 4u, 256u * 1024u);
        Frame = std::make_unique<RenderGraph::RGFrame>(
            Device.get(), PersistentPool.get(), TransientPool.get(), UploadRing.get());
        return true;
    }

    VirtualMaterialBundleRegistration MakeRegistration(const CookedVirtualMaterialBundle& cooked)
    {
        VirtualMaterialBundleRegistration reg{};
        reg.Header = cooked.Header;
        reg.PayloadBytes = cooked.PayloadBytes;
        return reg;
    }

    void ExecuteSubmittedFrame(uint64_t frameIndex, VirtualMaterialRenderFeature& feature)
    {
        Frame->Execute();
        const Rendering::IDevice::GpuSyncToken token = Frame->SubmissionToken();
        Services.Spine().OnFrameSubmittedRG(*Frame, token);
        // Directly notify the feature as well because headless unit frames bypass FrameOrchestrator::DeclareFrame.
        feature.OnFrameSubmittedRG(*Frame, token);
        feature.CollectRetiredResources();
        (void)frameIndex;
    }

    void Shutdown()
    {
        if (Frame)
        {
            Frame->WaitForPendingWork();
            Frame.reset();
        }
        UploadRing.reset();
        TransientPool.reset();
        PersistentPool.reset();
        if (ServicesInitialized)
        {
            Services.Shutdown();
            ServicesInitialized = false;
        }
        if (Device)
        {
            Device->WaitForIdle();
            Device->Shutdown();
            Device.reset();
        }
    }
};

} // namespace

TEST(VirtualMaterialGpuTest, PackBundleTableWordsMatchesCpuResolution)
{
    const CookedVirtualMaterialBundle cooked = CookSolidRegionBundle(10u, 300u, 190u);
    VirtualMaterialPageTableRing ring(2u);
    ring.ConfigureBundle(cooked.Header);
    ring.SetMapping(10u, 2u, 0u, 0u, 5u, 2u);
    ring.SetMapping(10u, 0u, 2u, 1u, 11u, 0u);
    ring.PublishFrame(1u);

    std::vector<uint32> words;
    ASSERT_TRUE(ring.PackBundleTableWords(10u, words, 1u));
    ASSERT_GE(words.size(), 16u);
    EXPECT_EQ(3u, words[0]);
    EXPECT_EQ(2u, words[1]);
    EXPECT_EQ(128u, words[2]);
    EXPECT_EQ(4u, words[3]);
    EXPECT_EQ(300u, words[4]);
    EXPECT_EQ(190u, words[5]);
    EXPECT_EQ(3u, words[6]);
}

TEST(VirtualMaterialGpuTest, GpuPoolUploadFallbackEdgeClampAndTrilinearCollapse)
{
    if (!ShaderCompileService::IsCompilerAvailable())
        GTEST_SKIP() << "Shader compiler unavailable in this build";

    std::unique_ptr<IDevice> device = CreateVulkanDeviceFast();
    if (!device)
        GTEST_SKIP() << "No Vulkan device available";

    std::vector<uint8_t> spv;
    std::string err;
    ASSERT_TRUE(CompileProbeShader(spv, err)) << err;

    // 300x190 odd-sized bundle -> mip0 300x190 (3x2 pages), mip1 150x95 (2x1), mip2 75x47 (1x1 tail).
    const CookedVirtualMaterialBundle cooked = CookSolidRegionBundle(1u, 300u, 190u);

    std::vector<uint8> page00;
    std::vector<uint8> pageEdge;
    std::vector<uint8> pageTail;
    ASSERT_TRUE(ReadVirtualMaterialPagePayload(cooked.PayloadBytes, cooked.Header, 0u, 0u, 0u, page00, err))
        << err;
    ASSERT_TRUE(ReadVirtualMaterialPagePayload(cooked.PayloadBytes, cooked.Header, 0u, 2u, 1u, pageEdge, err))
        << err;
    ASSERT_TRUE(ReadVirtualMaterialPagePayload(cooked.PayloadBytes, cooked.Header, 2u, 0u, 0u, pageTail, err))
        << err;

    VirtualMaterialGpuPool pool;
    VirtualMaterialGpuPoolDesc poolDesc;
    poolDesc.PhysicalLayers = 4u;
    poolDesc.FramesInFlight = 2u;
    poolDesc.Format = VirtualMaterialGpuFormat::Rgba8;
    ASSERT_TRUE(pool.Initialize(*device, poolDesc));

    constexpr uint32 kTailLayer = 0u;
    constexpr uint32 kFine00Layer = 1u;
    constexpr uint32 kEdgeLayer = 2u;

    std::vector<BufferHandle> tempBuffers;
    {
        BufferHandle st0, st1, st2;
        auto cl = device->CreateCommandList(IDevice::QueueType::Graphics);
        cl->Begin();
        ASSERT_TRUE(pool.UploadPage(*device, *cl, kTailLayer, pageTail, st0));
        ASSERT_TRUE(pool.UploadPage(*device, *cl, kFine00Layer, page00, st1));
        ASSERT_TRUE(pool.UploadPage(*device, *cl, kEdgeLayer, pageEdge, st2));
        cl->End();
        device->ExecuteCommandLists({cl.get()});
        device->WaitForIdle();
        device->DestroyBuffer(st0);
        device->DestroyBuffer(st1);
        device->DestroyBuffer(st2);
    }

    VirtualMaterialPageTableRing ring(2u);
    ring.ConfigureBundle(cooked.Header);
    ring.SetMapping(1u, 2u, 0u, 0u, kTailLayer, 2u);
    ring.SetMapping(1u, 0u, 0u, 0u, kFine00Layer, 0u);
    ring.SetMapping(1u, 0u, 2u, 1u, kEdgeLayer, 0u);
    ring.PublishFrame(1u);

    VirtualMaterialGpuTableSlice tableSlice{};
    ASSERT_TRUE(pool.SyncBundleTable(*device, 0u, ring, 1u, tableSlice, 1u));

    DescriptorSetLayoutDesc layout{};
    auto addBinding = [&](uint32_t slot, DescriptorType type) {
        DescriptorBinding b{};
        b.binding = slot;
        b.type = type;
        b.count = 1u;
        b.shaderStages = kShaderStageCompute;
        layout.bindings.push_back(b);
    };
    addBinding(0u, DescriptorType::StorageBuffer);
    addBinding(1u, DescriptorType::Texture);
    addBinding(2u, DescriptorType::Texture);
    addBinding(3u, DescriptorType::Texture);
    addBinding(4u, DescriptorType::Sampler);
    addBinding(5u, DescriptorType::StorageBuffer);
    addBinding(6u, DescriptorType::StorageBuffer);

    ComputePipelineDesc pipeDesc{};
    pipeDesc.ComputeShader = std::make_shared<const std::vector<uint8_t>>(std::move(spv));
    pipeDesc.DescriptorSetLayouts.push_back(device->InternDescriptorSetLayout(layout));
    pipeDesc.DebugName = "VirtualMaterialGpuTest";
    const PipelineHandle pipeline =
        device->GetOrCreateComputePipeline(device->InternComputePipeline(pipeDesc));
    ASSERT_TRUE(pipeline.IsValid());

    const std::vector<ProbeInputGpu> probes{
        // 0: Resident mip-0 tile (0, 0) center -> layer 1, red.
        {64.0f / 300.0f, 64.0f / 190.0f, 0.0f, 0.0f},
        // 1: Missing mip-0 tile (1, 0) -> climbs to tail layer 0 at mip 2.
        {180.0f / 300.0f, 32.0f / 190.0f, 0.0f, 0.0f},
        // 2: Partial edge tile (2, 1) at extreme corner UV (0.999, 0.999) -> layer 2, blue.
        {0.999f, 0.999f, 0.0f, 0.0f},
        // 3: Trilinear between mip 0 and 1 over missing fine+mid tile -> collapses onto tail layer 0.
        {0.55f, 0.25f, 0.5f, 0.0f},
    };

    auto makeStorage = [&](size_t bytes, const void* init, const char* name) {
        BufferDesc bd{};
        bd.size = bytes;
        bd.usage = static_cast<uint32_t>(BufferUsage::Storage);
        bd.memoryUsage = BufferMemoryUsage::Upload;
        bd.debugName = name;
        const BufferHandle h = device->CreateBuffer(bd);
        tempBuffers.push_back(h);
        if (h.IsValid() && init)
            device->UpdateBuffer(h, 0u, bytes, init);
        return h;
    };

    const BufferHandle inBuf =
        makeStorage(probes.size() * sizeof(ProbeInputGpu), probes.data(), "VmtProbeIn");
    std::vector<ProbeOutputGpu> outData(probes.size());
    const BufferHandle outBuf =
        makeStorage(outData.size() * sizeof(ProbeOutputGpu), outData.data(), "VmtProbeOut");
    ASSERT_TRUE(inBuf.IsValid());
    ASSERT_TRUE(outBuf.IsValid());

    DescriptorSetDesc dsDesc{};
    dsDesc.layout = layout;
    const DescriptorSetHandle set = device->CreateDescriptorSet(dsDesc);
    ASSERT_TRUE(set.IsValid());

    device->UpdateStorageBufferBinding(set, 0u, tableSlice.Buffer, tableSlice.ByteOffset,
                                       tableSlice.ByteSize);
    device->UpdateImageBinding(set, 1u, pool.ColorView());
    device->UpdateImageBinding(set, 2u, pool.NormalView());
    device->UpdateImageBinding(set, 3u, pool.OrmView());
    device->UpdateSamplerBinding(set, 4u, pool.LinearClampSampler());
    device->UpdateStorageBufferBinding(set, 5u, inBuf, 0u, probes.size() * sizeof(ProbeInputGpu));
    device->UpdateStorageBufferBinding(set, 6u, outBuf, 0u, outData.size() * sizeof(ProbeOutputGpu));

    {
        auto cl = device->CreateCommandList(IDevice::QueueType::Graphics);
        cl->Begin();
        cl->SetPipeline(pipeline);
        cl->BindDescriptorSet(0u, set, pipeline);
        cl->Dispatch(static_cast<uint32_t>(probes.size()), 1u, 1u);
        cl->End();
        device->ExecuteCommandLists({cl.get()});
        device->WaitForIdle();
    }

    const void* mapped = device->MapBuffer(outBuf);
    ASSERT_NE(mapped, nullptr);
    std::memcpy(outData.data(), mapped, outData.size() * sizeof(ProbeOutputGpu));
    device->UnmapBuffer(outBuf);

    // Probe 0: Resident tile (0,0) -> FineLayer 1, mip 0, bright red linear color, upward normal.
    EXPECT_EQ(kFine00Layer, outData[0].Meta[0]);
    EXPECT_EQ(0u, outData[0].Meta[2]);
    EXPECT_NEAR(SrgbByteToLinear(220u), outData[0].Color[0], 0.03f);
    EXPECT_NEAR(SrgbByteToLinear(40u), outData[0].Color[1], 0.03f);
    EXPECT_NEAR(SrgbByteToLinear(40u), outData[0].Color[2], 0.03f);
    EXPECT_NEAR(1.0f, outData[0].Normal[2], 0.02f);
    EXPECT_NEAR(128.0f / 255.0f, outData[0].Orm[1], 0.02f);

    // Probe 1: Missing tile (1,0) -> climbed to tail layer 0 at mip 2.
    EXPECT_EQ(kTailLayer, outData[1].Meta[0]);
    EXPECT_EQ(2u, outData[1].Meta[2]);

    // Probe 2: Partial edge tile (2,1) clamped inside valid corner -> FineLayer 2, blue color.
    EXPECT_EQ(kEdgeLayer, outData[2].Meta[0]);
    EXPECT_EQ(0u, outData[2].Meta[2]);
    EXPECT_NEAR(SrgbByteToLinear(40u), outData[2].Color[0], 0.03f);
    EXPECT_NEAR(SrgbByteToLinear(80u), outData[2].Color[1], 0.03f);
    EXPECT_NEAR(SrgbByteToLinear(230u), outData[2].Color[2], 0.03f);

    // Probe 3: Missing fine+mid tiles -> both resolve to tail layer 0 and collapse to single sample.
    EXPECT_EQ(kTailLayer, outData[3].Meta[0]);
    EXPECT_EQ(kTailLayer, outData[3].Meta[1]);
    EXPECT_EQ(1u, outData[3].Meta[3]);

    device->DestroyDescriptorSet(set);
    for (BufferHandle b : tempBuffers)
    {
        if (b.IsValid())
            device->DestroyBuffer(b);
    }
    pool.Release(device.get());
    device->Shutdown();
}

TEST(VirtualMaterialGpuTest, SameSlotMultiBundleSyncDoesNotClobberEarlierBundleTable)
{
    std::unique_ptr<IDevice> device = CreateVulkanDeviceFast();
    if (!device)
        GTEST_SKIP() << "No Vulkan device available";

    const CookedVirtualMaterialBundle bundleA = CookSolidRegionBundle(1u, 300u, 190u);
    const CookedVirtualMaterialBundle bundleB = CookSolidRegionBundle(2u, 256u, 256u);

    VirtualMaterialPageTableRing ring(2u);
    ring.ConfigureBundle(bundleA.Header);
    ring.ConfigureBundle(bundleB.Header);
    ring.SetMapping(1u, 2u, 0u, 0u, 1u, 2u);
    ring.SetMapping(2u, 1u, 0u, 0u, 3u, 1u);
    ring.PublishFrame(1u);

    VirtualMaterialGpuPool pool;
    VirtualMaterialGpuPoolDesc poolDesc{};
    poolDesc.PhysicalLayers = 4u;
    poolDesc.FramesInFlight = 2u;
    poolDesc.Format = VirtualMaterialGpuFormat::Rgba8;
    ASSERT_TRUE(pool.Initialize(*device, poolDesc));

    // Verify UploadPage transitions non-zero physical layers cleanly when invoked on a command list.
    std::vector<uint8> payloadA;
    std::vector<uint8> payloadB;
    std::string err;
    ASSERT_TRUE(ReadVirtualMaterialPagePayload(bundleA.PayloadBytes, bundleA.Header, 2u, 0u, 0u,
                                               payloadA, err)) << err;
    ASSERT_TRUE(ReadVirtualMaterialPagePayload(bundleB.PayloadBytes, bundleB.Header, 1u, 0u, 0u,
                                               payloadB, err)) << err;
    BufferHandle stagingA{};
    BufferHandle stagingB{};
    {
        auto cl = device->CreateCommandList(IDevice::QueueType::Graphics);
        cl->Begin();
        ASSERT_TRUE(pool.UploadPage(*device, *cl, 1u, payloadA, stagingA));
        ASSERT_TRUE(pool.UploadPage(*device, *cl, 3u, payloadB, stagingB));
        cl->End();
        device->ExecuteCommandLists({cl.get()});
        device->WaitForIdle();
    }
    if (stagingA.IsValid())
        device->DestroyBuffer(stagingA);
    if (stagingB.IsValid())
        device->DestroyBuffer(stagingB);

    VirtualMaterialGpuTableSlice slice{};
    std::vector<VirtualMaterialGpuBundleTableRange> ranges;
    ASSERT_TRUE(pool.SyncFrameTables(*device, 0u, ring, slice, ranges, 1u));
    ASSERT_EQ(2u, ranges.size());
    EXPECT_EQ(1u, ranges[0].BundleId);
    EXPECT_EQ(2u, ranges[1].BundleId);
    EXPECT_EQ(0u, ranges[0].LocalFirstWord);
    EXPECT_EQ(ranges[0].WordCount, ranges[1].LocalFirstWord);

    std::vector<uint32> expectedA;
    std::vector<uint32> expectedB;
    ASSERT_TRUE(ring.PackBundleTableWords(1u, expectedA, 1u));
    ASSERT_TRUE(ring.PackBundleTableWords(2u, expectedB, 1u));

    const void* mapped = device->MapBuffer(slice.Buffer);
    ASSERT_NE(mapped, nullptr);
    const auto* gpuWords = reinterpret_cast<const uint32*>(
        static_cast<const uint8*>(mapped) + slice.ByteOffset);
    EXPECT_EQ(expectedA[4], gpuWords[ranges[0].LocalFirstWord + 4u]);
    EXPECT_EQ(expectedA[5], gpuWords[ranges[0].LocalFirstWord + 5u]);
    EXPECT_EQ(expectedB[4], gpuWords[ranges[1].LocalFirstWord + 4u]);
    EXPECT_EQ(expectedB[5], gpuWords[ranges[1].LocalFirstWord + 5u]);
    device->UnmapBuffer(slice.Buffer);

    pool.Release(device.get());
    device->Shutdown();
}

TEST(VirtualMaterialGpuTest, LiveViewLifecycleUploadsMultiBundleTablesSamplesGpuAndRetiresStaging)
{
    if (!ShaderCompileService::IsCompilerAvailable())
        GTEST_SKIP() << "Shader compiler unavailable in this build";

    LiveVirtualMaterialHarness harness;
    if (!harness.Initialize())
        GTEST_SKIP() << "No Vulkan device available";

    std::vector<uint8_t> spv;
    std::string err;
    ASSERT_TRUE(CompileVirtualMaterialCompute(kLiveSet0ProbeShaderSource,
                                              "virtual_material_live_set0_probe", spv, nullptr, err))
        << err;

    auto& feature = harness.Services.EnsureFeature<VirtualMaterialRenderFeature>();
    const CookedVirtualMaterialBundle bundleRed = CookUniformColorBundle(1u, 256u, 256u, 220u, 40u, 40u);
    const CookedVirtualMaterialBundle bundleBlue = CookUniformColorBundle(2u, 256u, 256u, 40u, 80u, 230u);

    ASSERT_TRUE(feature.AdmitBundle(harness.View, harness.MakeRegistration(bundleRed)));
    ASSERT_TRUE(feature.AdmitBundle(harness.View, harness.MakeRegistration(bundleBlue)));

    const std::vector<ProbeInputGpu> dummyInputs(2u);
    BufferDesc inDesc{};
    inDesc.size = sizeof(ProbeInputGpu) * 2u;
    inDesc.usage = static_cast<uint32_t>(BufferUsage::Storage | BufferUsage::TransferDst);
    inDesc.memoryUsage = BufferMemoryUsage::Upload;
    BufferHandle inBuf = harness.Device->CreateBuffer(inDesc);
    ASSERT_TRUE(inBuf.IsValid());

    BufferDesc outDesc{};
    outDesc.size = sizeof(ProbeOutputGpu) * 2u;
    outDesc.usage = static_cast<uint32_t>(BufferUsage::Storage);
    outDesc.memoryUsage = BufferMemoryUsage::Readback;
    BufferHandle outBuf = harness.Device->CreateBuffer(outDesc);
    ASSERT_TRUE(outBuf.IsValid());

    const DescriptorSetLayoutDesc setLayout{
        .bindings = {
            DescriptorBinding{73u, DescriptorType::StorageBuffer, 1u, kShaderStageCompute},
            DescriptorBinding{74u, DescriptorType::Texture, 1u, kShaderStageCompute},
            DescriptorBinding{75u, DescriptorType::Texture, 1u, kShaderStageCompute},
            DescriptorBinding{76u, DescriptorType::Texture, 1u, kShaderStageCompute},
            DescriptorBinding{77u, DescriptorType::Sampler, 1u, kShaderStageCompute},
            DescriptorBinding{78u, DescriptorType::StorageBuffer, 1u, kShaderStageCompute},
            DescriptorBinding{79u, DescriptorType::StorageBuffer, 1u, kShaderStageCompute},
        },
        .debugName = "VirtualMaterialLiveSet0Probe.Set0",
    };

    ComputePipelineDesc pipeDesc{};
    pipeDesc.DebugName = "VirtualMaterialLiveSet0Probe";
    pipeDesc.ComputeShader = std::make_shared<const std::vector<uint8_t>>(std::move(spv));
    pipeDesc.DescriptorSetLayouts.push_back(harness.Device->InternDescriptorSetLayout(setLayout));
    const PipelineHandle pipeline = harness.Device->GetOrCreateComputePipeline(
        harness.Device->InternComputePipeline(pipeDesc));
    ASSERT_TRUE(pipeline.IsValid());

    // Frame 1: upload and pin both bundles' tail mip chains before fine-page streaming.
    harness.Frame->BeginFrame(1u);
    feature.DeclareFrameStage(*harness.Frame, harness.Services);
    const VirtualMaterialViewInputs tailInputs =
        feature.DeclareForView(*harness.Frame, harness.View, harness.Services);
    ASSERT_TRUE(tailInputs.IsValid());
    ASSERT_TRUE(harness.Services.HasVirtualMaterialInputs(*harness.Frame, harness.View));
    EXPECT_EQ(0u, feature.PendingStagingBufferCount(harness.View));
    EXPECT_EQ(2u, feature.PendingPageUploadCount(harness.View));

    harness.ExecuteSubmittedFrame(1u, feature);
    harness.Device->WaitForIdle();
    feature.CollectRetiredResources();
    EXPECT_EQ(0u, feature.PendingStagingBufferCount(harness.View));
    EXPECT_EQ(0u, feature.PendingPageUploadCount(harness.View));
    EXPECT_EQ(2u, feature.TotalPagesUploaded(harness.View));
    ASSERT_TRUE(feature.ViewResidency(harness.View)->IsBundleVirtualReady(1u));
    ASSERT_TRUE(feature.ViewResidency(harness.View)->IsBundleVirtualReady(2u));

    // Frame 2: stream fine mip-0 tiles for both bundles and sample live set-0 bindings on GPU.
    const std::vector<VirtualMaterialPageKey> feedback{
        VirtualMaterialPageKey{1u, 1u, 0u, 0u, 0u},
        VirtualMaterialPageKey{2u, 1u, 0u, 0u, 0u},
    };
    feature.SubmitFeedbackRequests(harness.View, feedback, 1.0f);

    harness.Frame->BeginFrame(2u);
    feature.DeclareFrameStage(*harness.Frame, harness.Services);
    const VirtualMaterialViewInputs inputs =
        feature.DeclareForView(*harness.Frame, harness.View, harness.Services);
    ASSERT_TRUE(inputs.IsValid());
    ASSERT_TRUE(harness.Services.HasVirtualMaterialInputs(*harness.Frame, harness.View));
    // Page transfers ride RGUploadRing with zero per-page staging buffers.
    EXPECT_EQ(0u, feature.PendingStagingBufferCount(harness.View));
    EXPECT_EQ(2u, feature.PendingPageUploadCount(harness.View));

    const auto outRg = harness.Frame->ImportExternalBuffer("ProbeOut", outBuf, outDesc.size);
    harness.Frame->MarkOutput(outRg);

    const ViewId viewId = harness.View;
    const RenderGraph::RGFrame* activeFrame = harness.Frame.get();
    harness.Frame->AddPass(
        "ProbeLiveSet0VirtualMaterial", PassPhase::kPostProcess,
        [&inputs, outRg](RenderGraph::RGPassBuilder& builder)
        {
            ReadVirtualMaterialInputs(builder, inputs, MaterialKeyword::VirtualMaterialTextures);
            builder.Write(outRg, RenderGraph::RGBufferWrite::Storage);
        },
        [&feature, activeFrame, viewId, inputs, setLayout, pipeline, inBuf, outBuf,
         inDescSize = inDesc.size, outDescSize = outDesc.size](RenderGraph::RGContext& context)
        {
            const auto base1 = feature.FindBundleBaseWord(viewId, 1u);
            const auto base2 = feature.FindBundleBaseWord(viewId, 2u);
            ASSERT_TRUE(base1.has_value());
            ASSERT_TRUE(base2.has_value());
            EXPECT_NE(*base1, *base2);

            const std::array<ProbeInputGpu, 2> probeData{{
                {0.25f, 0.25f, 0.0f, static_cast<float>(*base1)},
                {0.25f, 0.25f, 0.0f, static_cast<float>(*base2)},
            }};
            IDevice* dev = context.GetDevice();
            ASSERT_NE(dev, nullptr);
            dev->UpdateBuffer(inBuf, 0u, inDescSize, probeData.data());

            ResolvedPassResources resolved{};
            BindVirtualMaterialInputs(*activeFrame, inputs, MaterialKeyword::VirtualMaterialTextures,
                                      resolved);
            ASSERT_FALSE(resolved.Buffers.Empty());
            ASSERT_GE(resolved.Textures.Size(), 4u);

            DescriptorSetDesc setDesc{};
            setDesc.layout = setLayout;
            setDesc.transient = true;
            setDesc.debugName = "VirtualMaterialLiveSet0Probe.Set0Instance";
            const DescriptorSetHandle set = dev->CreateDescriptorSet(setDesc);
            ASSERT_TRUE(set.IsValid());

            const auto table = FindResolvedBuffer(resolved, "VirtualMaterialPageTableBuffer");
            const auto col = FindResolvedTexture(resolved, "ge_virtualMaterialColorPoolTex");
            const auto norm = FindResolvedTexture(resolved, "ge_virtualMaterialNormalPoolTex");
            const auto orm = FindResolvedTexture(resolved, "ge_virtualMaterialOrmPoolTex");
            const auto smp = FindResolvedTexture(resolved, "ge_virtualMaterialSampler");
            ASSERT_TRUE(table.Buffer.IsValid());
            ASSERT_TRUE(col.Texture.IsValid());
            ASSERT_TRUE(norm.Texture.IsValid());
            ASSERT_TRUE(orm.Texture.IsValid());
            ASSERT_TRUE(smp.Sampler.IsValid());

            const std::array<DescriptorWrite, 7> writes{{
                {.Binding = 73u, .Type = DescriptorType::StorageBuffer, .Buffer = table.Buffer,
                 .Offset = table.Offset, .Range = table.Range},
                {.Binding = 74u, .Type = DescriptorType::Texture, .Texture = col.Texture},
                {.Binding = 75u, .Type = DescriptorType::Texture, .Texture = norm.Texture},
                {.Binding = 76u, .Type = DescriptorType::Texture, .Texture = orm.Texture},
                {.Binding = 77u, .Type = DescriptorType::Sampler, .Sampler = smp.Sampler},
                {.Binding = 78u, .Type = DescriptorType::StorageBuffer, .Buffer = inBuf, .Offset = 0u,
                 .Range = inDescSize},
                {.Binding = 79u, .Type = DescriptorType::StorageBuffer, .Buffer = outBuf, .Offset = 0u,
                 .Range = outDescSize},
            }};
            dev->WriteDescriptorSet(set, writes);
            context.Cmd->SetPipeline(pipeline);
            context.Cmd->BindDescriptorSet(0u, set, pipeline);
            context.Cmd->Dispatch(2u, 1u, 1u);
            dev->DestroyDescriptorSet(set);
        });

    harness.ExecuteSubmittedFrame(2u, feature);
    harness.Device->WaitForIdle();
    feature.CollectRetiredResources();

    EXPECT_EQ(0u, feature.PendingStagingBufferCount(harness.View));
    EXPECT_EQ(0u, feature.PendingPageUploadCount(harness.View));
    EXPECT_EQ(4u, feature.TotalPagesUploaded(harness.View));

    std::array<ProbeOutputGpu, 2> outData{};
    const void* mapped = harness.Device->MapBuffer(outBuf);
    ASSERT_NE(mapped, nullptr);
    std::memcpy(outData.data(), mapped, sizeof(outData));
    harness.Device->UnmapBuffer(outBuf);

    // Bundle 1 -> red; Bundle 2 -> blue through the live published set-0 page table and pool arrays.
    EXPECT_NEAR(SrgbByteToLinear(220u), outData[0].Color[0], 0.03f);
    EXPECT_NEAR(SrgbByteToLinear(40u), outData[0].Color[2], 0.03f);
    EXPECT_NEAR(SrgbByteToLinear(40u), outData[1].Color[0], 0.03f);
    EXPECT_NEAR(SrgbByteToLinear(230u), outData[1].Color[2], 0.03f);
    EXPECT_EQ(0u, outData[0].Meta[2]);
    EXPECT_EQ(0u, outData[1].Meta[2]);

    harness.Device->DestroyPipeline(pipeline);
    harness.Device->DestroyBuffer(inBuf);
    harness.Device->DestroyBuffer(outBuf);
}

TEST(VirtualMaterialGpuTest, MultiFrameQuarantineAndTableGrowthRetireOldBuffersSafely)
{
    LiveVirtualMaterialHarness harness;
    if (!harness.Initialize())
        GTEST_SKIP() << "No Vulkan device available";

    auto& feature = harness.Services.EnsureFeature<VirtualMaterialRenderFeature>();
    VirtualMaterialPoolBudget budget{};
    budget.Encoding = VirtualMaterialEncoding::Rgba8;
    budget.MaterialTextureBudgetBytes = 64ull * 1024ull * 1024ull;
    budget.ProfileLayerCap = 2u;
    budget.MinUsableLayers = 2u;
    budget.FramesInFlight = 2u;
    budget.MaxReadsPerFrame = 8u;
    budget.MaxUploadsPerFrame = 8u;
    budget.MaxTableUpdatesPerFrame = 8u;
    ASSERT_TRUE(feature.ConfigureView(harness.View, budget, 2u));

    const CookedVirtualMaterialBundle smallBundle = CookUniformColorBundle(1u, 256u, 256u, 180u, 90u, 30u);
    ASSERT_TRUE(feature.AdmitBundle(harness.View, harness.MakeRegistration(smallBundle)));

    // Frame 1: upload and pin the bundle's tail mip chain first.
    harness.Frame->BeginFrame(1u);
    ASSERT_TRUE(feature.DeclareForView(*harness.Frame, harness.View, harness.Services).IsValid());
    harness.ExecuteSubmittedFrame(1u, feature);
    harness.Device->WaitForIdle();
    feature.CollectRetiredResources();
    ASSERT_TRUE(feature.ViewResidency(harness.View)->IsBundleVirtualReady(1u));

    // Frame 2: 2 far fine pages occupy slots 0 and 1.
    const std::vector<VirtualMaterialPageKey> farTiles{
        VirtualMaterialPageKey{1u, 1u, 0u, 0u, 0u},
        VirtualMaterialPageKey{1u, 1u, 0u, 1u, 0u},
    };
    feature.SubmitFeedbackRequests(harness.View, farTiles, 100.0f);
    harness.Frame->BeginFrame(2u);
    ASSERT_TRUE(feature.DeclareForView(*harness.Frame, harness.View, harness.Services).IsValid());
    harness.ExecuteSubmittedFrame(2u, feature);
    harness.Device->WaitForIdle();
    feature.CollectRetiredResources();
    const uint32 slot0Before =
        feature.ViewResidency(harness.View)->PageTables().Resolve(1u, 0u, 0u, 0u, 2u).PhysicalLayer;
    EXPECT_LT(slot0Before, 2u);

    // Frame 3: sudden near request triggers eviction + 2-frame quarantine; slot is NOT reused yet.
    const std::vector<VirtualMaterialPageKey> nearTile{
        VirtualMaterialPageKey{1u, 1u, 0u, 0u, 1u},
    };
    feature.SubmitFeedbackRequests(harness.View, nearTile, 2.0f);
    harness.Frame->BeginFrame(3u);
    const VirtualMaterialViewInputs inputs3 =
        feature.DeclareForView(*harness.Frame, harness.View, harness.Services);
    ASSERT_TRUE(inputs3.IsValid());
    EXPECT_EQ(0u, feature.PendingPageUploadCount(harness.View))
        << "Quarantined slot must wait FramesInFlight frames before GPU re-upload";
    harness.ExecuteSubmittedFrame(3u, feature);

    // Frame 4: still in quarantine -> frame 5 retires quarantine and uploads near tile.
    harness.Frame->BeginFrame(4u);
    ASSERT_TRUE(feature.DeclareForView(*harness.Frame, harness.View, harness.Services).IsValid());
    harness.ExecuteSubmittedFrame(4u, feature);

    feature.SubmitFeedbackRequests(harness.View, nearTile, 2.0f);
    harness.Frame->BeginFrame(5u);
    const VirtualMaterialViewInputs inputs5 =
        feature.DeclareForView(*harness.Frame, harness.View, harness.Services);
    ASSERT_TRUE(inputs5.IsValid());
    EXPECT_EQ(1u, feature.PendingPageUploadCount(harness.View));
    harness.ExecuteSubmittedFrame(5u, feature);
    harness.Device->WaitForIdle();
    feature.CollectRetiredResources();

    const uint32 nearLayer =
        feature.ViewResidency(harness.View)->PageTables().Resolve(1u, 0u, 0u, 1u, 5u).PhysicalLayer;
    EXPECT_LT(nearLayer, 2u);
    EXPECT_NE(inputs3.PageTableOffset, inputs5.PageTableOffset)
        << "Frame-in-flight table slices must reside at distinct offsets in the ring";

    // Admit a large virtual texture exceeding kMinTableSlotWords (256 words) to force table ring growth.
    const CookedVirtualMaterialBundle largeBundle = CookUniformColorBundle(2u, 2048u, 2048u, 60u, 140u, 220u);
    ASSERT_TRUE(feature.AdmitBundle(harness.View, harness.MakeRegistration(largeBundle)));
    harness.Frame->BeginFrame(6u);
    ASSERT_TRUE(feature.DeclareForView(*harness.Frame, harness.View, harness.Services).IsValid());
    EXPECT_GE(feature.PendingRetiredTableBufferCount(harness.View), 1u)
        << "Replaced table buffer must wait for submitted frame retirement instead of immediate free";
    harness.ExecuteSubmittedFrame(6u, feature);
    harness.Device->WaitForIdle();
    feature.CollectRetiredResources();
    EXPECT_EQ(0u, feature.PendingRetiredTableBufferCount(harness.View));
}

TEST(VirtualMaterialGpuTest, AbortedAndRetiredFramesCancelUploadsAndViewReleaseRetiresSafely)
{
    LiveVirtualMaterialHarness harness;
    if (!harness.Initialize())
        GTEST_SKIP() << "No Vulkan device available";

    auto& feature = harness.Services.EnsureFeature<VirtualMaterialRenderFeature>();
    const CookedVirtualMaterialBundle cooked = CookUniformColorBundle(1u, 256u, 256u, 200u, 120u, 40u);
    ASSERT_TRUE(feature.AdmitBundle(harness.View, harness.MakeRegistration(cooked)));

    const std::vector<VirtualMaterialPageKey> feedback{
        VirtualMaterialPageKey{1u, 1u, 0u, 0u, 0u},
    };
    feature.SubmitFeedbackRequests(harness.View, feedback, 1.0f);

    // Frame 1: declare tail upload pass, then abort BEFORE Execute().
    harness.Frame->BeginFrame(1u);
    ASSERT_TRUE(feature.DeclareForView(*harness.Frame, harness.View, harness.Services).IsValid());
    EXPECT_EQ(0u, feature.PendingStagingBufferCount(harness.View));
    EXPECT_GE(feature.PendingPageUploadCount(harness.View), 1u);

    harness.Services.Spine().OnFrameAbortedRG(*harness.Frame);
    EXPECT_EQ(0u, feature.PendingPageUploadCount(harness.View));
    EXPECT_EQ(0u, feature.PendingStagingBufferCount(harness.View));
    EXPECT_EQ(0u, feature.TotalPagesUploaded(harness.View));
    EXPECT_EQ(kNoPage,
              feature.ViewResidency(harness.View)->PageTables().Resolve(1u, 0u, 0u, 0u).PhysicalLayer)
        << "Aborted upload must never publish a page-table mapping";
    EXPECT_FALSE(feature.ViewResidency(harness.View)->IsBundleVirtualReady(1u));

    // Frame 2: re-declare after abort -> tail re-acquires and commits on execute.
    harness.Frame->BeginFrame(2u);
    ASSERT_TRUE(feature.DeclareForView(*harness.Frame, harness.View, harness.Services).IsValid());
    harness.ExecuteSubmittedFrame(2u, feature);
    EXPECT_TRUE(feature.ViewResidency(harness.View)->IsBundleVirtualReady(1u));

    // Frame 3: stream the fine page now that tail residency is established.
    feature.SubmitFeedbackRequests(harness.View, feedback, 1.0f);
    harness.Frame->BeginFrame(3u);
    ASSERT_TRUE(feature.DeclareForView(*harness.Frame, harness.View, harness.Services).IsValid());
    harness.ExecuteSubmittedFrame(3u, feature);
    EXPECT_NE(kNoPage,
              feature.ViewResidency(harness.View)->PageTables().Resolve(1u, 0u, 0u, 0u, 3u).PhysicalLayer);

    // Releasing the view triggers OnViewReleased via ViewRegistry and drains cleanly on stream retire.
    EXPECT_TRUE(feature.HasView(harness.View));
    ASSERT_TRUE(harness.Services.Views().ReleaseView(harness.View));
    EXPECT_FALSE(feature.HasView(harness.View));
    feature.OnFrameStreamRetiredRG(*harness.Frame);
    harness.Device->WaitForIdle();
    feature.CollectRetiredResources();
    EXPECT_EQ(0u, feature.ActiveViewCount());
    EXPECT_EQ(0u, feature.RetiredViewCount());
}

TEST(VirtualMaterialGpuTest, DeviceRebuildDropsDeadHandlesRestoresPoolAndReuploadsTails)
{
    LiveVirtualMaterialHarness harness;
    if (!harness.Initialize())
        GTEST_SKIP() << "No Vulkan device available";

    auto& feature = harness.Services.EnsureFeature<VirtualMaterialRenderFeature>();
    const CookedVirtualMaterialBundle cooked = CookUniformColorBundle(1u, 256u, 256u, 90u, 210u, 130u);
    ASSERT_TRUE(feature.AdmitBundle(harness.View, harness.MakeRegistration(cooked)));

    harness.Frame->BeginFrame(1u);
    ASSERT_TRUE(feature.DeclareForView(*harness.Frame, harness.View, harness.Services).IsValid());
    harness.ExecuteSubmittedFrame(1u, feature);
    harness.Device->WaitForIdle();
    feature.CollectRetiredResources();
    ASSERT_TRUE(feature.ViewResidency(harness.View)->IsBundleVirtualReady(1u));
    ASSERT_TRUE(feature.ViewPool(harness.View)->IsInitialized());

    // Simulate wholesale device rebuild: feature drops old GPU handles without calling Destroy*.
    const uint64 destroyedBeforeRebuild = feature.DestroyedBufferCount();
    feature.OnDeviceRebuilt(harness.Device.get());
    EXPECT_EQ(destroyedBeforeRebuild, feature.DestroyedBufferCount())
        << "OnDeviceRebuilt must forget handles rather than calling Destroy on torn-down device allocations";
    EXPECT_FALSE(feature.ViewPool(harness.View)->IsInitialized());
    EXPECT_FALSE(feature.ViewResidency(harness.View)->IsBundleVirtualReady(1u));
    EXPECT_EQ(kNoPage,
              feature.ViewResidency(harness.View)->PageTables().Resolve(1u, 0u, 0u, 0u, 1u).PhysicalLayer);

    // Next live frame re-provisions the pool and re-pins the bundle tail cleanly.
    harness.Frame->BeginFrame(2u);
    const VirtualMaterialViewInputs rebuiltInputs =
        feature.DeclareForView(*harness.Frame, harness.View, harness.Services);
    EXPECT_TRUE(rebuiltInputs.IsValid());
    EXPECT_TRUE(feature.ViewPool(harness.View)->IsInitialized());
    harness.ExecuteSubmittedFrame(2u, feature);
    harness.Device->WaitForIdle();
    feature.CollectRetiredResources();
    EXPECT_TRUE(feature.ViewResidency(harness.View)->IsBundleVirtualReady(1u));
}

TEST(VirtualMaterialGpuTest, ForwardAdapterVariantCompilesAndResolvesSet0VirtualMaterialBindings)
{
    const std::filesystem::path shaderDir = TestPaths::StagedRenderingShadersDir();
    if (!std::filesystem::exists(shaderDir))
        GTEST_SKIP() << "Staged engine shader tree not found";
    if (!ShaderCompileService::IsCompilerAvailable())
        GTEST_SKIP() << "Shader compiler unavailable in this build";

    const TestUtils::ScopedTempDir cacheRoot{
        TestUtils::MakeUniqueTempDirectory("ge_vmt_forward_compose")};

    const auto buildStandard = [&shaderDir, &cacheRoot](MaterialKeyword extraKeywords)
    {
        MaterialDocument doc{};
        doc.materialName = "VirtualMaterialForwardProbe";
        doc.lightingModel = "StandardPBR";
        doc.surfaceShader = "Surfaces/standard_pbr.glsl";
        MaterialBuildContext buildContext{};
        buildContext.AdapterShaderDir = shaderDir;
        buildContext.CacheRoot = cacheRoot.Path() / "Shaders";
        return BuildMaterialToShaderPackage(
            doc, cacheRoot.Path() / "VirtualMaterialForwardProbe.material",
            "VirtualMaterialForwardProbe", buildContext, ShaderSourceKind::SpirV,
            MaterialKeyword::ForwardPlus | MaterialKeyword::Shadows | MaterialKeyword::IBL |
                extraKeywords,
            VertexAttributeFlags::HasPosition | VertexAttributeFlags::HasNormal |
                VertexAttributeFlags::HasUV0);
    };

    const MaterialBuildResult withoutVm = buildStandard(MaterialKeyword::None);
    const MaterialBuildResult withVm = buildStandard(MaterialKeyword::VirtualMaterialTextures);
    ASSERT_TRUE(withoutVm.success);
    ASSERT_TRUE(withVm.success);
    ASSERT_NE(withoutVm.package, nullptr);
    ASSERT_NE(withVm.package, nullptr);

    uint32_t dummyBinding = 0u;
    DescriptorType dummyType = DescriptorType::UniformBuffer;
    EXPECT_FALSE(TryGetSet0BindingByName(withoutVm.package->meta, "VirtualMaterialPageTableBuffer",
                                          dummyBinding, dummyType));

    const auto expectSet0Slot = [&withVm](const char* name, uint32_t expectedBinding,
                                          DescriptorType expectedType)
    {
        uint32_t actualBinding = 0u;
        DescriptorType actualType = DescriptorType::UniformBuffer;
        EXPECT_TRUE(TryGetSet0BindingByName(withVm.package->meta, name, actualBinding, actualType))
            << name;
        EXPECT_EQ(expectedBinding, actualBinding) << name;
        EXPECT_EQ(expectedType, actualType) << name;
    };
    expectSet0Slot("VirtualMaterialPageTableBuffer", 73u, DescriptorType::StorageBuffer);
    expectSet0Slot("ge_virtualMaterialColorPoolTex", 74u, DescriptorType::Texture);
    expectSet0Slot("ge_virtualMaterialNormalPoolTex", 75u, DescriptorType::Texture);
    expectSet0Slot("ge_virtualMaterialOrmPoolTex", 76u, DescriptorType::Texture);
    expectSet0Slot("ge_virtualMaterialSampler", 77u, DescriptorType::Sampler);

    LiveVirtualMaterialHarness harness;
    if (!harness.Initialize())
        GTEST_SKIP() << "No Vulkan device available";

    auto& feature = harness.Services.EnsureFeature<VirtualMaterialRenderFeature>();
    const CookedVirtualMaterialBundle cooked = CookUniformColorBundle(1u, 256u, 256u, 150u, 160u, 170u);
    ASSERT_TRUE(feature.AdmitBundle(harness.View, harness.MakeRegistration(cooked)));

    harness.Frame->BeginFrame(1u);
    const VirtualMaterialViewInputs inputs =
        feature.DeclareForView(*harness.Frame, harness.View, harness.Services);
    ASSERT_TRUE(inputs.IsValid());

    const MaterialKeyword contributed = ContributeVirtualMaterials(
        inputs, MaterialKeyword::ForwardPlus | MaterialKeyword::Shadows | MaterialKeyword::IBL);
    EXPECT_TRUE(HasKeyword(contributed, MaterialKeyword::VirtualMaterialTextures));

    ResolvedPassResources resolved{};
    BindVirtualMaterialInputs(*harness.Frame, inputs, contributed, resolved);
    const VirtualMaterialGpuPool* pool = feature.ViewPool(harness.View);
    ASSERT_NE(pool, nullptr);

    const auto tableEntry = FindResolvedBuffer(resolved, "VirtualMaterialPageTableBuffer");
    EXPECT_EQ(pool->TableRingBuffer(), tableEntry.Buffer);
    EXPECT_EQ(pool->ColorTexture(),
              FindResolvedTexture(resolved, "ge_virtualMaterialColorPoolTex").Texture);
    EXPECT_EQ(pool->NormalTexture(),
              FindResolvedTexture(resolved, "ge_virtualMaterialNormalPoolTex").Texture);
    EXPECT_EQ(pool->OrmTexture(),
              FindResolvedTexture(resolved, "ge_virtualMaterialOrmPoolTex").Texture);
    EXPECT_EQ(pool->LinearClampSampler(),
              FindResolvedTexture(resolved, "ge_virtualMaterialSampler").Sampler);

    harness.ExecuteSubmittedFrame(1u, feature);
}

TEST(VirtualMaterialGpuTest, DirectoryIndirectionSamplesByBundleIdAndFallsBackWhenAbsent)
{
    if (!ShaderCompileService::IsCompilerAvailable())
        GTEST_SKIP() << "Shader compiler unavailable in this build";

    LiveVirtualMaterialHarness harness;
    if (!harness.Initialize())
        GTEST_SKIP() << "No Vulkan device available";

    std::vector<uint8_t> spv;
    std::string err;
    ASSERT_TRUE(CompileVirtualMaterialCompute(kDirectoryLookupProbeShaderSource,
                                              "virtual_material_dir_probe", spv, nullptr, err))
        << err;

    auto& feature = harness.Services.EnsureFeature<VirtualMaterialRenderFeature>();
    const CookedVirtualMaterialBundle bundleGreen =
        CookUniformColorBundle(10u, 256u, 256u, 30u, 210u, 60u);
    const CookedVirtualMaterialBundle bundleGold =
        CookUniformColorBundle(25u, 256u, 256u, 235u, 190u, 45u);
    ASSERT_TRUE(feature.AdmitBundle(harness.View, harness.MakeRegistration(bundleGreen)));
    ASSERT_TRUE(feature.AdmitBundle(harness.View, harness.MakeRegistration(bundleGold)));

    BufferDesc inDesc{};
    inDesc.size = sizeof(ProbeInputGpu) * 3u;
    inDesc.usage = static_cast<uint32_t>(BufferUsage::Storage | BufferUsage::TransferDst);
    inDesc.memoryUsage = BufferMemoryUsage::Upload;
    BufferHandle inBuf = harness.Device->CreateBuffer(inDesc);
    ASSERT_TRUE(inBuf.IsValid());

    BufferDesc outDesc{};
    outDesc.size = sizeof(ProbeOutputGpu) * 3u;
    outDesc.usage = static_cast<uint32_t>(BufferUsage::Storage);
    outDesc.memoryUsage = BufferMemoryUsage::Readback;
    BufferHandle outBuf = harness.Device->CreateBuffer(outDesc);
    ASSERT_TRUE(outBuf.IsValid());

    const std::array<ProbeInputGpu, 3> probes{{
        {0.25f, 0.25f, 0.0f, 10.0f},
        {0.25f, 0.25f, 0.0f, 25.0f},
        {0.25f, 0.25f, 0.0f, 999.0f},
    }};
    harness.Device->UpdateBuffer(inBuf, 0u, inDesc.size, probes.data());

    const DescriptorSetLayoutDesc setLayout{
        .bindings = {
            DescriptorBinding{73u, DescriptorType::StorageBuffer, 1u, kShaderStageCompute},
            DescriptorBinding{74u, DescriptorType::Texture, 1u, kShaderStageCompute},
            DescriptorBinding{75u, DescriptorType::Texture, 1u, kShaderStageCompute},
            DescriptorBinding{76u, DescriptorType::Texture, 1u, kShaderStageCompute},
            DescriptorBinding{77u, DescriptorType::Sampler, 1u, kShaderStageCompute},
            DescriptorBinding{78u, DescriptorType::StorageBuffer, 1u, kShaderStageCompute},
            DescriptorBinding{79u, DescriptorType::StorageBuffer, 1u, kShaderStageCompute},
        },
        .debugName = "VirtualMaterialDirProbe.Set0",
    };

    ComputePipelineDesc pipeDesc{};
    pipeDesc.DebugName = "VirtualMaterialDirProbe";
    pipeDesc.ComputeShader = std::make_shared<const std::vector<uint8_t>>(std::move(spv));
    pipeDesc.DescriptorSetLayouts.push_back(harness.Device->InternDescriptorSetLayout(setLayout));
    const PipelineHandle pipeline = harness.Device->GetOrCreateComputePipeline(
        harness.Device->InternComputePipeline(pipeDesc));
    ASSERT_TRUE(pipeline.IsValid());

    // Frame 1: upload tails so both bundles are virtual-ready in the directory header.
    harness.Frame->BeginFrame(1u);
    feature.DeclareFrameStage(*harness.Frame, harness.Services);
    ASSERT_TRUE(feature.DeclareForView(*harness.Frame, harness.View, harness.Services).IsValid());
    harness.ExecuteSubmittedFrame(1u, feature);
    harness.Device->WaitForIdle();
    feature.CollectRetiredResources();

    // Frame 2: sample strictly by BundleId via GE_VirtualMaterialSampleByBundleId.
    harness.Frame->BeginFrame(2u);
    feature.DeclareFrameStage(*harness.Frame, harness.Services);
    const VirtualMaterialViewInputs inputs =
        feature.DeclareForView(*harness.Frame, harness.View, harness.Services);
    ASSERT_TRUE(inputs.IsValid());

    const auto outRg = harness.Frame->ImportExternalBuffer("DirProbeOut", outBuf, outDesc.size);
    harness.Frame->MarkOutput(outRg);

    const RenderGraph::RGFrame* activeFrame = harness.Frame.get();
    harness.Frame->AddPass(
        "ProbeDirectoryLookup", PassPhase::kPostProcess,
        [&inputs, outRg](RenderGraph::RGPassBuilder& builder)
        {
            ReadVirtualMaterialInputs(builder, inputs, MaterialKeyword::VirtualMaterialTextures);
            builder.Write(outRg, RenderGraph::RGBufferWrite::Storage);
        },
        [activeFrame, inputs, setLayout, pipeline, inBuf, outBuf,
         inSize = inDesc.size, outSize = outDesc.size](RenderGraph::RGContext& context)
        {
            ResolvedPassResources resolved{};
            BindVirtualMaterialInputs(*activeFrame, inputs, MaterialKeyword::VirtualMaterialTextures,
                                      resolved);
            IDevice* dev = context.GetDevice();
            ASSERT_NE(dev, nullptr);
            DescriptorSetDesc setDesc{};
            setDesc.layout = setLayout;
            setDesc.transient = true;
            const DescriptorSetHandle set = dev->CreateDescriptorSet(setDesc);
            ASSERT_TRUE(set.IsValid());

            const auto table = FindResolvedBuffer(resolved, "VirtualMaterialPageTableBuffer");
            const auto col = FindResolvedTexture(resolved, "ge_virtualMaterialColorPoolTex");
            const auto norm = FindResolvedTexture(resolved, "ge_virtualMaterialNormalPoolTex");
            const auto orm = FindResolvedTexture(resolved, "ge_virtualMaterialOrmPoolTex");
            const auto smp = FindResolvedTexture(resolved, "ge_virtualMaterialSampler");
            const std::array<DescriptorWrite, 7> writes{{
                {.Binding = 73u, .Type = DescriptorType::StorageBuffer, .Buffer = table.Buffer,
                 .Offset = table.Offset, .Range = table.Range},
                {.Binding = 74u, .Type = DescriptorType::Texture, .Texture = col.Texture},
                {.Binding = 75u, .Type = DescriptorType::Texture, .Texture = norm.Texture},
                {.Binding = 76u, .Type = DescriptorType::Texture, .Texture = orm.Texture},
                {.Binding = 77u, .Type = DescriptorType::Sampler, .Sampler = smp.Sampler},
                {.Binding = 78u, .Type = DescriptorType::StorageBuffer, .Buffer = inBuf, .Offset = 0u,
                 .Range = inSize},
                {.Binding = 79u, .Type = DescriptorType::StorageBuffer, .Buffer = outBuf, .Offset = 0u,
                 .Range = outSize},
            }};
            dev->WriteDescriptorSet(set, writes);
            context.Cmd->SetPipeline(pipeline);
            context.Cmd->BindDescriptorSet(0u, set, pipeline);
            context.Cmd->Dispatch(3u, 1u, 1u);
            dev->DestroyDescriptorSet(set);
        });

    harness.ExecuteSubmittedFrame(2u, feature);
    harness.Device->WaitForIdle();
    feature.CollectRetiredResources();

    std::array<ProbeOutputGpu, 3> outData{};
    const void* mapped = harness.Device->MapBuffer(outBuf);
    ASSERT_NE(mapped, nullptr);
    std::memcpy(outData.data(), mapped, sizeof(outData));
    harness.Device->UnmapBuffer(outBuf);

    EXPECT_EQ(1u, outData[0].Meta[3]);
    EXPECT_NEAR(SrgbByteToLinear(30u), outData[0].Color[0], 0.03f);
    EXPECT_NEAR(SrgbByteToLinear(210u), outData[0].Color[1], 0.03f);
    EXPECT_EQ(1u, outData[1].Meta[3]);
    EXPECT_NEAR(SrgbByteToLinear(235u), outData[1].Color[0], 0.03f);
    EXPECT_NEAR(SrgbByteToLinear(190u), outData[1].Color[1], 0.03f);
    EXPECT_EQ(0u, outData[2].Meta[3]);
    EXPECT_EQ(kNoPage, outData[2].Meta[0]);

    harness.Device->DestroyPipeline(pipeline);
    harness.Device->DestroyBuffer(inBuf);
    harness.Device->DestroyBuffer(outBuf);
}

TEST(VirtualMaterialGpuTest, ComputeFeedbackRingDrivesLiveResidencyStreaming)
{
    if (!ShaderCompileService::IsCompilerAvailable())
        GTEST_SKIP() << "Shader compiler unavailable in this build";

    LiveVirtualMaterialHarness harness;
    if (!harness.Initialize())
        GTEST_SKIP() << "No Vulkan device available";

    std::vector<uint8_t> spv;
    std::string err;
    ASSERT_TRUE(CompileVirtualMaterialCompute(kFeedbackWriteShaderSource,
                                              "virtual_material_feedback_write", spv, nullptr, err))
        << err;

    auto& feature = harness.Services.EnsureFeature<VirtualMaterialRenderFeature>();
    const CookedVirtualMaterialBundle bundle =
        CookUniformColorBundle(5u, 256u, 256u, 110u, 180u, 220u);
    ASSERT_TRUE(feature.AdmitBundle(harness.View, harness.MakeRegistration(bundle)));

    const uint32_t reqWords[4]{5u, 0u, 0u, 0u};
    BufferDesc reqDesc{};
    reqDesc.size = sizeof(reqWords);
    reqDesc.usage = static_cast<uint32_t>(BufferUsage::Storage | BufferUsage::TransferDst);
    reqDesc.memoryUsage = BufferMemoryUsage::Upload;
    BufferHandle reqBuf = harness.Device->CreateBuffer(reqDesc);
    ASSERT_TRUE(reqBuf.IsValid());
    harness.Device->UpdateBuffer(reqBuf, 0u, sizeof(reqWords), reqWords);

    const DescriptorSetLayoutDesc setLayout{
        .bindings = {
            DescriptorBinding{78u, DescriptorType::StorageBuffer, 1u, kShaderStageCompute},
            DescriptorBinding{79u, DescriptorType::StorageBuffer, 1u, kShaderStageCompute},
        },
        .debugName = "VirtualMaterialFeedbackWrite.Set0",
    };

    ComputePipelineDesc pipeDesc{};
    pipeDesc.DebugName = "VirtualMaterialFeedbackWrite";
    pipeDesc.ComputeShader = std::make_shared<const std::vector<uint8_t>>(std::move(spv));
    pipeDesc.DescriptorSetLayouts.push_back(harness.Device->InternDescriptorSetLayout(setLayout));
    const PipelineHandle pipeline = harness.Device->GetOrCreateComputePipeline(
        harness.Device->InternComputePipeline(pipeDesc));
    ASSERT_TRUE(pipeline.IsValid());

    // Frame 1: upload tail and dispatch a compute feedback write for mip 0 page (0, 0).
    harness.Frame->BeginFrame(1u);
    feature.DeclareFrameStage(*harness.Frame, harness.Services);
    const VirtualMaterialFeedbackWriteInfo fbInfo =
        feature.BeginFeedbackWrite(*harness.Frame, harness.View, 32u);
    ASSERT_TRUE(fbInfo.IsValid());
    ASSERT_TRUE(feature.DeclareForView(*harness.Frame, harness.View, harness.Services).IsValid());

    const ViewId viewId = harness.View;
    harness.Frame->AddPass(
        "WriteVirtualMaterialFeedback", PassPhase::kPostProcess,
        [fbInfo](RenderGraph::RGPassBuilder& builder)
        {
            builder.Write(fbInfo.FeedbackBuffer, RenderGraph::RGBufferWrite::Storage);
            builder.PreventCulling();
        },
        [&feature, viewId, fbInfo, setLayout, pipeline, reqBuf, reqSize = reqDesc.size](
            RenderGraph::RGContext& context)
        {
            const BufferHandle fbHandle = context.GetBuffer(fbInfo.FeedbackBuffer);
            ASSERT_TRUE(fbHandle.IsValid());
            IDevice* dev = context.GetDevice();
            ASSERT_NE(dev, nullptr);

            DescriptorSetDesc setDesc{};
            setDesc.layout = setLayout;
            setDesc.transient = true;
            const DescriptorSetHandle set = dev->CreateDescriptorSet(setDesc);
            ASSERT_TRUE(set.IsValid());

            const uint64_t totalFbBytes = (4ull + static_cast<uint64_t>(fbInfo.Capacity) * 4ull) *
                                          sizeof(uint32_t);
            const std::array<DescriptorWrite, 2> writes{{
                {.Binding = 78u, .Type = DescriptorType::StorageBuffer, .Buffer = fbHandle,
                 .Offset = 0u, .Range = totalFbBytes},
                {.Binding = 79u, .Type = DescriptorType::StorageBuffer, .Buffer = reqBuf,
                 .Offset = 0u, .Range = reqSize},
            }};
            dev->WriteDescriptorSet(set, writes);
            context.Cmd->SetPipeline(pipeline);
            context.Cmd->BindDescriptorSet(0u, set, pipeline);
            context.Cmd->Dispatch(1u, 1u, 1u);
            dev->DestroyDescriptorSet(set);
            feature.ResolveFeedbackWrite(context, viewId, fbHandle);
        });

    harness.ExecuteSubmittedFrame(1u, feature);
    harness.Device->WaitForIdle();
    feature.CollectRetiredResources();
    ASSERT_TRUE(feature.ViewResidency(harness.View)->IsBundleVirtualReady(5u));

    // Frame 2: DeclareFrameStage drains the completed GPU feedback ring and streams mip 0.
    harness.Frame->BeginFrame(2u);
    feature.DeclareFrameStage(*harness.Frame, harness.Services);
    EXPECT_GE(feature.TotalFeedbackRequestsProcessed(harness.View), 1u);
    ASSERT_TRUE(feature.DeclareForView(*harness.Frame, harness.View, harness.Services).IsValid());
    harness.ExecuteSubmittedFrame(2u, feature);
    harness.Device->WaitForIdle();
    feature.CollectRetiredResources();

    const VirtualMaterialResolvedPage resolvedFine =
        feature.ViewResidency(harness.View)->PageTables().Resolve(5u, 0u, 0u, 0u, 2u);
    EXPECT_NE(resolvedFine.PhysicalLayer, kNoPage);
    EXPECT_EQ(0u, resolvedFine.ResidentMip);

    harness.Device->DestroyPipeline(pipeline);
    harness.Device->DestroyBuffer(reqBuf);
}

TEST(VirtualMaterialGpuTest, WorldDrawDemandAndMaterialAdmissionStreamPagesAutomatically)
{
    LiveVirtualMaterialHarness harness;
    if (!harness.Initialize())
        GTEST_SKIP() << "No Vulkan device available";
    if (!harness.Services.Textures().IsBindlessEnabled())
        GTEST_SKIP() << "Bindless unavailable — MaterialParams packing requires it";

    auto& feature = harness.Services.EnsureFeature<VirtualMaterialRenderFeature>();
    const CookedVirtualMaterialBundle bundle =
        CookUniformColorBundle(8u, 256u, 256u, 90u, 200u, 140u);

    const GUID materialGuid = GUID::Generate();
    MaterialDocument doc{};
    doc.materialName = "VirtualMaterialDemandProbe";
    doc.lightingModel = "StandardPBR";
    doc.surfaceShader = "Surfaces/standard_pbr.glsl";
    Material* material =
        harness.Services.Materials().RegisterMaterialFromDocument(materialGuid, doc);
    ASSERT_NE(material, nullptr);
    ASSERT_TRUE(
        feature.AdmitMaterialBundle(harness.View, *material, harness.MakeRegistration(bundle)));
    EXPECT_EQ(8u, material->GetVirtualMaterialBundleId());

    harness.Services.BeginWorldDrawFrame();
    harness.Services.GetPerFrameWritePool().BeginFrame(0u);
    harness.Services.BuildWorldBatchKeys();
    harness.Services.Materials().FinalizeFrameBuffers();

    const uint32_t gpuIndex = material->GetGpuSceneMaterialIndex();
    ASSERT_NE(gpuIndex, Material::kInvalidSSBOIndex);
    EXPECT_EQ(material, harness.Services.Materials().FindMaterialByGpuIndex(gpuIndex));

    const auto packed = harness.Services.Materials().PackedMaterialParams();
    ASSERT_TRUE(packed.Buffer.IsValid());
    const uint8_t* mapped =
        static_cast<const uint8_t*>(harness.Device->MapBuffer(packed.Buffer));
    ASSERT_NE(mapped, nullptr);
    uint32_t packedBundleId = 0u;
    std::memcpy(&packedBundleId,
                mapped + packed.Offset + gpuIndex * kMaterialEntryStride +
                    kVirtualMaterialBundleIdOffset,
                sizeof(uint32_t));
    harness.Device->UnmapBuffer(packed.Buffer);
    EXPECT_EQ(8u, packedBundleId);

    GPUScene& scene = *harness.Services.GetGPUScene();
    GPUInstance instance{};
    instance.meshIndex = 0u;
    instance.materialIndex = gpuIndex;
    instance.flags = PackWorldKey16(42u) << 16u;
    instance.renderLayerMask = RenderLayerMask::Default().Bits;
    instance.boundingCenter = Mathematics::Vector3(0.0f, 0.0f, -5.0f);
    instance.boundingRadius = 4.0f;
    scene.AddInstance(instance);

    // Frame 1: upload tail.
    harness.Frame->BeginFrame(1u);
    ASSERT_TRUE(feature.DeclareForView(*harness.Frame, harness.View, harness.Services).IsValid());
    harness.ExecuteSubmittedFrame(1u, feature);
    harness.Device->WaitForIdle();
    feature.CollectRetiredResources();

    // Frame 2: SubmitWorldDrawDemand inspects GPUScene + Material and schedules mip-0 fine page.
    feature.SubmitWorldDrawDemand(harness.View, harness.Services);
    EXPECT_GT(feature.ViewResidency(harness.View)->QueuedDemandCount(), 0u);
    harness.Frame->BeginFrame(2u);
    ASSERT_TRUE(feature.DeclareForView(*harness.Frame, harness.View, harness.Services).IsValid());
    harness.ExecuteSubmittedFrame(2u, feature);
    harness.Device->WaitForIdle();
    feature.CollectRetiredResources();

    const VirtualMaterialResolvedPage fineResolved =
        feature.ViewResidency(harness.View)->PageTables().Resolve(8u, 0u, 0u, 0u, 2u);
    EXPECT_NE(fineResolved.PhysicalLayer, kNoPage);
    EXPECT_EQ(0u, fineResolved.ResidentMip);

    harness.Services.Materials().Registry().Unregister(materialGuid);
}

TEST(VirtualMaterialGpuTest, FileBackedStreamingSharedWorldPoolAndDiagnostics)
{
    LiveVirtualMaterialHarness harness;
    if (!harness.Initialize())
        GTEST_SKIP() << "No Vulkan device available";

    const TestUtils::ScopedTempDir tempDir{
        TestUtils::MakeUniqueTempDirectory("ge_vmt_shared_file_stream")};
    const CookedVirtualMaterialBundle cooked =
        CookUniformColorBundle(17u, 256u, 256u, 195u, 75u, 155u);
    const std::vector<uint8_t> serialized = SerializeVirtualMaterialBundle(cooked);
    const std::filesystem::path filePath = tempDir.Path() / "bundle17.vmt";
    {
        std::ofstream out(filePath, std::ios::binary | std::ios::trunc);
        ASSERT_TRUE(out.is_open());
        out.write(reinterpret_cast<const char*>(serialized.data()),
                  static_cast<std::streamsize>(serialized.size()));
    }

    auto& feature = harness.Services.EnsureFeature<VirtualMaterialRenderFeature>();
    feature.SetWorldPoolSharing(42u, true);
    EXPECT_TRUE(feature.IsWorldPoolShared(42u));

    const ViewId viewB =
        harness.Services.Views().AllocateView("VirtualMaterialLive.ViewB", harness.Camera);
    harness.Services.Views().SetViewWorldId(viewB, 42u);
    feature.AttachViewToWorld(harness.View, 42u);
    feature.AttachViewToWorld(viewB, 42u);

    uint32_t admittedId = 0u;
    ASSERT_TRUE(feature.AdmitBundleFromFile(harness.View, filePath, 0u, &admittedId));
    EXPECT_EQ(17u, admittedId);

    const VirtualMaterialGpuPool* poolA = feature.ViewPool(harness.View);
    const VirtualMaterialGpuPool* poolB = feature.ViewPool(viewB);
    ASSERT_NE(poolA, nullptr);
    EXPECT_EQ(poolA, poolB);

    // Frame 1: file-backed tail page streams in once across both sharing views.
    harness.Frame->BeginFrame(1u);
    const VirtualMaterialViewInputs inputsA =
        feature.DeclareForView(*harness.Frame, harness.View, harness.Services);
    const VirtualMaterialViewInputs inputsB =
        feature.DeclareForView(*harness.Frame, viewB, harness.Services);
    ASSERT_TRUE(inputsA.IsValid());
    ASSERT_TRUE(inputsB.IsValid());
    EXPECT_EQ(inputsA.PageTableOffset, inputsB.PageTableOffset);
    harness.ExecuteSubmittedFrame(1u, feature);
    harness.Device->WaitForIdle();
    feature.CollectRetiredResources();

    const VirtualMaterialDiagnosticsReport report = feature.ReportDiagnostics();
    EXPECT_EQ(2u, report.ActiveViewCount);
    ASSERT_EQ(2u, report.Views.size());
    EXPECT_TRUE(report.Views[0].SharedPool);
    EXPECT_TRUE(report.Views[1].SharedPool);
    EXPECT_GT(report.TotalPoolVramBytes, 0u);
    // Shared pool VRAM must be counted once in TotalPoolVramBytes rather than twice.
    EXPECT_EQ(report.Views[0].EstimatedPoolVramBytes, report.TotalPoolVramBytes);
    EXPECT_EQ(1u, report.Views[0].BundleCount);
    EXPECT_EQ(1u, report.Views[0].ResidentBundleIds.size());
    EXPECT_EQ(17u, report.Views[0].ResidentBundleIds[0]);

    // Release first view: sibling view retains live shared pool.
    ASSERT_TRUE(harness.Services.Views().ReleaseView(harness.View));
    EXPECT_EQ(1u, feature.ActiveViewCount());
    EXPECT_EQ(0u, feature.RetiredViewCount());
    EXPECT_NE(nullptr, feature.ViewPool(viewB));

    // Release second view: shared pool retires and drains cleanly.
    ASSERT_TRUE(harness.Services.Views().ReleaseView(viewB));
    feature.OnFrameStreamRetiredRG(*harness.Frame);
    harness.Device->WaitForIdle();
    feature.CollectRetiredResources();
    EXPECT_EQ(0u, feature.ActiveViewCount());
    EXPECT_EQ(0u, feature.RetiredViewCount());
}

TEST(VirtualMaterialGpuTest, Bc7Bc5CompressedPoolUploadAndSampleMatchesExpectedColor)
{
    if (!IsVirtualMaterialBc7Available())
        GTEST_SKIP() << "BC7 virtual material encoder unavailable in this build";
    if (!ShaderCompileService::IsCompilerAvailable())
        GTEST_SKIP() << "Shader compiler unavailable in this build";

    LiveVirtualMaterialHarness harness;
    if (!harness.Initialize())
        GTEST_SKIP() << "No Vulkan device available";

    std::vector<uint8_t> spv;
    std::string err;
    ASSERT_TRUE(CompileVirtualMaterialCompute(kDirectoryLookupProbeShaderSource,
                                              "virtual_material_bc7_probe", spv, nullptr, err))
        << err;

    const uint32_t width = 256u;
    const uint32_t height = 256u;
    const size_t pixelCount = static_cast<size_t>(width) * height;
    std::vector<uint8_t> color(pixelCount * 4u);
    std::vector<uint8_t> normal(pixelCount * 4u);
    std::vector<uint8_t> orm(pixelCount * 4u);
    for (size_t i = 0; i < pixelCount; ++i)
    {
        color[i * 4u + 0u] = 210u;
        color[i * 4u + 1u] = 80u;
        color[i * 4u + 2u] = 140u;
        color[i * 4u + 3u] = 255u;
        normal[i * 4u + 0u] = 128u;
        normal[i * 4u + 1u] = 128u;
        normal[i * 4u + 2u] = 255u;
        normal[i * 4u + 3u] = 255u;
        orm[i * 4u + 0u] = 255u;
        orm[i * 4u + 1u] = 128u;
        orm[i * 4u + 2u] = 0u;
        orm[i * 4u + 3u] = 255u;
    }

    VirtualMaterialCookInput cookIn{};
    cookIn.BundleId = 19u;
    cookIn.Width = width;
    cookIn.Height = height;
    cookIn.ColorRgba8 = color;
    cookIn.NormalRgba8 = normal;
    cookIn.OrmRgba8 = orm;
    cookIn.Encoding = VirtualMaterialEncoding::Bc7Bc5;

    CookedVirtualMaterialBundle cooked{};
    ASSERT_TRUE(CookVirtualMaterialBundle(cookIn, cooked, err)) << err;
    EXPECT_EQ(VirtualMaterialEncoding::Bc7Bc5, cooked.Header.Encoding);

    auto& feature = harness.Services.EnsureFeature<VirtualMaterialRenderFeature>();
    VirtualMaterialPoolBudget budget{};
    budget.Encoding = VirtualMaterialEncoding::Bc7Bc5;
    budget.MaterialTextureBudgetBytes = 32ull * 1024ull * 1024ull;
    budget.ProfileLayerCap = 32u;
    budget.MinUsableLayers = 2u;
    budget.FramesInFlight = 2u;
    budget.MaxReadsPerFrame = 8u;
    budget.MaxUploadsPerFrame = 8u;
    budget.MaxTableUpdatesPerFrame = 16u;
    ASSERT_TRUE(feature.ConfigureView(harness.View, budget, 4u));
    ASSERT_TRUE(feature.AdmitBundle(harness.View, harness.MakeRegistration(cooked)));

    // Frame 1: tail upload.
    harness.Frame->BeginFrame(1u);
    ASSERT_TRUE(feature.DeclareForView(*harness.Frame, harness.View, harness.Services).IsValid());
    harness.ExecuteSubmittedFrame(1u, feature);
    harness.Device->WaitForIdle();
    feature.CollectRetiredResources();

    // Frame 2: fine page (0,0) at mip 0 upload into BC7/BC5 physical pool.
    feature.SubmitUvDemand(harness.View, 19u, 0.0f, 0.0f, 1.0f, 1.0f, 0u, 1.0f, 1.0f);
    // Frame 2: submit demand once tail is resident so fine mip 0 streams in cleanly.
    feature.SubmitWorldDrawDemand(harness.View, harness.Services);
    harness.Frame->BeginFrame(2u);
    ASSERT_TRUE(feature.DeclareForView(*harness.Frame, harness.View, harness.Services).IsValid());
    harness.ExecuteSubmittedFrame(2u, feature);
    harness.Device->WaitForIdle();
    feature.CollectRetiredResources();

    ASSERT_NE(feature.ViewPool(harness.View), nullptr);
    EXPECT_EQ(VirtualMaterialGpuFormat::Bc7Bc5, feature.ViewPool(harness.View)->Format());

    BufferDesc inDesc{};
    inDesc.size = sizeof(ProbeInputGpu);
    inDesc.usage = static_cast<uint32_t>(BufferUsage::Storage);
    inDesc.memoryUsage = BufferMemoryUsage::Upload;
    BufferHandle inBuf = harness.Device->CreateBuffer(inDesc);
    ASSERT_TRUE(inBuf.IsValid());

    BufferDesc outDesc{};
    outDesc.size = sizeof(ProbeOutputGpu);
    outDesc.usage = static_cast<uint32_t>(BufferUsage::Storage);
    outDesc.memoryUsage = BufferMemoryUsage::Readback;
    BufferHandle outBuf = harness.Device->CreateBuffer(outDesc);
    ASSERT_TRUE(outBuf.IsValid());

    void* inMapped = harness.Device->MapBuffer(inBuf);
    ASSERT_NE(inMapped, nullptr);
    const ProbeInputGpu probeInput{0.5f, 0.5f, 0.0f, 19.0f};
    std::memcpy(inMapped, &probeInput, sizeof(probeInput));
    harness.Device->UnmapBuffer(inBuf);

    const DescriptorSetLayoutDesc setLayout{
        .bindings = {
            DescriptorBinding{73u, DescriptorType::StorageBuffer, 1u, kShaderStageCompute},
            DescriptorBinding{74u, DescriptorType::Texture, 1u, kShaderStageCompute},
            DescriptorBinding{75u, DescriptorType::Texture, 1u, kShaderStageCompute},
            DescriptorBinding{76u, DescriptorType::Texture, 1u, kShaderStageCompute},
            DescriptorBinding{77u, DescriptorType::Sampler, 1u, kShaderStageCompute},
            DescriptorBinding{78u, DescriptorType::StorageBuffer, 1u, kShaderStageCompute},
            DescriptorBinding{79u, DescriptorType::StorageBuffer, 1u, kShaderStageCompute},
        },
        .debugName = "VirtualMaterialBc7Probe.Set0",
    };

    ComputePipelineDesc pipeDesc{};
    pipeDesc.DebugName = "VirtualMaterialBc7Probe";
    pipeDesc.ComputeShader = std::make_shared<const std::vector<uint8_t>>(std::move(spv));
    pipeDesc.DescriptorSetLayouts.push_back(harness.Device->InternDescriptorSetLayout(setLayout));
    const PipelineHandle pipe =
        harness.Device->GetOrCreateComputePipeline(harness.Device->InternComputePipeline(pipeDesc));
    ASSERT_TRUE(pipe.IsValid());

    harness.Frame->BeginFrame(3u);
    const VirtualMaterialViewInputs inputs =
        feature.DeclareForView(*harness.Frame, harness.View, harness.Services);
    ASSERT_TRUE(inputs.IsValid());

    const RenderGraph::RGBuffer outRg =
        harness.Frame->ImportExternalBuffer("VM.Bc7Out", outBuf, outDesc.size);
    harness.Frame->MarkOutput(outRg);

    const RenderGraph::RGFrame* activeFrame = harness.Frame.get();
    harness.Frame->AddComputePass(
        "VM.Bc7Sample", 10,
        [inputs, outRg](RenderGraph::RGPassBuilder& b)
        {
            ReadVirtualMaterialInputs(b, inputs, MaterialKeyword::VirtualMaterialTextures);
            b.Write(outRg, RenderGraph::RGBufferWrite::Storage);
            b.PreventCulling();
        },
        [activeFrame, pipe, setLayout, inputs, inBuf, outBuf, inSize = inDesc.size,
         outSize = outDesc.size](RenderGraph::RGContext& ctx)
        {
            ResolvedPassResources resolved{};
            BindVirtualMaterialInputs(*activeFrame, inputs, MaterialKeyword::VirtualMaterialTextures,
                                      resolved);
            IDevice* dev = ctx.GetDevice();
            ASSERT_NE(dev, nullptr);

            DescriptorSetDesc dsDesc{};
            dsDesc.layout = setLayout;
            dsDesc.transient = true;
            const DescriptorSetHandle ds = dev->CreateDescriptorSet(dsDesc);
            ASSERT_TRUE(ds.IsValid());

            const auto table = FindResolvedBuffer(resolved, "VirtualMaterialPageTableBuffer");
            const auto col = FindResolvedTexture(resolved, "ge_virtualMaterialColorPoolTex");
            const auto norm = FindResolvedTexture(resolved, "ge_virtualMaterialNormalPoolTex");
            const auto orm = FindResolvedTexture(resolved, "ge_virtualMaterialOrmPoolTex");
            const auto smp = FindResolvedTexture(resolved, "ge_virtualMaterialSampler");
            const std::array<DescriptorWrite, 7> writes{{
                {.Binding = 73u,
                 .Type = DescriptorType::StorageBuffer,
                 .Buffer = table.Buffer,
                 .Offset = table.Offset,
                 .Range = table.Range},
                {.Binding = 74u, .Type = DescriptorType::Texture, .Texture = col.Texture},
                {.Binding = 75u, .Type = DescriptorType::Texture, .Texture = norm.Texture},
                {.Binding = 76u, .Type = DescriptorType::Texture, .Texture = orm.Texture},
                {.Binding = 77u, .Type = DescriptorType::Sampler, .Sampler = smp.Sampler},
                {.Binding = 78u,
                 .Type = DescriptorType::StorageBuffer,
                 .Buffer = inBuf,
                 .Offset = 0u,
                 .Range = inSize},
                {.Binding = 79u,
                 .Type = DescriptorType::StorageBuffer,
                 .Buffer = outBuf,
                 .Offset = 0u,
                 .Range = outSize},
            }};
            dev->WriteDescriptorSet(ds, writes);
            ctx.Cmd->SetPipeline(pipe);
            ctx.Cmd->BindDescriptorSet(0u, ds, pipe);
            ctx.Cmd->Dispatch(1u, 1u, 1u);
            dev->DestroyDescriptorSet(ds);
        });
    harness.ExecuteSubmittedFrame(3u, feature);
    harness.Device->WaitForIdle();

    const auto* outMapped = static_cast<const ProbeOutputGpu*>(harness.Device->MapBuffer(outBuf));
    ASSERT_NE(outMapped, nullptr);
    EXPECT_EQ(1u, outMapped->Meta[3]);
    EXPECT_EQ(0u, outMapped->Meta[2]);
    EXPECT_NEAR(SrgbByteToLinear(210u), outMapped->Color[0], 0.08f);
    EXPECT_NEAR(SrgbByteToLinear(80u), outMapped->Color[1], 0.08f);
    EXPECT_NEAR(SrgbByteToLinear(140u), outMapped->Color[2], 0.08f);
    harness.Device->UnmapBuffer(outBuf);

    harness.Device->DestroyBuffer(inBuf);
    harness.Device->DestroyBuffer(outBuf);
}

TEST(VirtualMaterialGpuTest, StandardPbrForwardPassSamplesVirtualMaterialAndRefinesFromTailToFine)
{
    const std::filesystem::path shaderRoot =
        std::filesystem::path(GE_RENDERER_REPO_ROOT) / "Engine" / "Modules" / "Rendering" /
        "Shaders";
    const std::filesystem::path stagedShaderDir = TestPaths::StagedRenderingShadersDir();
    if (!std::filesystem::exists(stagedShaderDir) || !std::filesystem::exists(shaderRoot))
        GTEST_SKIP() << "Rendering shader tree not found";
    if (!ShaderCompileService::IsCompilerAvailable())
        GTEST_SKIP() << "Shader compiler unavailable in this build";

    // 1. Verify full `Surfaces/standard_pbr.glsl` compiles with directory mip bias + debug overlay.
    const TestUtils::ScopedTempDir composeCache{
        TestUtils::MakeUniqueTempDirectory("ge_vmt_stdpbr_raster")};
    {
        MaterialDocument doc{};
        doc.materialName = "VirtualMaterialStdPbrRaster";
        doc.lightingModel = "StandardPBR";
        doc.surfaceShader = "Surfaces/standard_pbr.glsl";
        MaterialBuildContext buildContext{};
        buildContext.AdapterShaderDir = stagedShaderDir;
        buildContext.CacheRoot = composeCache.Path() / "StdPbr";
        const MaterialBuildResult composed = BuildMaterialToShaderPackage(
            doc, composeCache.Path() / "VirtualMaterialStdPbrRaster.material",
            "VirtualMaterialStdPbrRaster", buildContext, ShaderSourceKind::SpirV,
            MaterialKeyword::ForwardPlus | MaterialKeyword::VirtualMaterialTextures,
            VertexAttributeFlags::HasPosition | VertexAttributeFlags::HasNormal |
                VertexAttributeFlags::HasUV0);
        ASSERT_TRUE(composed.success);
        ASSERT_NE(composed.package, nullptr);
    }

    // 2. Drive the live WorldPass raster pipeline (`AddWorldPassForView` -> `BindVirtualMaterialInputs`)
    // and read back tail -> fine -> debug overlay frames via `RequestTextureReadbackRG`.
    const char* kRasterVertSource = R"(#version 460
layout(location = 0) out vec2 vUV;
void main()
{
    const vec2 p = vec2((gl_VertexIndex << 1) & 2, gl_VertexIndex & 2);
    vUV = p;
    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}
)";

    const char* kRasterFragSource = R"(#version 460
layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 outColor;

#define GE_VIRTUAL_MATERIAL_TEXTURES
#include "Includes/virtual_material_lookup.glsl"

layout(std140, set = 0, binding = 0) uniform ProbeBundleParams
{
    uvec4 BundleInfo;
};

void main()
{
    bool resolved = false;
    const GE_VirtualMaterialSample s = GE_VirtualMaterialSampleByBundleId(
        BundleInfo.x, vUV, vec2(0.0), vec2(0.0), GE_VirtualMaterialGetDirectoryMipBias(), resolved);
    const uint baseWord = GE_VirtualMaterialFindBundleBaseWord(BundleInfo.x);
    vec3 col = resolved ? s.Color.rgb : vec3(0.0);
    col = GE_VirtualMaterialApplyDebugOverlay(s, resolved, baseWord, vUV, col);
    outColor = vec4(col, 1.0);
}
)";

    ShaderProgramCompileRequest progReq{};
    progReq.debugName = "vm_raster_probe";
    progReq.baseDirectory = shaderRoot;
    progReq.cacheRoot = composeCache.Path() / "FragCache";
    progReq.includeDirs = {shaderRoot / "Includes"};
    ShaderStageCompileSpec vsSpec{};
    vsSpec.stage = "vs";
    vsSpec.sourcePath = shaderRoot / "vm_raster_probe.vert";
    vsSpec.inlineSource = kRasterVertSource;
    ShaderStageCompileSpec fsSpec{};
    fsSpec.stage = "fs";
    fsSpec.sourcePath = shaderRoot / "vm_raster_probe.frag";
    fsSpec.inlineSource = kRasterFragSource;
    progReq.stages = {vsSpec, fsSpec};
    ShaderProgramCompileResult progRes{};
    std::string compErr;
    ASSERT_TRUE(ShaderCompileService::CompileProgramToCache(progReq, ShaderSourceKind::SpirV,
                                                            progRes, &compErr))
        << compErr;
    const auto itVs = progRes.stageBytes.find("vs");
    const auto itFs = progRes.stageBytes.find("fs");
    ASSERT_NE(itVs, progRes.stageBytes.end());
    ASSERT_NE(itFs, progRes.stageBytes.end());
    const ShaderMeta rasterMeta = std::move(progRes.meta);

    LiveVirtualMaterialHarness harness;
    if (!harness.Initialize())
        GTEST_SKIP() << "No Vulkan device available";

    GraphicsPipelineDesc gpDesc{};
    gpDesc.VertexShader = std::make_shared<const std::vector<uint8_t>>(itVs->second);
    gpDesc.PixelShader = std::make_shared<const std::vector<uint8_t>>(itFs->second);
    gpDesc.Rasterization.cullMode = CullModeFlagBits::None;
    gpDesc.ColorBlend.attachments.emplace_back();
    for (const auto& setLayout : MaterialBuilder::BuildSetLayouts(rasterMeta))
        gpDesc.DescriptorSetLayouts.push_back(harness.Device->InternDescriptorSetLayout(setLayout));
    const GraphicsPipelineId rasterPipeId = harness.Device->InternGraphicsPipeline(gpDesc);
    ASSERT_TRUE(rasterPipeId.IsValid());

    const std::array<uint16_t, 3> triIndices{0u, 1u, 2u};
    BufferDesc ibDesc{};
    ibDesc.size = sizeof(triIndices);
    ibDesc.usage = static_cast<uint32_t>(BufferUsage::Index | BufferUsage::TransferDst);
    ibDesc.memoryUsage = BufferMemoryUsage::Upload;
    const BufferHandle ibBuf = harness.Device->CreateBuffer(ibDesc);
    ASSERT_TRUE(ibBuf.IsValid());
    harness.Device->UpdateBuffer(ibBuf, 0u, sizeof(triIndices), triIndices.data());

    const uint32_t bundleUboData[4]{11u, 0u, 0u, 0u};
    BufferDesc uboDesc{};
    uboDesc.size = sizeof(bundleUboData);
    uboDesc.usage = static_cast<uint32_t>(BufferUsage::Uniform | BufferUsage::TransferDst);
    uboDesc.memoryUsage = BufferMemoryUsage::Upload;
    const BufferHandle uboBuf = harness.Device->CreateBuffer(uboDesc);
    ASSERT_TRUE(uboBuf.IsValid());
    harness.Device->UpdateBuffer(uboBuf, 0u, sizeof(bundleUboData), bundleUboData);

    // Distinct fine (blue) vs tail (red) page bundle via custom PayloadProvider.
    const CookedVirtualMaterialBundle blueRef =
        CookUniformColorBundle(11u, 256u, 256u, 20u, 40u, 220u);
    const CookedVirtualMaterialBundle redRef =
        CookUniformColorBundle(11u, 256u, 256u, 220u, 30u, 30u);
    std::vector<uint8_t> blueMip0Payload;
    std::vector<uint8_t> redTailPayload;
    std::string payloadErr;
    ASSERT_TRUE(ReadVirtualMaterialPagePayload(blueRef.PayloadBytes, blueRef.Header, 0u, 0u, 0u,
                                               blueMip0Payload, payloadErr));
    ASSERT_TRUE(ReadVirtualMaterialPagePayload(redRef.PayloadBytes, redRef.Header,
                                               redRef.Header.TailStartMip, 0u, 0u, redTailPayload,
                                               payloadErr));

    auto& feature = harness.Services.EnsureFeature<VirtualMaterialRenderFeature>();
    VirtualMaterialBundleRegistration reg{};
    reg.Header = blueRef.Header;
    reg.PayloadProvider = [blueMip0Payload, redTailPayload, tailMip = blueRef.Header.TailStartMip](
                              const VirtualMaterialPageKey& key,
                              std::vector<uint8_t>& outPayload) -> bool
    {
        outPayload = (key.MipLevel >= tailMip) ? redTailPayload : blueMip0Payload;
        return !outPayload.empty();
    };
    ASSERT_TRUE(feature.AdmitBundle(harness.View, reg));

    uint32_t paramsBinding = 0u;
    DescriptorType paramsType = DescriptorType::UniformBuffer;
    ASSERT_TRUE(TryGetSet0BindingByName(rasterMeta, "ProbeBundleParams", paramsBinding, paramsType));
    (void)paramsBinding;
    (void)paramsType;
    const StringId paramsBindingName = HashStringId("ProbeBundleParams");
    const DrawBindings::BufferEntry paramsOverride{paramsBindingName, uboBuf, 0u, sizeof(bundleUboData)};

    const GUID matGuid = GUID::Generate();
    Material* mat = harness.Services.Materials().RegisterMaterialFromDocument(
        matGuid, MaterialDocument::CreateDefaultPBR("VmRasterProbe"));
    ASSERT_NE(mat, nullptr);
    mat->SetVirtualMaterialBundleId(11u);

    DrawCommand drawCmd{};
    drawCmd.Material = mat;
    drawCmd.InternedPipeline = rasterPipeId;
    drawCmd.PipelineMeta = &rasterMeta;
    drawCmd.Geometry.AltGeom.IB = ibBuf;
    drawCmd.Geometry.AltGeom.IndexType = IndexType::Uint16;
    drawCmd.Bindings.Buffers = {&paramsOverride, 1u};
    drawCmd.IndexCount = 3u;
    drawCmd.InstanceCount = 1u;

    const auto renderAndReadbackPixel = [&harness, &feature, &drawCmd](
                                            uint64_t frameIdx, std::array<uint8_t, 4>& outRgba)
    {
        ASSERT_TRUE(harness.Device->BeginFrame());
        harness.Frame->BeginFrame(frameIdx);
        harness.Services.Materials().BeginFrame();
        harness.Services.BeginWorldDrawFrame();
        harness.Services.GetPerFrameWritePool().BeginFrame(static_cast<uint32_t>(frameIdx));
        harness.Services.BuildWorldBatchKeys();
        harness.Services.Materials().FinalizeFrameBuffers();

        TextureDesc targetDesc{};
        targetDesc.width = 4u;
        targetDesc.height = 4u;
        targetDesc.format = static_cast<uint32_t>(TextureFormat::RGBA8_UNORM);
        targetDesc.usage =
            static_cast<uint32_t>(TextureUsage::RenderTarget | TextureUsage::ShaderResource |
                                  TextureUsage::TransferSrc);
        const RenderGraph::RGTexture target =
            harness.Frame->CreateTexture("VmRaster.Color", targetDesc);

        harness.Services.EmitForwardCommand(harness.View, drawCmd, ForwardDrawDepth::ColourPass);
        RenderServices::WorldPassTargetsRG passTargets{};
        passTargets.Color = target;
        ASSERT_TRUE(harness.Services
                        .AddWorldPassForView(*harness.Frame, harness.View, passTargets,
                                             MaterialKeyword::None)
                        .Pass.IsValid());

        const auto ticket =
            RequestTextureReadbackRG(harness.Device.get(), *harness.Frame, target, "VmRaster.Read");
        ASSERT_TRUE(ticket);

        harness.ExecuteSubmittedFrame(frameIdx, feature);
        OnFrameSubmittedReadbacksRG(*harness.Frame, harness.Frame->SubmissionToken());
        harness.Device->Present();
        harness.Device->WaitForIdle();
        feature.CollectRetiredResources();

        ViewReadbackResult rb{};
        ASSERT_TRUE(ticket->TryGet(rb));
        ASSERT_GE(rb.pixels.size(), 4u);
        outRgba = {rb.pixels[0], rb.pixels[1], rb.pixels[2], rb.pixels[3]};
    };

    // Frame 1: tail resident only -> red-dominant.
    std::array<uint8_t, 4> pxTail{};
    ASSERT_NO_FATAL_FAILURE(renderAndReadbackPixel(1u, pxTail));
    EXPECT_TRUE(feature.ViewResidency(harness.View)->IsBundleVirtualReady(11u));
    EXPECT_GT(pxTail[0], pxTail[2] + 60u);

    // Frame 2: fine mip 0 streams in -> blue-dominant.
    feature.SubmitUvDemand(harness.View, 11u, 0.0f, 0.0f, 1.0f, 1.0f, 0u, 1.0f, 1.0f);
    std::array<uint8_t, 4> pxFine{};
    ASSERT_NO_FATAL_FAILURE(renderAndReadbackPixel(2u, pxFine));
    EXPECT_GT(pxFine[2], pxFine[0] + 60u);

    // Frame 3: FallbackTint debug overlay shifts fine page towards green.
    feature.SetDebugMode(harness.View, VirtualMaterialDebugMode::FallbackTint);
    EXPECT_EQ(VirtualMaterialDebugMode::FallbackTint, feature.GetDebugMode(harness.View));
    std::array<uint8_t, 4> pxOverlay{};
    ASSERT_NO_FATAL_FAILURE(renderAndReadbackPixel(3u, pxOverlay));
    EXPECT_GT(pxOverlay[1], pxFine[1] + 50u);

    harness.Services.Materials().Registry().Unregister(matGuid);
    harness.Device->DestroyBuffer(ibBuf);
    harness.Device->DestroyBuffer(uboBuf);
}

TEST(VirtualMaterialGpuTest, TileFeedbackComputePassStreamsPagesFromDepthAndActiveInstances)
{
    LiveVirtualMaterialHarness harness;
    if (!harness.Initialize())
        GTEST_SKIP() << "No Vulkan device available";
    if (!harness.Services.Textures().IsBindlessEnabled())
        GTEST_SKIP() << "Bindless unavailable — MaterialParams packing requires it";

    // Reverse-Z perspective camera looking down -Z from origin.
    CameraData camData{};
    camData.view = Matrix4x4::Identity();
    const float nearZ = 0.1f;
    const float farZ = 100.0f;
    const float f = 1.0f / std::tan(0.5f * 1.04719755f); // 60 deg FOV
    glm::mat4 proj(0.0f);
    proj[0][0] = f;
    proj[1][1] = f;
    proj[2][2] = nearZ / (farZ - nearZ);
    proj[2][3] = -1.0f;
    proj[3][2] = (farZ * nearZ) / (farZ - nearZ);
    camData.proj = Matrix4x4(proj);
    camData.viewProj = camData.proj * camData.view;
    harness.Services.Views().SetCameraData(
        harness.Camera, ::GameEngine::Tests::TestCameraWithEye(camData), {nearZ, farZ});

    auto& feature = harness.Services.EnsureFeature<VirtualMaterialRenderFeature>();
    const CookedVirtualMaterialBundle cooked =
        CookUniformColorBundle(29u, 256u, 256u, 110u, 220u, 130u);

    MaterialDocument doc{};
    doc.materialName = "VirtualMaterialTileFeedbackProbe";
    doc.lightingModel = "StandardPBR";
    doc.surfaceShader = "Surfaces/standard_pbr.glsl";
    const GUID matGuid = GUID::Generate();
    Material* mat = harness.Services.Materials().RegisterMaterialFromDocument(matGuid, doc);
    ASSERT_NE(mat, nullptr);
    ASSERT_TRUE(feature.AdmitMaterialBundle(harness.View, *mat, harness.MakeRegistration(cooked)));

    harness.Services.BeginWorldDrawFrame();
    harness.Services.GetPerFrameWritePool().BeginFrame(0u);
    harness.Services.BuildWorldBatchKeys();
    harness.Services.Materials().FinalizeFrameBuffers();
    const uint32_t gpuMatIndex = mat->GetGpuSceneMaterialIndex();
    ASSERT_NE(gpuMatIndex, Material::kInvalidSSBOIndex);

    GPUScene& scene = *harness.Services.GetGPUScene();
    GPUInstance instance{};
    instance.meshIndex = 0u;
    instance.materialIndex = gpuMatIndex;
    instance.flags = PackWorldKey16(42u) << 16u;
    instance.renderLayerMask = RenderLayerMask::Default().Bits;
    instance.boundingCenter = Mathematics::Vector3(0.0f, 0.0f, -5.0f);
    instance.boundingRadius = 4.0f;
    scene.AddInstance(instance);

    // Depth texture cleared to exact reverse-Z NDC depth of z = -5.0 (~0.02) at 256x256 resolution
    // so screen-space UV derivatives reflect sub-texel mip-0 coverage.
    const float z = 5.0f;
    const float reverseZDepth = ((proj[2][2] * -z) + proj[3][2]) / z;
    constexpr uint32_t kDepthDim = 256u;
    TextureDesc depthDesc{};
    depthDesc.width = kDepthDim;
    depthDesc.height = kDepthDim;
    depthDesc.format = static_cast<uint32_t>(TextureFormat::R32_FLOAT);
    depthDesc.usage =
        static_cast<uint32_t>(TextureUsage::ShaderResource | TextureUsage::TransferDst);
    TextureHandle depthTex = harness.Device->CreateTexture(depthDesc);
    ASSERT_TRUE(depthTex.IsValid());

    const std::vector<float> depthPixels(kDepthDim * kDepthDim, reverseZDepth);
    BufferDesc stagingDesc{};
    stagingDesc.size = depthPixels.size() * sizeof(float);
    stagingDesc.usage = static_cast<uint32_t>(BufferUsage::TransferSrc);
    stagingDesc.memoryUsage = BufferMemoryUsage::Upload;
    BufferHandle depthStaging = harness.Device->CreateBuffer(stagingDesc);
    ASSERT_TRUE(depthStaging.IsValid());
    void* mapped = harness.Device->MapBuffer(depthStaging);
    ASSERT_NE(mapped, nullptr);
    std::memcpy(mapped, depthPixels.data(), stagingDesc.size);
    harness.Device->UnmapBuffer(depthStaging);

    {
        auto cmd = harness.Device->CreateCommandList(IDevice::QueueType::Graphics);
        cmd->Begin();
        cmd->Barrier(ResourceBarrier::CreateTextureBarrier(
            depthTex, ResourceState::Undefined, ResourceState::CopyDest));
        cmd->CopyBufferToTextureSubresource(
            depthStaging, depthTex, 0u, 0u, kDepthDim, kDepthDim, 0u, kDepthDim * sizeof(float), 1u,
            0u, 0u, 0u, ResourceState::CopyDest);
        cmd->Barrier(ResourceBarrier::CreateTextureBarrier(
            depthTex, ResourceState::CopyDest, ResourceState::ShaderResource));
        cmd->End();
        harness.Device->ExecuteCommandLists({cmd.get()});
        harness.Device->WaitForIdle();
    }

    // Frame 1: declare pools/tables + run GPU compute tile feedback pass.
    harness.Frame->BeginFrame(1u);
    ASSERT_TRUE(feature.DeclareForView(*harness.Frame, harness.View, harness.Services).IsValid());
    const RenderGraph::RGTexture rgDepth = harness.Frame->ImportExternalTexture(
        "VM.TileFeedbackDepth", depthTex, ResourceState::ShaderResource, TextureFormat::R32_FLOAT,
        1u, 1u);
    ASSERT_TRUE(
        feature.RecordTileFeedbackPass(*harness.Frame, harness.View, harness.Services, rgDepth, 8u, 128u));
    harness.ExecuteSubmittedFrame(1u, feature);
    harness.Device->WaitForIdle();
    feature.CollectRetiredResources();

    // Frame 2: DeclareForView drains completed GPU tile feedback and streams the requested page.
    harness.Frame->BeginFrame(2u);
    ASSERT_TRUE(feature.DeclareForView(*harness.Frame, harness.View, harness.Services).IsValid());
    EXPECT_GE(feature.TotalFeedbackRequestsProcessed(harness.View), 1u);
    harness.ExecuteSubmittedFrame(2u, feature);
    harness.Device->WaitForIdle();
    feature.CollectRetiredResources();

    EXPECT_GT(feature.ViewResidency(harness.View)->ResidentFinePageCount(), 0u);

    harness.Services.Materials().Registry().Unregister(matGuid);
    harness.Device->DestroyTexture(depthTex);
    harness.Device->DestroyBuffer(depthStaging);
}

TEST(VirtualMaterialGpuTest, AuthoredMaterialBundleCooksFromImageFilesAndAutoAdmits)
{
    const TestUtils::ScopedTempDir tempDir{
        TestUtils::MakeUniqueTempDirectory("ge_vmt_authored_cook")};
    const std::filesystem::path albedoPng = tempDir.Path() / "brick_albedo.png";
    const std::filesystem::path normalPng = tempDir.Path() / "brick_normal.png";
    const std::filesystem::path vmatPath = tempDir.Path() / "Materials" / "brick.vmat";

    std::vector<uint8_t> albedoRgba(256u * 256u * 4u);
    for (size_t i = 0; i < 256u * 256u; ++i)
    {
        albedoRgba[i * 4u + 0u] = 185u;
        albedoRgba[i * 4u + 1u] = 70u;
        albedoRgba[i * 4u + 2u] = 55u;
        albedoRgba[i * 4u + 3u] = 255u;
    }
    // Author normal at 128x128 to exercise Image::ResampleRgba8 alignment to 256x256.
    std::vector<uint8_t> normalRgba(128u * 128u * 4u);
    for (size_t i = 0; i < 128u * 128u; ++i)
    {
        normalRgba[i * 4u + 0u] = 128u;
        normalRgba[i * 4u + 1u] = 128u;
        normalRgba[i * 4u + 2u] = 255u;
        normalRgba[i * 4u + 3u] = 255u;
    }
    ASSERT_TRUE(Image::WritePngFile(albedoPng, albedoRgba, 256u, 256u));
    ASSERT_TRUE(Image::WritePngFile(normalPng, normalRgba, 128u, 128u));

    VirtualMaterialFileCookRequest cookReq{};
    cookReq.BundleId = 53u;
    cookReq.AlbedoPath = albedoPng;
    cookReq.NormalPath = normalPng;
    cookReq.OutputVmatPath = vmatPath;
    cookReq.Encoding = VirtualMaterialEncoding::Rgba8;
    cookReq.WrapMode = VirtualMaterialWrapMode::Repeat;
    cookReq.FallbackToRgba8 = true;
    JobSystem::WorkStealingThreadPool cookPool(2u);
    cookReq.JobPool = &cookPool;
    cookReq.Parallel = true;
    std::string cookErr;
    ASSERT_TRUE(CookVirtualMaterialBundleFromFiles(cookReq, cookErr)) << cookErr;
    EXPECT_TRUE(std::filesystem::exists(vmatPath));

    VirtualMaterialBundleHeader cookedHeader{};
    std::string hdrErr;
    ASSERT_TRUE(ReadVirtualMaterialBundleHeaderFromFile(vmatPath, cookedHeader, hdrErr)) << hdrErr;
    EXPECT_EQ(VirtualMaterialWrapMode::Repeat, cookedHeader.WrapMode);

    // Verify default MaterialDocument omits virtualMaterialBundle and Repeat wrapMode fields when unset.
    const MaterialDocument defaultDoc = MaterialDocument::CreateDefaultPBR("DefaultCheck");
    const nlohmann::json defaultJson = SerializeMaterialDocument(defaultDoc);
    EXPECT_FALSE(defaultJson.contains("virtualMaterialBundle"));
    EXPECT_FALSE(defaultJson.contains("virtualMaterialBundleId"));
    EXPECT_FALSE(defaultJson.contains("virtualMaterialWrapMode"));

    // Verify MaterialDocument serializes and parses virtualMaterialBundle + Repeat wrapMode cleanly.
    MaterialDocument authoredDoc = MaterialDocument::CreateDefaultPBR("BrickVirtual");
    authoredDoc.virtualMaterialBundle = "Materials/brick.vmat";
    authoredDoc.virtualMaterialBundleId = 53u;
    authoredDoc.virtualMaterialWrapMode = MaterialVirtualWrapMode::Repeat;
    const std::string authoredText = SerializeMaterialDocument(authoredDoc).dump(2);

    const GUID matGuid = GUID::Generate();
    MaterialAsset parsedAsset(matGuid, tempDir.Path() / "Materials" / "brick.material");
    ASSERT_TRUE(parsedAsset.LoadFromData(std::span<const uint8_t>(
        reinterpret_cast<const uint8_t*>(authoredText.data()), authoredText.size())));
    EXPECT_EQ("Materials/brick.vmat", parsedAsset.GetDocument().virtualMaterialBundle);
    EXPECT_EQ(53u, parsedAsset.GetDocument().virtualMaterialBundleId);
    EXPECT_EQ(MaterialVirtualWrapMode::Repeat, parsedAsset.GetDocument().virtualMaterialWrapMode);

    LiveVirtualMaterialHarness harness;
    if (!harness.Initialize())
        GTEST_SKIP() << "No Vulkan device available";
    if (!harness.Services.Textures().IsBindlessEnabled())
        GTEST_SKIP() << "Bindless unavailable — MaterialParams packing requires it";

    Material* mat = harness.Services.Materials().RegisterMaterialFromDocument(
        matGuid, parsedAsset.GetDocument());
    ASSERT_NE(mat, nullptr);
    EXPECT_EQ("Materials/brick.vmat", mat->GetVirtualMaterialBundlePath());

    // Simulate zero explicit bundle id so auto-admission reads id from disk header too.
    mat->SetVirtualMaterialBundleId(0u);

    harness.Services.BeginWorldDrawFrame();
    harness.Services.GetPerFrameWritePool().BeginFrame(0u);
    harness.Services.BuildWorldBatchKeys();
    harness.Services.Materials().FinalizeFrameBuffers();

    GPUScene& scene = *harness.Services.GetGPUScene();
    GPUInstance instance{};
    instance.meshIndex = 0u;
    instance.materialIndex = mat->GetGpuSceneMaterialIndex();
    instance.flags = PackWorldKey16(42u) << 16u;
    instance.renderLayerMask = RenderLayerMask::Default().Bits;
    instance.boundingCenter = Mathematics::Vector3(0.0f, 0.0f, -4.0f);
    instance.boundingRadius = 4.0f;
    scene.AddInstance(instance);

    auto& feature = harness.Services.EnsureFeature<VirtualMaterialRenderFeature>();
    feature.SetAssetRoot(tempDir.Path());

    // SubmitWorldDrawDemand auto-admits Materials/brick.vmat and assigns BundleId = 53 from header.
    feature.SubmitWorldDrawDemand(harness.View, harness.Services);
    EXPECT_TRUE(feature.HasAdmittedBundles(harness.View));
    EXPECT_EQ(53u, mat->GetVirtualMaterialBundleId());

    harness.Frame->BeginFrame(1u);
    ASSERT_TRUE(feature.DeclareForView(*harness.Frame, harness.View, harness.Services).IsValid());
    harness.ExecuteSubmittedFrame(1u, feature);
    harness.Device->WaitForIdle();
    feature.CollectRetiredResources();
    EXPECT_TRUE(feature.ViewResidency(harness.View)->IsBundleVirtualReady(53u));

    // Frame 2: submit demand once tail is resident so fine mip 0 streams in cleanly.
    feature.SubmitWorldDrawDemand(harness.View, harness.Services);
    harness.Frame->BeginFrame(2u);
    ASSERT_TRUE(feature.DeclareForView(*harness.Frame, harness.View, harness.Services).IsValid());
    harness.ExecuteSubmittedFrame(2u, feature);
    harness.Device->WaitForIdle();
    feature.CollectRetiredResources();

    const VirtualMaterialResolvedPage fineResolved =
        feature.ViewResidency(harness.View)->PageTables().Resolve(53u, 0u, 0u, 0u, 2u);
    EXPECT_NE(fineResolved.PhysicalLayer, kNoPage);
    EXPECT_EQ(0u, fineResolved.ResidentMip);

    harness.Services.Materials().Registry().Unregister(matGuid);
}

TEST(VirtualMaterialGpuTest, ShaderVariantsWithAlphaTestAndNormalVarianceCompileCleanly)
{
    const std::filesystem::path shaderDir = TestPaths::StagedRenderingShadersDir();
    if (!std::filesystem::exists(shaderDir))
        GTEST_SKIP() << "Staged engine shader tree not found";
    if (!ShaderCompileService::IsCompilerAvailable())
        GTEST_SKIP() << "Shader compiler unavailable in this build";

    const TestUtils::ScopedTempDir cacheRoot{
        TestUtils::MakeUniqueTempDirectory("ge_vmt_alphatest_normvar_compose")};

    MaterialDocument doc{};
    doc.materialName = "VirtualMaterialCutoutAndNormal";
    doc.lightingModel = "StandardPBR";
    doc.surfaceShader = "Surfaces/standard_pbr.glsl";
    MaterialBuildContext buildContext{};
    buildContext.AdapterShaderDir = shaderDir;
    buildContext.CacheRoot = cacheRoot.Path() / "Shaders";

    const MaterialBuildResult cutoutResult = BuildMaterialToShaderPackage(
        doc, cacheRoot.Path() / "VirtualMaterialCutoutAndNormal.material",
        "VirtualMaterialCutoutAndNormal", buildContext, ShaderSourceKind::SpirV,
        MaterialKeyword::ForwardPlus | MaterialKeyword::Shadows | MaterialKeyword::IBL |
            MaterialKeyword::AlphaTest | MaterialKeyword::VirtualMaterialTextures,
        VertexAttributeFlags::HasPosition | VertexAttributeFlags::HasNormal |
            VertexAttributeFlags::HasUV0 | VertexAttributeFlags::HasTangent);
    ASSERT_TRUE(cutoutResult.success);
    ASSERT_NE(cutoutResult.package, nullptr);

    uint32_t tableBinding = 0u;
    DescriptorType tableType = DescriptorType::UniformBuffer;
    EXPECT_TRUE(TryGetSet0BindingByName(cutoutResult.package->meta,
                                        "VirtualMaterialPageTableBuffer", tableBinding, tableType));
    EXPECT_EQ(73u, tableBinding);
}

TEST(VirtualMaterialGpuTest, GpuLookupRepeatWrapModeAndAnisotropicGradSampling)
{
    if (!ShaderCompileService::IsCompilerAvailable())
        GTEST_SKIP() << "Shader compiler unavailable in this build";

    LiveVirtualMaterialHarness harness;
    if (!harness.Initialize())
        GTEST_SKIP() << "No Vulkan device available";

    const char* kWrapGradProbeSource = R"(#version 450

#define GE_VIRTUAL_MATERIAL_TEXTURES 1
#include "virtual_material_lookup.glsl"

struct ProbeInput
{
    vec4 UvBundle;   // xy = uv, z = mipBias, w = uint bundleId
    vec4 Gradients;  // xy = uvDx, zw = uvDy
};

struct ProbeOutput
{
    vec4 Color;
    uvec4 Meta; // x=FineLayer, y=CoarseLayer, z=FineMip, w=resolved
};

layout(std430, set = 0, binding = 78) readonly buffer InBuffer
{
    ProbeInput ProbeInputs[];
};

layout(std430, set = 0, binding = 79) writeonly buffer OutBuffer
{
    ProbeOutput ProbeOutputs[];
};

layout(local_size_x = 1, local_size_y = 1, local_size_z = 1) in;
void main()
{
    const uint idx = gl_GlobalInvocationID.x;
    const ProbeInput inputData = ProbeInputs[idx];
    const uint bundleId = uint(inputData.UvBundle.w + 0.5);
    bool resolved = false;
    const GE_VirtualMaterialSample s = GE_VirtualMaterialSampleByBundleId(
        bundleId, inputData.UvBundle.xy, inputData.Gradients.xy, inputData.Gradients.zw,
        inputData.UvBundle.z, resolved);
    ProbeOutputs[idx].Color = s.Color;
    ProbeOutputs[idx].Meta = uvec4(s.FineLayer, s.CoarseLayer, s.FineMip, resolved ? 1u : 0u);
}
)";

    std::vector<uint8_t> spv;
    std::string err;
    ASSERT_TRUE(CompileVirtualMaterialCompute(kWrapGradProbeSource, "virtual_material_wrap_grad_probe",
                                              spv, nullptr, err))
        << err;

    auto cookHorizontalGradient = [](uint32 bundleId, VirtualMaterialWrapMode wrapMode)
    {
        constexpr uint32 kW = 256u;
        constexpr uint32 kH = 256u;
        const size_t pixels = static_cast<size_t>(kW) * kH;
        std::vector<uint8> color(pixels * 4u);
        std::vector<uint8> normal(pixels * 4u);
        std::vector<uint8> orm(pixels * 4u);
        for (uint32 y = 0; y < kH; ++y)
        {
            for (uint32 x = 0; x < kW; ++x)
            {
                const size_t idx = (static_cast<size_t>(y) * kW + x) * 4u;
                const bool rightHalf = (x >= kW / 2u);
                color[idx + 0u] = rightHalf ? 230u : 20u;
                color[idx + 1u] = 40u;
                color[idx + 2u] = rightHalf ? 20u : 220u;
                color[idx + 3u] = 255u;
                normal[idx + 0u] = 128u;
                normal[idx + 1u] = 128u;
                normal[idx + 2u] = 255u;
                normal[idx + 3u] = 255u;
                orm[idx + 0u] = 255u;
                orm[idx + 1u] = 128u;
                orm[idx + 2u] = 0u;
                orm[idx + 3u] = 255u;
            }
        }
        VirtualMaterialCookInput in;
        in.BundleId = bundleId;
        in.Width = kW;
        in.Height = kH;
        in.ColorRgba8 = color;
        in.NormalRgba8 = normal;
        in.OrmRgba8 = orm;
        in.Encoding = VirtualMaterialEncoding::Rgba8;
        in.WrapMode = wrapMode;
        in.PreserveNormalVariance = false;
        CookedVirtualMaterialBundle cooked;
        std::string cookErr;
        EXPECT_TRUE(CookVirtualMaterialBundle(in, cooked, cookErr)) << cookErr;
        return cooked;
    };

    const CookedVirtualMaterialBundle clampBundle =
        cookHorizontalGradient(10u, VirtualMaterialWrapMode::Clamp);
    // Bundle 5000 exercises sparse binary-search fallback in the V2 directory alongside dense ID 10.
    const CookedVirtualMaterialBundle repeatBundle =
        cookHorizontalGradient(5000u, VirtualMaterialWrapMode::Repeat);

    auto& feature = harness.Services.EnsureFeature<VirtualMaterialRenderFeature>();
    ASSERT_TRUE(feature.AdmitBundle(harness.View, harness.MakeRegistration(clampBundle)));
    ASSERT_TRUE(feature.AdmitBundle(harness.View, harness.MakeRegistration(repeatBundle)));

    struct alignas(16) WrapGradInGpu
    {
        float U = 0.0f;
        float V = 0.0f;
        float MipBias = 0.0f;
        float BundleId = 0.0f;
        float DxX = 0.0f;
        float DxY = 0.0f;
        float DyX = 0.0f;
        float DyY = 0.0f;
    };
    struct alignas(16) WrapGradOutGpu
    {
        float Color[4]{};
        uint32 Meta[4]{};
    };

    const std::array<WrapGradInGpu, 4> probes{{
        {-0.05f, 0.5f, 0.0f, 10.0f, 0.04f, 0.0f, 0.0f, 0.002f},   // Clamp left -> blue
        {1.05f, 0.5f, 0.0f, 10.0f, 0.04f, 0.0f, 0.0f, 0.002f},    // Clamp right -> red
        {-0.05f, 0.5f, 0.0f, 5000.0f, 0.04f, 0.0f, 0.0f, 0.002f}, // Repeat -0.05 -> 0.95 -> red
        {1.05f, 0.5f, 0.0f, 5000.0f, 0.04f, 0.0f, 0.0f, 0.002f},  // Repeat 1.05 -> 0.05 -> blue
    }};

    BufferDesc inDesc{};
    inDesc.size = sizeof(probes);
    inDesc.usage = static_cast<uint32_t>(BufferUsage::Storage | BufferUsage::TransferDst);
    inDesc.memoryUsage = BufferMemoryUsage::Upload;
    BufferHandle inBuf = harness.Device->CreateBuffer(inDesc);
    ASSERT_TRUE(inBuf.IsValid());
    harness.Device->UpdateBuffer(inBuf, 0u, inDesc.size, probes.data());

    BufferDesc outDesc{};
    outDesc.size = sizeof(WrapGradOutGpu) * probes.size();
    outDesc.usage = static_cast<uint32_t>(BufferUsage::Storage);
    outDesc.memoryUsage = BufferMemoryUsage::Readback;
    BufferHandle outBuf = harness.Device->CreateBuffer(outDesc);
    ASSERT_TRUE(outBuf.IsValid());

    const DescriptorSetLayoutDesc setLayout{
        .bindings = {
            DescriptorBinding{73u, DescriptorType::StorageBuffer, 1u, kShaderStageCompute},
            DescriptorBinding{74u, DescriptorType::Texture, 1u, kShaderStageCompute},
            DescriptorBinding{75u, DescriptorType::Texture, 1u, kShaderStageCompute},
            DescriptorBinding{76u, DescriptorType::Texture, 1u, kShaderStageCompute},
            DescriptorBinding{77u, DescriptorType::Sampler, 1u, kShaderStageCompute},
            DescriptorBinding{78u, DescriptorType::StorageBuffer, 1u, kShaderStageCompute},
            DescriptorBinding{79u, DescriptorType::StorageBuffer, 1u, kShaderStageCompute},
        },
        .debugName = "VirtualMaterialWrapGradProbe.Set0",
    };

    ComputePipelineDesc pipeDesc{};
    pipeDesc.DebugName = "VirtualMaterialWrapGradProbe";
    pipeDesc.ComputeShader = std::make_shared<const std::vector<uint8_t>>(std::move(spv));
    pipeDesc.DescriptorSetLayouts.push_back(harness.Device->InternDescriptorSetLayout(setLayout));
    const PipelineHandle pipeline = harness.Device->GetOrCreateComputePipeline(
        harness.Device->InternComputePipeline(pipeDesc));
    ASSERT_TRUE(pipeline.IsValid());

    // Frame 1: pin tails.
    harness.Frame->BeginFrame(1u);
    feature.DeclareFrameStage(*harness.Frame, harness.Services);
    ASSERT_TRUE(feature.DeclareForView(*harness.Frame, harness.View, harness.Services).IsValid());
    harness.ExecuteSubmittedFrame(1u, feature);
    harness.Device->WaitForIdle();
    feature.CollectRetiredResources();

    // Frame 2: dispatch anisotropic grad & wrap probe.
    harness.Frame->BeginFrame(2u);
    feature.DeclareFrameStage(*harness.Frame, harness.Services);
    const VirtualMaterialViewInputs inputs =
        feature.DeclareForView(*harness.Frame, harness.View, harness.Services);
    ASSERT_TRUE(inputs.IsValid());

    const auto outRg = harness.Frame->ImportExternalBuffer("WrapGradOut", outBuf, outDesc.size);
    harness.Frame->MarkOutput(outRg);
    const RenderGraph::RGFrame* activeFrame = harness.Frame.get();
    harness.Frame->AddPass(
        "ProbeWrapAndGrad", PassPhase::kPostProcess,
        [&inputs, outRg](RenderGraph::RGPassBuilder& builder)
        {
            ReadVirtualMaterialInputs(builder, inputs, MaterialKeyword::VirtualMaterialTextures);
            builder.Write(outRg, RenderGraph::RGBufferWrite::Storage);
        },
        [activeFrame, inputs, setLayout, pipeline, inBuf, outBuf,
         inSize = inDesc.size, outSize = outDesc.size](RenderGraph::RGContext& context)
        {
            ResolvedPassResources resolved{};
            BindVirtualMaterialInputs(*activeFrame, inputs, MaterialKeyword::VirtualMaterialTextures,
                                      resolved);
            IDevice* dev = context.GetDevice();
            DescriptorSetDesc setDesc{};
            setDesc.layout = setLayout;
            setDesc.transient = true;
            const DescriptorSetHandle set = dev->CreateDescriptorSet(setDesc);
            ASSERT_TRUE(set.IsValid());
            const auto table = FindResolvedBuffer(resolved, "VirtualMaterialPageTableBuffer");
            const auto col = FindResolvedTexture(resolved, "ge_virtualMaterialColorPoolTex");
            const auto norm = FindResolvedTexture(resolved, "ge_virtualMaterialNormalPoolTex");
            const auto orm = FindResolvedTexture(resolved, "ge_virtualMaterialOrmPoolTex");
            const auto smp = FindResolvedTexture(resolved, "ge_virtualMaterialSampler");
            const std::array<DescriptorWrite, 7> writes{{
                {.Binding = 73u, .Type = DescriptorType::StorageBuffer, .Buffer = table.Buffer,
                 .Offset = table.Offset, .Range = table.Range},
                {.Binding = 74u, .Type = DescriptorType::Texture, .Texture = col.Texture},
                {.Binding = 75u, .Type = DescriptorType::Texture, .Texture = norm.Texture},
                {.Binding = 76u, .Type = DescriptorType::Texture, .Texture = orm.Texture},
                {.Binding = 77u, .Type = DescriptorType::Sampler, .Sampler = smp.Sampler},
                {.Binding = 78u, .Type = DescriptorType::StorageBuffer, .Buffer = inBuf, .Offset = 0u,
                 .Range = inSize},
                {.Binding = 79u, .Type = DescriptorType::StorageBuffer, .Buffer = outBuf, .Offset = 0u,
                 .Range = outSize},
            }};
            dev->WriteDescriptorSet(set, writes);
            context.Cmd->SetPipeline(pipeline);
            context.Cmd->BindDescriptorSet(0u, set, pipeline);
            context.Cmd->Dispatch(4u, 1u, 1u);
            dev->DestroyDescriptorSet(set);
        });

    harness.ExecuteSubmittedFrame(2u, feature);
    harness.Device->WaitForIdle();
    feature.CollectRetiredResources();

    const void* outMapped = harness.Device->MapBuffer(outBuf);
    ASSERT_NE(outMapped, nullptr);
    const auto* results = reinterpret_cast<const WrapGradOutGpu*>(outMapped);
    EXPECT_EQ(1u, results[0].Meta[3]);
    EXPECT_EQ(1u, results[1].Meta[3]);
    EXPECT_EQ(1u, results[2].Meta[3]);
    EXPECT_EQ(1u, results[3].Meta[3]);
    // Clamp -0.05 -> left blue, Clamp 1.05 -> right red.
    EXPECT_GT(results[0].Color[2], results[0].Color[0] + 0.1f);
    EXPECT_GT(results[1].Color[0], results[1].Color[2] + 0.1f);
    // Repeat -0.05 -> wraps to right red, Repeat 1.05 -> wraps to left blue.
    EXPECT_GT(results[2].Color[0], results[2].Color[2] + 0.1f);
    EXPECT_GT(results[3].Color[2], results[3].Color[0] + 0.1f);
    harness.Device->UnmapBuffer(outBuf);

    harness.Device->DestroyBuffer(inBuf);
    harness.Device->DestroyBuffer(outBuf);
}

TEST(VirtualMaterialGpuTest, AsyncBackgroundFetchAndSkippedUnchangedPageTableUploads)
{
    LiveVirtualMaterialHarness harness;
    if (!harness.Initialize())
        GTEST_SKIP() << "No Vulkan device available";

    JobSystem::WorkStealingThreadPool workerPool(2u);
    auto& feature = harness.Services.EnsureFeature<VirtualMaterialRenderFeature>();
    feature.SetJobSystem(&workerPool);
    feature.SetAsyncPageFetchEnabled(true);

    const CookedVirtualMaterialBundle refBundle = CookUniformColorBundle(31u, 256u, 256u, 50u, 200u, 80u);
    std::atomic<uint32_t> providerCalls{0u};
    VirtualMaterialBundleRegistration asyncReg{};
    asyncReg.Header = refBundle.Header;
    asyncReg.PayloadProvider = [&refBundle, &providerCalls](
                                   const VirtualMaterialPageKey& key,
                                   std::vector<uint8_t>& outPayload) -> bool
    {
        providerCalls.fetch_add(1u, std::memory_order_relaxed);
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
        std::string err;
        return ReadVirtualMaterialPagePayload(refBundle.PayloadBytes, refBundle.Header,
                                              key.MipLevel, key.PageX, key.PageY, outPayload, err);
    };
    ASSERT_TRUE(feature.AdmitBundle(harness.View, asyncReg));

    // Frame 1: DeclareForView dispatches PayloadProvider asynchronously without blocking upload.
    harness.Frame->BeginFrame(1u);
    feature.DeclareFrameStage(*harness.Frame, harness.Services);
    ASSERT_TRUE(feature.DeclareForView(*harness.Frame, harness.View, harness.Services).IsValid());
    harness.ExecuteSubmittedFrame(1u, feature);
    harness.Device->WaitForIdle();
    feature.CollectRetiredResources();

    feature.WaitForPendingFetches();
    EXPECT_GE(providerCalls.load(std::memory_order_relaxed), 1u);

    // Frame 2: ready async tail payload drains and uploads.
    harness.Frame->BeginFrame(2u);
    feature.DeclareFrameStage(*harness.Frame, harness.Services);
    ASSERT_TRUE(feature.DeclareForView(*harness.Frame, harness.View, harness.Services).IsValid());
    harness.ExecuteSubmittedFrame(2u, feature);
    harness.Device->WaitForIdle();
    feature.CollectRetiredResources();
    EXPECT_EQ(1u, feature.TotalPagesUploaded(harness.View));
    ASSERT_TRUE(feature.ViewResidency(harness.View)->IsBundleVirtualReady(31u));

    // Parked frames across the entire ring skip redundant PackFrameTableWordsWithDirectory + CopyBuffer.
    for (uint64_t f = 3u; f <= 10u; ++f)
    {
        harness.Frame->BeginFrame(f);
        feature.DeclareFrameStage(*harness.Frame, harness.Services);
        ASSERT_TRUE(feature.DeclareForView(*harness.Frame, harness.View, harness.Services).IsValid());
        harness.ExecuteSubmittedFrame(f, feature);
        harness.Device->WaitForIdle();
        feature.CollectRetiredResources();
    }

    const auto report = feature.ReportDiagnostics();
    ASSERT_FALSE(report.Views.empty());
    EXPECT_GT(report.Views[0].SkippedUnchangedTableUploads, 0u);
    feature.SetJobSystem(nullptr);
}

TEST(VirtualMaterialGpuTest, TailGrowthMigratesLivePhysicalLayersNonDestructively)
{
    if (!ShaderCompileService::IsCompilerAvailable())
        GTEST_SKIP() << "Shader compiler unavailable in this build";

    LiveVirtualMaterialHarness harness;
    if (!harness.Initialize())
        GTEST_SKIP() << "No Vulkan device available";

    std::vector<uint8_t> spv;
    std::string err;
    ASSERT_TRUE(CompileVirtualMaterialCompute(kDirectoryLookupProbeShaderSource,
                                              "virtual_material_migration_probe", spv, nullptr, err))
        << err;

    auto& feature = harness.Services.EnsureFeature<VirtualMaterialRenderFeature>();
    VirtualMaterialPoolBudget budget{};
    budget.Encoding = VirtualMaterialEncoding::Rgba8;
    budget.MaterialTextureBudgetBytes = 64ull * 1024ull * 1024ull;
    budget.ProfileLayerCap = 4u;
    budget.MinUsableLayers = 2u;
    budget.FramesInFlight = 2u;
    budget.MaxReadsPerFrame = 8u;
    budget.MaxUploadsPerFrame = 8u;
    budget.MaxTableUpdatesPerFrame = 16u;
    // Start with only 1 tail layer reserved so adding a 2nd bundle grows tail layers (1 -> 2).
    ASSERT_TRUE(feature.ConfigureView(harness.View, budget, 1u, 42u));

    const CookedVirtualMaterialBundle bundleRed = CookUniformColorBundle(1u, 256u, 256u, 220u, 30u, 30u);
    ASSERT_TRUE(feature.AdmitBundle(harness.View, harness.MakeRegistration(bundleRed)));

    // Frame 1: upload red tail.
    harness.Frame->BeginFrame(1u);
    feature.DeclareFrameStage(*harness.Frame, harness.Services);
    ASSERT_TRUE(feature.DeclareForView(*harness.Frame, harness.View, harness.Services).IsValid());
    harness.ExecuteSubmittedFrame(1u, feature);
    harness.Device->WaitForIdle();
    feature.CollectRetiredResources();

    // Frame 2: upload fine mip 0 for red bundle.
    const std::vector<VirtualMaterialPageKey> fineReq{
        VirtualMaterialPageKey{1u, 1u, 0u, 0u, 0u},
    };
    feature.SubmitFeedbackRequests(harness.View, fineReq, 1.0f);
    harness.Frame->BeginFrame(2u);
    feature.DeclareFrameStage(*harness.Frame, harness.Services);
    ASSERT_TRUE(feature.DeclareForView(*harness.Frame, harness.View, harness.Services).IsValid());
    harness.ExecuteSubmittedFrame(2u, feature);
    harness.Device->WaitForIdle();
    feature.CollectRetiredResources();
    ASSERT_EQ(1u, feature.ViewResidency(harness.View)->ResidentFinePageCount());

    // Frame 3: admit green bundle, overflowing ReservedTailLayers (1 -> 2) and triggering live migration.
    const CookedVirtualMaterialBundle bundleGreen =
        CookUniformColorBundle(2u, 256u, 256u, 30u, 210u, 45u);
    ASSERT_TRUE(feature.AdmitBundle(harness.View, harness.MakeRegistration(bundleGreen)));

    harness.Frame->BeginFrame(3u);
    feature.DeclareFrameStage(*harness.Frame, harness.Services);
    const VirtualMaterialViewInputs inputs =
        feature.DeclareForView(*harness.Frame, harness.View, harness.Services);
    ASSERT_TRUE(inputs.IsValid());

    const auto diagAfterResize = feature.ReportDiagnostics();
    ASSERT_FALSE(diagAfterResize.Views.empty());
    EXPECT_EQ(1u, diagAfterResize.Views[0].PoolMigrationCount);
    EXPECT_EQ(1u, feature.ViewResidency(harness.View)->ResidentFinePageCount());

    BufferDesc inDesc{};
    inDesc.size = sizeof(ProbeInputGpu) * 2u;
    inDesc.usage = static_cast<uint32_t>(BufferUsage::Storage | BufferUsage::TransferDst);
    inDesc.memoryUsage = BufferMemoryUsage::Upload;
    BufferHandle inBuf = harness.Device->CreateBuffer(inDesc);
    ASSERT_TRUE(inBuf.IsValid());
    const std::array<ProbeInputGpu, 2> probes{{
        {0.15f, 0.15f, 0.0f, 1.0f}, // Bundle 1 migrated fine mip 0 -> still red
        {0.5f, 0.5f, 1.0f, 2.0f},   // Bundle 2 new tail -> green
    }};
    harness.Device->UpdateBuffer(inBuf, 0u, inDesc.size, probes.data());

    BufferDesc outDesc{};
    outDesc.size = sizeof(ProbeOutputGpu) * 2u;
    outDesc.usage = static_cast<uint32_t>(BufferUsage::Storage);
    outDesc.memoryUsage = BufferMemoryUsage::Readback;
    BufferHandle outBuf = harness.Device->CreateBuffer(outDesc);
    ASSERT_TRUE(outBuf.IsValid());

    const DescriptorSetLayoutDesc setLayout{
        .bindings = {
            DescriptorBinding{73u, DescriptorType::StorageBuffer, 1u, kShaderStageCompute},
            DescriptorBinding{74u, DescriptorType::Texture, 1u, kShaderStageCompute},
            DescriptorBinding{75u, DescriptorType::Texture, 1u, kShaderStageCompute},
            DescriptorBinding{76u, DescriptorType::Texture, 1u, kShaderStageCompute},
            DescriptorBinding{77u, DescriptorType::Sampler, 1u, kShaderStageCompute},
            DescriptorBinding{78u, DescriptorType::StorageBuffer, 1u, kShaderStageCompute},
            DescriptorBinding{79u, DescriptorType::StorageBuffer, 1u, kShaderStageCompute},
        },
        .debugName = "VirtualMaterialMigrationProbe.Set0",
    };

    ComputePipelineDesc pipeDesc{};
    pipeDesc.DebugName = "VirtualMaterialMigrationProbe";
    pipeDesc.ComputeShader = std::make_shared<const std::vector<uint8_t>>(std::move(spv));
    pipeDesc.DescriptorSetLayouts.push_back(harness.Device->InternDescriptorSetLayout(setLayout));
    const PipelineHandle pipeline = harness.Device->GetOrCreateComputePipeline(
        harness.Device->InternComputePipeline(pipeDesc));
    ASSERT_TRUE(pipeline.IsValid());

    const auto outRg = harness.Frame->ImportExternalBuffer("MigrationOut", outBuf, outDesc.size);
    harness.Frame->MarkOutput(outRg);
    const RenderGraph::RGFrame* activeFrame = harness.Frame.get();
    harness.Frame->AddPass(
        "ProbeMigratedLayers", PassPhase::kPostProcess,
        [&inputs, outRg](RenderGraph::RGPassBuilder& builder)
        {
            ReadVirtualMaterialInputs(builder, inputs, MaterialKeyword::VirtualMaterialTextures);
            builder.Write(outRg, RenderGraph::RGBufferWrite::Storage);
        },
        [activeFrame, inputs, setLayout, pipeline, inBuf, outBuf,
         inSize = inDesc.size, outSize = outDesc.size](RenderGraph::RGContext& context)
        {
            ResolvedPassResources resolved{};
            BindVirtualMaterialInputs(*activeFrame, inputs, MaterialKeyword::VirtualMaterialTextures,
                                      resolved);
            IDevice* dev = context.GetDevice();
            DescriptorSetDesc setDesc{};
            setDesc.layout = setLayout;
            setDesc.transient = true;
            const DescriptorSetHandle set = dev->CreateDescriptorSet(setDesc);
            ASSERT_TRUE(set.IsValid());
            const auto table = FindResolvedBuffer(resolved, "VirtualMaterialPageTableBuffer");
            const auto col = FindResolvedTexture(resolved, "ge_virtualMaterialColorPoolTex");
            const auto norm = FindResolvedTexture(resolved, "ge_virtualMaterialNormalPoolTex");
            const auto orm = FindResolvedTexture(resolved, "ge_virtualMaterialOrmPoolTex");
            const auto smp = FindResolvedTexture(resolved, "ge_virtualMaterialSampler");
            const std::array<DescriptorWrite, 7> writes{{
                {.Binding = 73u, .Type = DescriptorType::StorageBuffer, .Buffer = table.Buffer,
                 .Offset = table.Offset, .Range = table.Range},
                {.Binding = 74u, .Type = DescriptorType::Texture, .Texture = col.Texture},
                {.Binding = 75u, .Type = DescriptorType::Texture, .Texture = norm.Texture},
                {.Binding = 76u, .Type = DescriptorType::Texture, .Texture = orm.Texture},
                {.Binding = 77u, .Type = DescriptorType::Sampler, .Sampler = smp.Sampler},
                {.Binding = 78u, .Type = DescriptorType::StorageBuffer, .Buffer = inBuf, .Offset = 0u,
                 .Range = inSize},
                {.Binding = 79u, .Type = DescriptorType::StorageBuffer, .Buffer = outBuf, .Offset = 0u,
                 .Range = outSize},
            }};
            dev->WriteDescriptorSet(set, writes);
            context.Cmd->SetPipeline(pipeline);
            context.Cmd->BindDescriptorSet(0u, set, pipeline);
            context.Cmd->Dispatch(2u, 1u, 1u);
            dev->DestroyDescriptorSet(set);
        });

    harness.ExecuteSubmittedFrame(3u, feature);
    harness.Device->WaitForIdle();
    feature.CollectRetiredResources();

    const void* outMapped = harness.Device->MapBuffer(outBuf);
    ASSERT_NE(outMapped, nullptr);
    const auto* results = reinterpret_cast<const ProbeOutputGpu*>(outMapped);
    EXPECT_EQ(1u, results[0].Meta[3]);
    EXPECT_EQ(1u, results[1].Meta[3]);
    EXPECT_EQ(0u, results[0].Meta[2]); // Migrated fine mip 0 stayed resident!
    EXPECT_GT(results[0].Color[0], results[0].Color[1] + 0.1f);
    EXPECT_GT(results[1].Color[1], results[1].Color[0] + 0.1f);
    harness.Device->UnmapBuffer(outBuf);

    harness.Device->DestroyBuffer(inBuf);
    harness.Device->DestroyBuffer(outBuf);
}

TEST(VirtualMaterialGpuTest, TileFeedbackRequestsPagesOnVerticalWallAndBeyond256Instances)
{
    LiveVirtualMaterialHarness harness;
    if (!harness.Initialize())
        GTEST_SKIP() << "No Vulkan device available";
    if (!harness.Services.Textures().IsBindlessEnabled())
        GTEST_SKIP() << "Bindless unavailable — MaterialParams packing requires it";

    CameraData camData{};
    camData.view = Matrix4x4::Identity();
    const float nearZ = 0.1f;
    const float farZ = 200.0f;
    const float f = 1.0f / std::tan(0.5f * 1.04719755f);
    glm::mat4 proj(0.0f);
    proj[0][0] = f;
    proj[1][1] = f;
    proj[2][2] = nearZ / (farZ - nearZ);
    proj[2][3] = -1.0f;
    proj[3][2] = (farZ * nearZ) / (farZ - nearZ);
    camData.proj = Matrix4x4(proj);
    camData.viewProj = camData.proj * camData.view;
    harness.Services.Views().SetCameraData(
        harness.Camera, ::GameEngine::Tests::TestCameraWithEye(camData), {nearZ, farZ});

    auto& feature = harness.Services.EnsureFeature<VirtualMaterialRenderFeature>();
    const CookedVirtualMaterialBundle cookedWall =
        CookUniformColorBundle(44u, 512u, 512u, 90u, 180u, 220u);

    MaterialDocument doc{};
    doc.materialName = "VirtualMaterialWallProbe";
    doc.lightingModel = "StandardPBR";
    doc.surfaceShader = "Surfaces/standard_pbr.glsl";
    const GUID matGuid = GUID::Generate();
    Material* mat = harness.Services.Materials().RegisterMaterialFromDocument(matGuid, doc);
    ASSERT_NE(mat, nullptr);
    ASSERT_TRUE(
        feature.AdmitMaterialBundle(harness.View, *mat, harness.MakeRegistration(cookedWall)));

    harness.Services.BeginWorldDrawFrame();
    harness.Services.GetPerFrameWritePool().BeginFrame(0u);
    harness.Services.BuildWorldBatchKeys();
    harness.Services.Materials().FinalizeFrameBuffers();
    const uint32_t gpuMatIndex = mat->GetGpuSceneMaterialIndex();
    ASSERT_NE(gpuMatIndex, Material::kInvalidSSBOIndex);

    GPUScene& scene = *harness.Services.GetGPUScene();
    // Prepend 300 instances > old 256 cap (both off-frustum and distant visible) before the wall.
    for (uint32_t i = 0u; i < 300u; ++i)
    {
        GPUInstance filler{};
        filler.meshIndex = 0u;
        filler.materialIndex = gpuMatIndex;
        filler.flags = PackWorldKey16(42u) << 16u;
        filler.renderLayerMask = RenderLayerMask::Default().Bits;
        filler.transform = Matrix4x4::Identity();
        filler.boundingCenter =
            (i < 200u) ? Mathematics::Vector3(40.0f + static_cast<float>(i), 0.0f, 10.0f)
                       : Mathematics::Vector3(static_cast<float>((i % 10u) * 5u) - 22.0f, 0.0f, -150.0f);
        filler.boundingRadius = 0.5f;
        scene.AddInstance(filler);
    }

    GPUInstance wall{};
    wall.meshIndex = 0u;
    wall.materialIndex = gpuMatIndex;
    wall.flags = PackWorldKey16(42u) << 16u;
    wall.renderLayerMask = RenderLayerMask::Default().Bits;
    wall.transform = Matrix4x4::Identity();
    wall.boundingCenter = Mathematics::Vector3(0.0f, 0.0f, -4.5f);
    wall.boundingRadius = 4.0f;
    scene.AddInstance(wall);

    // Depth texture representing a vertical wall facing the camera at z = -4.5.
    const float zWall = 4.5f;
    const float reverseZDepth = ((proj[2][2] * -zWall) + proj[3][2]) / zWall;
    constexpr uint32_t kWallDepthDim = 256u;
    TextureDesc depthDesc{};
    depthDesc.width = kWallDepthDim;
    depthDesc.height = kWallDepthDim;
    depthDesc.format = static_cast<uint32_t>(TextureFormat::R32_FLOAT);
    depthDesc.usage =
        static_cast<uint32_t>(TextureUsage::ShaderResource | TextureUsage::TransferDst);
    TextureHandle depthTex = harness.Device->CreateTexture(depthDesc);
    ASSERT_TRUE(depthTex.IsValid());

    const std::vector<float> depthPixels(kWallDepthDim * kWallDepthDim, reverseZDepth);
    BufferDesc stagingDesc{};
    stagingDesc.size = depthPixels.size() * sizeof(float);
    stagingDesc.usage = static_cast<uint32_t>(BufferUsage::TransferSrc);
    stagingDesc.memoryUsage = BufferMemoryUsage::Upload;
    BufferHandle depthStaging = harness.Device->CreateBuffer(stagingDesc);
    ASSERT_TRUE(depthStaging.IsValid());
    void* mapped = harness.Device->MapBuffer(depthStaging);
    ASSERT_NE(mapped, nullptr);
    std::memcpy(mapped, depthPixels.data(), stagingDesc.size);
    harness.Device->UnmapBuffer(depthStaging);

    {
        auto cmd = harness.Device->CreateCommandList(IDevice::QueueType::Graphics);
        cmd->Begin();
        cmd->Barrier(ResourceBarrier::CreateTextureBarrier(
            depthTex, ResourceState::Undefined, ResourceState::CopyDest));
        cmd->CopyBufferToTextureSubresource(
            depthStaging, depthTex, 0u, 0u, kWallDepthDim, kWallDepthDim, 0u,
            kWallDepthDim * sizeof(float), 1u, 0u, 0u, 0u, ResourceState::CopyDest);
        cmd->Barrier(ResourceBarrier::CreateTextureBarrier(
            depthTex, ResourceState::CopyDest, ResourceState::ShaderResource));
        cmd->End();
        harness.Device->ExecuteCommandLists({cmd.get()});
        harness.Device->WaitForIdle();
    }

    harness.Frame->BeginFrame(1u);
    ASSERT_TRUE(feature.DeclareForView(*harness.Frame, harness.View, harness.Services).IsValid());
    const RenderGraph::RGTexture rgDepth = harness.Frame->ImportExternalTexture(
        "VM.WallFeedbackDepth", depthTex, ResourceState::ShaderResource, TextureFormat::R32_FLOAT,
        1u, 1u);
    ASSERT_TRUE(
        feature.RecordTileFeedbackPass(*harness.Frame, harness.View, harness.Services, rgDepth, 8u, 256u));
    harness.ExecuteSubmittedFrame(1u, feature);
    harness.Device->WaitForIdle();
    feature.CollectRetiredResources();

    harness.Frame->BeginFrame(2u);
    ASSERT_TRUE(feature.DeclareForView(*harness.Frame, harness.View, harness.Services).IsValid());
    EXPECT_GE(feature.TotalFeedbackRequestsProcessed(harness.View), 1u);
    harness.ExecuteSubmittedFrame(2u, feature);
    harness.Device->WaitForIdle();
    feature.CollectRetiredResources();

    // Vertical wall tiles span multiple vertical pages at mip 0/1 instead of collapsing to posRel.xz row.
    EXPECT_GT(feature.ViewResidency(harness.View)->ResidentFinePageCount(), 1u);

    harness.Services.Materials().Registry().Unregister(matGuid);
    harness.Device->DestroyTexture(depthTex);
    harness.Device->DestroyBuffer(depthStaging);
}

TEST(VirtualMaterialGpuTest, TemporalMipArrivalCrossfadeBlendsSmoothlyAndResumesTableSkip)
{
    if (!ShaderCompileService::IsCompilerAvailable())
        GTEST_SKIP() << "Shader compiler unavailable in this build";

    LiveVirtualMaterialHarness harness;
    if (!harness.Initialize())
        GTEST_SKIP() << "No Vulkan device available";

    std::vector<uint8_t> spv;
    std::string err;
    ASSERT_TRUE(CompileVirtualMaterialCompute(kDirectoryLookupProbeShaderSource,
                                              "virtual_material_fade_probe", spv, nullptr, err))
        << err;

    // Construct a 256x256 bundle where mip 0 is bright green (0, 230, 0) while mip 1 (tail) is red (230, 0, 0).
    constexpr uint32 kW = 256u;
    constexpr uint32 kH = 256u;
    std::vector<uint8_t> color(static_cast<size_t>(kW) * kH * 4u, 255u);
    std::vector<uint8_t> normal(static_cast<size_t>(kW) * kH * 4u, 255u);
    std::vector<uint8_t> orm(static_cast<size_t>(kW) * kH * 4u, 255u);
    for (uint32 y = 0; y < kH; ++y)
    {
        for (uint32 x = 0; x < kW; ++x)
        {
            const size_t idx = (static_cast<size_t>(y) * kW + x) * 4u;
            // Fine mip 0 starts green in top-left; Wait: mip 1 averages mip 0!
            // Instead write the bundle normally and inspect how CookedVirtualMaterialBundle cooks, OR
            // overwrite mip 1 payload page vs mip 0 payload page directly? Even simpler:
            // Cook mip 0 checkerboard Red/Green -> no, overwrite tail? Let's make bundle with fine mip 0 GREEN
            // and patch tail page? Better: overwrite tail payload bytes is hard because of hash,
            // Wait: if fine is alternating bright white/black or pure BLUE (0,0,255) on top-left quadrant?
            // No, let's check what happens naturally: green/red checkerboard at 1x1 averages to brown (115, 115, 0)!
            // At (0.002, 0.002), mip 0 pixel is pure bright GREEN (0, 230, 0), whereas mip 1 tail averages (2x2 block of 3 red + 1 green) = reddish (172, 57, 0)!
            const bool isEven = ((x & 1u) == 0u) && ((y & 1u) == 0u);
            color[idx + 0u] = isEven ? 0u : 230u;
            color[idx + 1u] = isEven ? 230u : 0u;
            color[idx + 2u] = 0u;
            color[idx + 3u] = 255u;
            normal[idx + 0u] = 128u;
            normal[idx + 1u] = 128u;
            normal[idx + 2u] = 255u;
            normal[idx + 3u] = 255u;
            orm[idx + 0u] = 255u;
            orm[idx + 1u] = 128u;
            orm[idx + 2u] = 0u;
            orm[idx + 3u] = 255u;
        }
    }

    VirtualMaterialCookInput cookIn{};
    cookIn.BundleId = 61u;
    cookIn.Width = kW;
    cookIn.Height = kH;
    cookIn.ColorRgba8 = color;
    cookIn.NormalRgba8 = normal;
    cookIn.OrmRgba8 = orm;
    cookIn.Encoding = VirtualMaterialEncoding::Rgba8;
    cookIn.PreserveNormalVariance = false;
    CookedVirtualMaterialBundle cooked{};
    ASSERT_TRUE(CookVirtualMaterialBundle(cookIn, cooked, err)) << err;

    auto& feature = harness.Services.EnsureFeature<VirtualMaterialRenderFeature>();
    feature.SetMipFadeDurationSeconds(harness.View, 0.2f);
    ASSERT_TRUE(feature.AdmitBundle(harness.View, harness.MakeRegistration(cooked)));

    // Frame 1: pin coarse tail.
    harness.Frame->BeginFrame(1u);
    feature.DeclareFrameStage(*harness.Frame, harness.Services);
    ASSERT_TRUE(feature.DeclareForView(*harness.Frame, harness.View, harness.Services).IsValid());
    harness.ExecuteSubmittedFrame(1u, feature);
    harness.Device->WaitForIdle();
    feature.CollectRetiredResources();

    const DescriptorSetLayoutDesc setLayout{
        .bindings = {
            DescriptorBinding{73u, DescriptorType::StorageBuffer, 1u, kShaderStageCompute},
            DescriptorBinding{74u, DescriptorType::Texture, 1u, kShaderStageCompute},
            DescriptorBinding{75u, DescriptorType::Texture, 1u, kShaderStageCompute},
            DescriptorBinding{76u, DescriptorType::Texture, 1u, kShaderStageCompute},
            DescriptorBinding{77u, DescriptorType::Sampler, 1u, kShaderStageCompute},
            DescriptorBinding{78u, DescriptorType::StorageBuffer, 1u, kShaderStageCompute},
            DescriptorBinding{79u, DescriptorType::StorageBuffer, 1u, kShaderStageCompute},
        },
        .debugName = "VirtualMaterialFadeProbe.Set0",
    };

    ComputePipelineDesc pipeDesc{};
    pipeDesc.DebugName = "VirtualMaterialFadeProbe";
    pipeDesc.ComputeShader = std::make_shared<const std::vector<uint8_t>>(std::move(spv));
    pipeDesc.DescriptorSetLayouts.push_back(harness.Device->InternDescriptorSetLayout(setLayout));
    const PipelineHandle pipeline = harness.Device->GetOrCreateComputePipeline(
        harness.Device->InternComputePipeline(pipeDesc));
    ASSERT_TRUE(pipeline.IsValid());

    BufferDesc inDesc{};
    inDesc.size = sizeof(ProbeInputGpu);
    inDesc.usage = static_cast<uint32_t>(BufferUsage::Storage | BufferUsage::TransferDst);
    inDesc.memoryUsage = BufferMemoryUsage::Upload;
    BufferHandle inBuf = harness.Device->CreateBuffer(inDesc);
    ASSERT_TRUE(inBuf.IsValid());
    // Sample exact center of texel (0,0) at mip 0: (0.5 / 256, 0.5 / 256).
    const ProbeInputGpu probeIn{0.5f / 256.0f, 0.5f / 256.0f, 0.0f, 61.0f};
    harness.Device->UpdateBuffer(inBuf, 0u, inDesc.size, &probeIn);

    BufferDesc outDesc{};
    outDesc.size = sizeof(ProbeOutputGpu);
    outDesc.usage = static_cast<uint32_t>(BufferUsage::Storage);
    outDesc.memoryUsage = BufferMemoryUsage::Readback;
    BufferHandle outBuf = harness.Device->CreateBuffer(outDesc);
    ASSERT_TRUE(outBuf.IsValid());

    auto sampleAtFrame = [&](uint64_t frameIndex, ProbeOutputGpu& outResult)
    {
        harness.Frame->BeginFrame(frameIndex);
        feature.DeclareFrameStage(*harness.Frame, harness.Services);
        const VirtualMaterialViewInputs inputs =
            feature.DeclareForView(*harness.Frame, harness.View, harness.Services);
        ASSERT_TRUE(inputs.IsValid());

        const auto outRg = harness.Frame->ImportExternalBuffer("FadeProbeOut", outBuf, outDesc.size);
        harness.Frame->MarkOutput(outRg);
        const RenderGraph::RGFrame* activeFrame = harness.Frame.get();
        harness.Frame->AddPass(
            "ProbeFadeWeight", PassPhase::kPostProcess,
            [&inputs, outRg](RenderGraph::RGPassBuilder& builder)
            {
                ReadVirtualMaterialInputs(builder, inputs, MaterialKeyword::VirtualMaterialTextures);
                builder.Write(outRg, RenderGraph::RGBufferWrite::Storage);
            },
            [activeFrame, inputs, setLayout, pipeline, inBuf, outBuf,
             inSize = inDesc.size, outSize = outDesc.size](RenderGraph::RGContext& context)
            {
                ResolvedPassResources resolved{};
                BindVirtualMaterialInputs(*activeFrame, inputs,
                                          MaterialKeyword::VirtualMaterialTextures, resolved);
                IDevice* dev = context.GetDevice();
                DescriptorSetDesc setDesc{};
                setDesc.layout = setLayout;
                setDesc.transient = true;
                const DescriptorSetHandle set = dev->CreateDescriptorSet(setDesc);
                ASSERT_TRUE(set.IsValid());
                const auto table = FindResolvedBuffer(resolved, "VirtualMaterialPageTableBuffer");
                const auto col = FindResolvedTexture(resolved, "ge_virtualMaterialColorPoolTex");
                const auto norm = FindResolvedTexture(resolved, "ge_virtualMaterialNormalPoolTex");
                const auto ormBuf = FindResolvedTexture(resolved, "ge_virtualMaterialOrmPoolTex");
                const auto smp = FindResolvedTexture(resolved, "ge_virtualMaterialSampler");
                const std::array<DescriptorWrite, 7> writes{{
                    {.Binding = 73u, .Type = DescriptorType::StorageBuffer, .Buffer = table.Buffer,
                     .Offset = table.Offset, .Range = table.Range},
                    {.Binding = 74u, .Type = DescriptorType::Texture, .Texture = col.Texture},
                    {.Binding = 75u, .Type = DescriptorType::Texture, .Texture = norm.Texture},
                    {.Binding = 76u, .Type = DescriptorType::Texture, .Texture = ormBuf.Texture},
                    {.Binding = 77u, .Type = DescriptorType::Sampler, .Sampler = smp.Sampler},
                    {.Binding = 78u, .Type = DescriptorType::StorageBuffer, .Buffer = inBuf,
                     .Offset = 0u, .Range = inSize},
                    {.Binding = 79u, .Type = DescriptorType::StorageBuffer, .Buffer = outBuf,
                     .Offset = 0u, .Range = outSize},
                }};
                dev->WriteDescriptorSet(set, writes);
                context.Cmd->SetPipeline(pipeline);
                context.Cmd->BindDescriptorSet(0u, set, pipeline);
                context.Cmd->Dispatch(1u, 1u, 1u);
                dev->DestroyDescriptorSet(set);
            });

        harness.ExecuteSubmittedFrame(frameIndex, feature);
        harness.Device->WaitForIdle();
        feature.CollectRetiredResources();

        const void* outMapped = harness.Device->MapBuffer(outBuf);
        ASSERT_NE(outMapped, nullptr);
        std::memcpy(&outResult, outMapped, sizeof(outResult));
        harness.Device->UnmapBuffer(outBuf);
    };

    // Advance manual clock before uploading fine page (t = 0 on arrival).
    feature.AdvanceFadeClockForTesting(harness.View, 0.0);
    const std::vector<VirtualMaterialPageKey> fineReq{
        VirtualMaterialPageKey{61u, 1u, 0u, 0u, 0u},
    };
    feature.SubmitFeedbackRequests(harness.View, fineReq, 1.0f);

    // Frame 2: fine page arrives with fade weight = 0 -> blends 100% from reddish coarse ancestor!
    ProbeOutputGpu t0{};
    ASSERT_NO_FATAL_FAILURE(sampleAtFrame(2u, t0));
    EXPECT_EQ(1u, t0.Meta[3]);
    EXPECT_EQ(0u, t0.Meta[2]);
    EXPECT_GT(t0.Color[0], t0.Color[1] + 0.05f);

    // Frame 3: advance clock by 0.1s (50% of 0.2s) -> green channel rises roughly halfway toward mip 0 green.
    feature.AdvanceFadeClockForTesting(harness.View, 0.1);
    ProbeOutputGpu tHalf{};
    ASSERT_NO_FATAL_FAILURE(sampleAtFrame(3u, tHalf));
    EXPECT_GT(tHalf.Color[1], t0.Color[1] + 0.1f);
    EXPECT_LT(tHalf.Color[0], t0.Color[0] - 0.1f);

    // Frame 4: advance past 0.2s -> settled to 100% fine green texel.
    feature.AdvanceFadeClockForTesting(harness.View, 0.15);
    ProbeOutputGpu tDone{};
    ASSERT_NO_FATAL_FAILURE(sampleAtFrame(4u, tDone));
    EXPECT_GT(tDone.Color[1], tHalf.Color[1] + 0.1f);
    EXPECT_GT(tDone.Color[1], tDone.Color[0] + 0.2f);

    // Subsequent parked frames rotate settled V2 table across ring and then resume skipping unchanged uploads.
    for (uint64_t f = 5u; f <= 12u; ++f)
    {
        harness.Frame->BeginFrame(f);
        feature.DeclareFrameStage(*harness.Frame, harness.Services);
        ASSERT_TRUE(feature.DeclareForView(*harness.Frame, harness.View, harness.Services).IsValid());
        harness.ExecuteSubmittedFrame(f, feature);
        harness.Device->WaitForIdle();
        feature.CollectRetiredResources();
    }
    const auto report = feature.ReportDiagnostics();
    ASSERT_FALSE(report.Views.empty());
    EXPECT_GT(report.Views[0].SkippedUnchangedTableUploads, 0u);

    harness.Device->DestroyBuffer(inBuf);
    harness.Device->DestroyBuffer(outBuf);
}
