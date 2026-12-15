#include "Engine/Rendering/VirtualMaterial/VirtualMaterialGpuPool.h"

#include "PageStreaming/VirtualMaterial/VirtualMaterialCooker.h"
#include "PageStreaming/VirtualMaterial/VirtualMaterialResidency.h"
#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/Pipeline/PipelineTypes.h"
#include "Rendering/Materials/Shader/ShaderCompileService.h"
#include "TestDeviceHelper.h"
#include "TestTempDir.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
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

bool CompileProbeShader(std::vector<uint8_t>& outSpv, std::string& outError)
{
    const std::filesystem::path shaderRoot =
        std::filesystem::path(GE_RENDERER_REPO_ROOT) / "Engine" / "Modules" / "Rendering" /
        "Shaders";
    const TestUtils::ScopedTempDir cacheDir{
        TestUtils::MakeUniqueTempDirectory("ge_vmt_gpu_shader_cache")};

    ShaderProgramCompileRequest req{};
    req.debugName = "VirtualMaterialLookupProbe";
    req.baseDirectory = shaderRoot;
    req.cacheRoot = cacheDir.Path();
    req.includeDirs = {shaderRoot / "Includes"};

    ShaderStageCompileSpec cs{};
    cs.stage = "cs";
    cs.sourcePath = shaderRoot / "virtual_material_lookup_probe.comp";
    cs.inlineSource = kProbeShaderSource;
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
    return true;
}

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
