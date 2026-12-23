#include "Engine/Rendering/RuntimeVirtualTexture/RuntimeVirtualTextureGpuCache.h"
#include "Engine/Rendering/RuntimeVirtualTexture/RuntimeVirtualTextureMapping.h"
#include "Engine/Rendering/RuntimeVirtualTexture/RuntimeVirtualTexturePageCache.h"
#include "Engine/Rendering/RuntimeVirtualTexture/RuntimeVirtualTextureProjector.h"

#include "../Source/Engine/Rendering/RuntimeVirtualTexture/RuntimeVirtualTextureFeedback.h"
#include "Mathematics/MatrixOps.h"
#include "Rendering/Camera/CameraTypes.h"
#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/Pipeline/PipelineTypes.h"
#include "Rendering/Materials/Shader/ShaderCompileService.h"
#include "Rendering/ShaderCache/ShaderPackageIO.h"
#include "StagedTestPaths.h"
#include "TestDeviceHelper.h"
#include "TestTempDir.h"
#include "VulkanDevice/VulkanDevice.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

using namespace GameEngine;
using namespace GameEngine::Engine::Renderer;
using namespace GameEngine::Rendering;

namespace
{

RuntimeVirtualTextureDesc MakeTestDesc(uint32 physicalPages = 4u)
{
    RuntimeVirtualTextureDesc desc{};
    desc.WorldMin = Mathematics::Vector3(0.0f, 0.0f, 0.0f);
    desc.WorldMax = Mathematics::Vector3(200.0f, 20.0f, 100.0f);
    desc.Projection = RuntimeVirtualTextureProjection::XZ;
    desc.PageCountX = 2u;
    desc.PageCountY = 1u;
    desc.MaxMipLevels = 8u;
    desc.PhysicalPages = physicalPages;
    desc.FramesInFlight = 2u;
    return desc;
}

uint32 FloatBits(float value)
{
    uint32 bits = 0u;
    std::memcpy(&bits, &value, sizeof(bits));
    return bits;
}

const char* kSampleProbeSource = R"(#version 450

layout(std430, set = 0, binding = 0) readonly buffer RuntimeVirtualTextureTableBuffer
{
    uint ge_runtimeVirtualTextureTable[];
};
#define GE_RUNTIME_VIRTUAL_TEXTURE_TABLE_BUFFER_DEFINED
#include "runtime_virtual_texture_sample.glsl"

layout(set = 0, binding = 1) uniform texture2DArray uCacheTex;
layout(set = 0, binding = 2) uniform sampler uCacheSampler;

struct ProbeInput
{
    vec4 UvAndBias;
    vec4 UvDxDy;
};

struct ProbeOutput
{
    vec4 Color;
    uvec4 Meta; // x = layer, y = resident mip, z = valid, w = fallback
};

layout(std430, set = 0, binding = 3) writeonly buffer ProbeOutputs { ProbeOutput outputs[]; };
layout(std430, set = 0, binding = 4) readonly buffer ProbeInputs { ProbeInput inputs[]; };

layout(local_size_x = 1, local_size_y = 1, local_size_z = 1) in;

void main()
{
    const uint idx = gl_GlobalInvocationID.x;
    const ProbeInput p = inputs[idx];
    GE_RuntimeVirtualTextureSample s = GE_RuntimeVirtualTextureSampleGrad(
        uCacheTex, uCacheSampler, p.UvAndBias.xy, p.UvDxDy.xy, p.UvDxDy.zw, p.UvAndBias.z);
    ProbeOutput o;
    o.Color = s.Color;
    o.Meta = uvec4(s.PhysicalLayer, s.ResidentMip, s.Valid ? 1u : 0u, s.Fallback ? 1u : 0u);
    vec2 uv;
    if (GE_RuntimeVirtualTextureWorldToUV(vec3(1.0, 21.0, 1.0), uv))
        o.Meta.z = 2u;
    outputs[idx] = o;
}
)";

bool CompileSampleProbe(std::vector<uint8_t>& outSpv, std::string& outError)
{
    const std::filesystem::path shaderRoot = TestPaths::StagedRenderingShadersDir();
    std::ifstream includeFile(shaderRoot / "Includes" / "runtime_virtual_texture_sample.glsl");
    if (!includeFile)
    {
        outError = "Failed to read runtime_virtual_texture_sample.glsl";
        return false;
    }
    std::ostringstream includeText;
    includeText << includeFile.rdbuf();
    std::string probeSource = kSampleProbeSource;
    const std::string includeDirective = "#include \"runtime_virtual_texture_sample.glsl\"";
    const size_t includePosition = probeSource.find(includeDirective);
    if (includePosition == std::string::npos)
    {
        outError = "Probe source is missing the runtime virtual texture sample include";
        return false;
    }
    probeSource.replace(includePosition, includeDirective.size(), includeText.str());
    const TestUtils::ScopedTempDir cacheDir{
        TestUtils::MakeUniqueTempDirectory("ge_rvt_gpu_shader_cache")};

    ShaderProgramCompileRequest req{};
    req.debugName = "runtime_virtual_texture_probe";
    req.baseDirectory = shaderRoot;
    req.cacheRoot = cacheDir.Path();
    req.includeDirs = {shaderRoot / "Includes"};

    ShaderStageCompileSpec cs{};
    cs.stage = "cs";
    cs.sourcePath = shaderRoot / "runtime_virtual_texture_probe.comp";
    cs.inlineSource = std::move(probeSource);
    req.stages = {cs};

    ShaderProgramCompileResult result{};
    if (!ShaderCompileService::CompileProgramToCache(req, ShaderSourceKind::SpirV, result, &outError))
        return false;
    const auto it = result.stageBytes.find("cs");
    if (it == result.stageBytes.end())
    {
        outError = "probe shader missing cs stage";
        return false;
    }
    outSpv = it->second;
    return true;
}

TextureHandle CreateTestTexture(IDevice& device, uint8_t r, uint8_t g, uint8_t b, uint8_t a,
                                 bool greenRamp = false)
{
    constexpr uint32 size = 8u;
    TextureDesc textureDesc{};
    textureDesc.width = size;
    textureDesc.height = size;
    textureDesc.depth = 1u;
    textureDesc.mipLevels = 1u;
    textureDesc.arrayLayers = 1u;
    textureDesc.sampleCount = 1u;
    textureDesc.format = static_cast<uint32_t>(TextureFormat::RGBA8_UNORM);
    textureDesc.usage = static_cast<uint32_t>(TextureUsage::ShaderResource | TextureUsage::TransferDst);
    textureDesc.debugName = "RvtTest.Source";
    TextureHandle texture = device.CreateTexture(textureDesc);
    if (!texture.IsValid())
        return texture;

    std::vector<uint8_t> pixels(static_cast<size_t>(size) * size * 4u);
    for (size_t i = 0u; i < pixels.size(); i += 4u)
    {
        pixels[i + 0u] = r;
        pixels[i + 1u] = greenRamp ? static_cast<uint8_t>(16u + 32u * ((i / 4u) % size)) : g;
        pixels[i + 2u] = b;
        pixels[i + 3u] = a;
    }
    BufferDesc stagingDesc{};
    stagingDesc.size = pixels.size();
    stagingDesc.usage = static_cast<uint32_t>(BufferUsage::TransferSrc);
    stagingDesc.memoryUsage = BufferMemoryUsage::Upload;
    stagingDesc.debugName = "RvtTest.SourceStaging";
    const BufferHandle staging = device.CreateBuffer(stagingDesc);
    if (!staging.IsValid())
    {
        device.DestroyTexture(texture);
        return {};
    }
    device.UpdateBuffer(staging, 0u, pixels.size(), pixels.data());

    std::unique_ptr<CommandList> cmd = device.CreateCommandList(IDevice::QueueType::Graphics);
    if (!cmd)
    {
        device.DestroyBuffer(staging);
        device.DestroyTexture(texture);
        return {};
    }
    cmd->Begin();
    cmd->CopyBufferToTextureSubresource(staging, texture, 0u, 0u, size, size, 0u, size * 4u);
    cmd->Barrier(ResourceBarrier::CreateTextureBarrier(texture, ResourceState::CopyDest,
                                                       ResourceState::ShaderResource, 0u, 1u, 0u, 1u));
    cmd->End();
    device.ExecuteCommandLists({cmd.get()});
    device.WaitForIdle();
    device.DestroyBuffer(staging);
    return texture;
}

struct ProbeInputGpu
{
    float UvAndBias[4];
    float UvDxDy[4];
};

struct ProbeOutputGpu
{
    float Color[4];
    uint32 Meta[4];
};

} // namespace

TEST(RuntimeVirtualTextureTests, MappingDerivesMipChainPagesAndWorldBounds)
{
    const RuntimeVirtualTextureDesc desc = MakeTestDesc();
    ASSERT_TRUE(desc.IsValid());
    const RuntimeVirtualTextureMapping mapping(desc);
    ASSERT_TRUE(mapping.IsValid());

    EXPECT_EQ(2u, mapping.MipCount());
    EXPECT_EQ(256u, mapping.MipWidth(0u));
    EXPECT_EQ(128u, mapping.MipHeight(0u));
    EXPECT_EQ(2u, mapping.PagesX(0u));
    EXPECT_EQ(1u, mapping.PagesY(0u));
    EXPECT_EQ(128u, mapping.MipWidth(1u));
    EXPECT_EQ(64u, mapping.MipHeight(1u));
    EXPECT_EQ(1u, mapping.PagesX(1u));
    EXPECT_EQ(1u, mapping.PagesY(1u));
    EXPECT_EQ(130u, mapping.PhysicalSize());
    EXPECT_EQ(25u, mapping.TableWordCount());

    const Mathematics::Vector3 inside(150.0f, 5.0f, 50.0f);
    const Mathematics::Vector2 uv = mapping.WorldToUV(inside);
    EXPECT_NEAR(0.75f, uv.x, 1.0e-5f);
    EXPECT_NEAR(0.5f, uv.y, 1.0e-5f);
    const RuntimeVirtualTexturePageKey page = mapping.PageForWorld(inside, 0u);
    EXPECT_EQ((RuntimeVirtualTexturePageKey{0u, 1u, 0u}), page);

    Mathematics::Vector3 pageMin{};
    Mathematics::Vector3 pageMax{};
    ASSERT_TRUE(mapping.PageToWorldBounds(page, pageMin, pageMax));
    EXPECT_NEAR(100.0f, pageMin.x, 1.0e-3f);
    EXPECT_NEAR(200.0f, pageMax.x, 1.0e-3f);
    EXPECT_NEAR(0.0f, pageMin.z, 1.0e-3f);
    EXPECT_NEAR(100.0f, pageMax.z, 1.0e-3f);

    const Mathematics::Vector2 clampedLow = mapping.WorldToUV(Mathematics::Vector3(-50.0f, 0.0f, -10.0f));
    EXPECT_EQ((RuntimeVirtualTexturePageKey{0u, 0u, 0u}), mapping.PageForUV(clampedLow, 0u));
    const Mathematics::Vector2 clampedHigh = mapping.WorldToUV(Mathematics::Vector3(500.0f, 0.0f, 500.0f));
    EXPECT_EQ((RuntimeVirtualTexturePageKey{0u, 1u, 0u}), mapping.PageForUV(clampedHigh, 0u));

    uint32 x0 = 99u;
    uint32 y0 = 99u;
    uint32 x1 = 99u;
    uint32 y1 = 99u;
    ASSERT_TRUE(mapping.PageRectForWorldBounds(Mathematics::Vector3(90.0f, 0.0f, 10.0f),
                                               Mathematics::Vector3(110.0f, 10.0f, 30.0f), 0u,
                                               x0, y0, x1, y1));
    EXPECT_EQ(0u, x0);
    EXPECT_EQ(0u, y0);
    EXPECT_EQ(1u, x1);
    EXPECT_EQ(0u, y1);

    EXPECT_NEAR(0.78125f, mapping.TexelWorldSize(0u), 1.0e-6f);
    EXPECT_NEAR(1.5625f, mapping.TexelWorldSize(1u), 1.0e-6f);
    EXPECT_EQ(0u, mapping.MipForWorldFootprint(0.8f));
    EXPECT_EQ(1u, mapping.MipForWorldFootprint(2.0f));
}

TEST(RuntimeVirtualTextureTests, MappingProjectsOnEachAxis)
{
    RuntimeVirtualTextureDesc desc = MakeTestDesc();
    desc.Projection = RuntimeVirtualTextureProjection::XY;
    const RuntimeVirtualTextureMapping xy(desc);
    const Mathematics::Vector3 world(50.0f, 10.0f, 7.0f);
    const Mathematics::Vector3 projected = xy.UVToWorld(xy.WorldToUV(world));
    EXPECT_NEAR(world.x, projected.x, 1.0e-3f);
    EXPECT_NEAR(world.y, projected.y, 1.0e-3f);

    desc.Projection = RuntimeVirtualTextureProjection::YZ;
    const RuntimeVirtualTextureMapping yz(desc);
    const Mathematics::Vector3 projectedYz = yz.UVToWorld(yz.WorldToUV(world));
    EXPECT_NEAR(world.y, projectedYz.y, 1.0e-3f);
    EXPECT_NEAR(world.z, projectedYz.z, 1.0e-3f);
}

TEST(RuntimeVirtualTextureTests, PageCacheAllocatesEvictsAndPinsPhysicalLayers)
{
    RuntimeVirtualTexturePageCache cache(MakeTestDesc(2u));
    ASSERT_TRUE(cache.IsValid());

    const RuntimeVirtualTexturePageKey pageA{0u, 0u, 0u};
    const RuntimeVirtualTexturePageKey pageB{0u, 1u, 0u};
    const RuntimeVirtualTexturePageKey pageTail{1u, 0u, 0u};
    const int32 layerA = cache.RequestPage(pageA, 0u);
    const int32 layerB = cache.RequestPage(pageB, 0u);
    ASSERT_EQ(0, layerA);
    ASSERT_EQ(1, layerB);
    const uint64 generationB = cache.Slot(static_cast<uint32>(layerB))->Generation;
    EXPECT_EQ(0, cache.RequestPage(pageA, 1u));
    EXPECT_EQ(2u, cache.ResidentPageCount());

    cache.SetPagePinned(static_cast<uint32>(layerA), true);
    cache.SetPagePinned(static_cast<uint32>(layerB), true);
    EXPECT_EQ(-1, cache.RequestPage(pageTail, 2u));
    EXPECT_EQ(0u, cache.EvictionCount());

    cache.SetPagePinned(static_cast<uint32>(layerB), false);
    const int32 layerTail = cache.RequestPage(pageTail, 3u);
    ASSERT_EQ(1, layerTail);
    EXPECT_EQ(1u, cache.EvictionCount());
    EXPECT_EQ(kRuntimeVirtualTextureInvalidLayer, cache.FindPhysicalLayer(pageB));
    EXPECT_EQ(1u, cache.FindPhysicalLayer(pageTail));
    EXPECT_NE(generationB, cache.Slot(static_cast<uint32>(layerTail))->Generation);
    EXPECT_EQ(1, cache.RequestPage(pageTail, 4u));
}

TEST(RuntimeVirtualTextureTests, InvalidationDropsDirtyPagesFromTableUntilReprojected)
{
    RuntimeVirtualTexturePageCache cache(MakeTestDesc(4u));
    const RuntimeVirtualTexturePageKey pageLeft{0u, 0u, 0u};
    const RuntimeVirtualTexturePageKey pageRight{0u, 1u, 0u};
    const RuntimeVirtualTexturePageKey pageTail{1u, 0u, 0u};
    const int32 left = cache.RequestPage(pageLeft, 0u);
    const int32 right = cache.RequestPage(pageRight, 0u);
    const int32 tail = cache.RequestPage(pageTail, 0u);
    ASSERT_EQ(0, left);
    ASSERT_EQ(1, right);
    ASSERT_EQ(2, tail);
    cache.MarkPageProjected(static_cast<uint32>(left), cache.Slot(static_cast<uint32>(left))->Generation);
    cache.MarkPageProjected(static_cast<uint32>(right), cache.Slot(static_cast<uint32>(right))->Generation);
    cache.MarkPageProjected(static_cast<uint32>(tail), cache.Slot(static_cast<uint32>(tail))->Generation);
    EXPECT_EQ(0u, cache.DirtyPageCount());

    std::vector<uint32> words;
    ASSERT_TRUE(cache.PackPageTableWords(7u, words));
    ASSERT_EQ(25u, words.size());
    EXPECT_EQ(kRuntimeVirtualTextureTableMagic, words[0]);
    EXPECT_EQ(7u, words[1]);
    EXPECT_EQ(128u, words[2]);
    EXPECT_EQ(1u, words[3]);
    EXPECT_EQ(130u, words[4]);
    EXPECT_EQ(2u, words[5]);
    EXPECT_EQ(4u, words[6]);
    EXPECT_EQ(2u, words[7]);
    EXPECT_EQ(1u, words[8]);
    EXPECT_EQ(0u, words[9]);
    EXPECT_EQ(FloatBits(0.0f), words[10]);
    EXPECT_EQ(FloatBits(200.0f), words[13]);
    EXPECT_EQ(22u, words[18]);
    EXPECT_EQ(24u, words[21]);
    EXPECT_EQ(0u, words[22]);
    EXPECT_EQ(1u, words[23]);
    EXPECT_EQ(2u, words[24]);

    const uint64 tailGeneration = cache.Slot(static_cast<uint32>(tail))->Generation;
    cache.InvalidateWorldBounds(Mathematics::Vector3(0.0f, 0.0f, 0.0f),
                                Mathematics::Vector3(40.0f, 20.0f, 40.0f));
    EXPECT_EQ(2u, cache.DirtyPageCount());
    EXPECT_EQ(2u, cache.InvalidationCount());
    EXPECT_TRUE(cache.Slot(static_cast<uint32>(left))->Dirty);
    EXPECT_FALSE(cache.Slot(static_cast<uint32>(right))->Dirty);
    EXPECT_TRUE(cache.Slot(static_cast<uint32>(tail))->Dirty);
    EXPECT_NE(tailGeneration, cache.Slot(static_cast<uint32>(tail))->Generation);

    ASSERT_TRUE(cache.PackPageTableWords(8u, words));
    EXPECT_EQ(kRuntimeVirtualTextureInvalidLayer, words[22]);
    EXPECT_EQ(1u, words[23]);
    EXPECT_EQ(kRuntimeVirtualTextureInvalidLayer, words[24]);

    cache.MarkPageProjected(static_cast<uint32>(tail), tailGeneration);
    EXPECT_TRUE(cache.Slot(static_cast<uint32>(tail))->Dirty);
    cache.MarkPageProjected(static_cast<uint32>(tail), cache.Slot(static_cast<uint32>(tail))->Generation);
    EXPECT_FALSE(cache.Slot(static_cast<uint32>(tail))->Dirty);

    cache.InvalidateAll();
    EXPECT_EQ(3u, cache.DirtyPageCount());
    ASSERT_TRUE(cache.PackPageTableWords(9u, words));
    EXPECT_EQ(kRuntimeVirtualTextureInvalidLayer, words[22]);
    EXPECT_EQ(kRuntimeVirtualTextureInvalidLayer, words[23]);
    EXPECT_EQ(kRuntimeVirtualTextureInvalidLayer, words[24]);
}

TEST(RuntimeVirtualTextureTests, PageRequestsRespectDemandOrderAndBudget)
{
    RuntimeVirtualTexturePageCache cache(MakeTestDesc(4u));
    const RuntimeVirtualTexturePageKey demand[] = {{1u, 0u, 0u}, {0u, 0u, 0u}, {0u, 1u, 0u}};
    std::vector<RuntimeVirtualTexturePageRequest> requests;
    const uint32 added = cache.RequestPages(demand, 0u, 2u, requests);
    ASSERT_EQ(2u, added);
    ASSERT_EQ(2u, requests.size());
    EXPECT_EQ((RuntimeVirtualTexturePageKey{1u, 0u, 0u}), requests[0].Key);
    EXPECT_EQ((RuntimeVirtualTexturePageKey{0u, 0u, 0u}), requests[1].Key);
    EXPECT_EQ(2u, cache.ResidentPageCount());
    for (const RuntimeVirtualTexturePageRequest& request : requests)
        cache.MarkPageProjected(request.PhysicalLayer, request.Generation);

    std::vector<RuntimeVirtualTexturePageRequest> remaining;
    EXPECT_EQ(1u, cache.RequestPages(demand, 1u, 4u, remaining));
    ASSERT_EQ(1u, remaining.size());
    EXPECT_EQ((RuntimeVirtualTexturePageKey{0u, 1u, 0u}), remaining[0].Key);

    cache.InvalidateAll();
    std::vector<RuntimeVirtualTexturePageRequest> reproject;
    EXPECT_EQ(2u, cache.RequestPages(demand, 2u, 2u, reproject));
    ASSERT_EQ(2u, reproject.size());
    EXPECT_EQ((RuntimeVirtualTexturePageKey{1u, 0u, 0u}), reproject[0].Key);
    EXPECT_EQ((RuntimeVirtualTexturePageKey{0u, 0u, 0u}), reproject[1].Key);
    EXPECT_EQ(0u, reproject[0].PhysicalLayer);
    EXPECT_EQ(1u, reproject[1].PhysicalLayer);
}

TEST(RuntimeVirtualTextureTests, SmallCacheKeepsCoarseFallbackAndSkipsPinnedWork)
{
    const auto desc = MakeTestDesc(2u);
    RuntimeVirtualTexturePageCache cache(desc);
    const RuntimeVirtualTexturePageKey demand[] = {{1u, 0u, 0u}, {0u, 0u, 0u}, {0u, 1u, 0u}};
    std::vector<RuntimeVirtualTexturePageRequest> requests;
    ASSERT_EQ(2u, cache.RequestPages(demand, 1u, 8u, requests));
    ASSERT_EQ(1u, requests.front().Key.Mip);
    cache.SetPagePinned(requests.front().PhysicalLayer, true);
    requests.clear();
    ASSERT_EQ(1u, cache.RequestPages(demand, 2u, 8u, requests));
    EXPECT_EQ(0u, requests.front().Key.Mip);
    cache.MarkPageProjected(requests.front().PhysicalLayer, requests.front().Generation);
    cache.SetPagePinned(0u, false);
    cache.MarkPageProjected(0u, cache.Slot(0u)->Generation);
    requests.clear();
    EXPECT_EQ(0u, cache.RequestPages(demand, 3u, 8u, requests));
    EXPECT_EQ(0u, cache.EvictionCount());
}

TEST(RuntimeVirtualTextureTests, FeedbackRespondsToRangeResolutionAndDirection)
{
    auto desc = MakeTestDesc(32u);
    desc.Projection = RuntimeVirtualTextureProjection::XY;
    desc.WorldMin = {-4.0f, -4.0f, 0.0f};
    desc.WorldMax = {4.0f, 4.0f, 0.1f};
    desc.PageCountX = desc.PageCountY = 4u;
    RuntimeVirtualTextureMapping mapping(desc);
    RuntimeVirtualTextureFeedback feedback;
    CameraData camera{};
    camera.cameraPos = {0.0f, 0.0f, -10.0f, 0.0f};
    const Mathematics::Vector3 eye{0.0f, 0.0f, -10.0f};
    camera.view = Mathematics::MakeLookAtLH(eye, {0, 0, 0}, {0, 1, 0});
    camera.proj = Mathematics::MakePerspectiveLH_ZO_ReverseZ(1.0f, 1.0f, 0.1f, 100.0f);
    camera.viewProj = camera.proj * camera.view;
    feedback.Update(mapping, camera, 128u, 100.0f);
    ASSERT_EQ(1u, feedback.Pages().size());
    EXPECT_EQ(2u, feedback.Pages().front().Mip);
    feedback.Update(mapping, camera, 1080u, 100.0f);
    EXPECT_EQ(21u, feedback.Pages().size());
    feedback.Update(mapping, camera, 1080u, 5.0f);
    EXPECT_TRUE(feedback.Pages().empty());
    camera.view = Mathematics::MakeLookAtLH(eye, {0, 0, -20}, {0, 1, 0});
    camera.viewProj = camera.proj * camera.view;
    feedback.Update(mapping, camera, 1080u, 100.0f);
    EXPECT_TRUE(feedback.Pages().empty());
}

TEST(RuntimeVirtualTextureTests, FeedbackKeepsDetailAcrossTheCenterOfLargeParentTiles)
{
    auto desc = MakeTestDesc(32u);
    desc.Projection = RuntimeVirtualTextureProjection::XY;
    desc.WorldMin = {-32.0f, -32.0f, -1.5f};
    desc.WorldMax = {32.0f, 32.0f, 1.5f};
    desc.PageCountX = desc.PageCountY = 64u;
    RuntimeVirtualTextureMapping mapping(desc);
    RuntimeVirtualTextureFeedback feedback;
    CameraData camera{};
    const Mathematics::Vector3 eye{-20.0f, 1.0f, -3.3f};
    camera.cameraPos = Mathematics::Vector4(eye, 0.0f);
    camera.view = Mathematics::MakeLookAtLH(eye, {-20.0f, 0.71f, 0.0f}, {0, 1, 0});
    camera.proj = Mathematics::MakePerspectiveLH_ZO_ReverseZ(1.0472f, 1.4821f, 0.1f, 100.0f);
    camera.viewProj = camera.proj * camera.view;
    feedback.Update(mapping, camera, 1033u, 100.0f);
    const auto& pages = feedback.Pages();
    ASSERT_EQ(32u, pages.size());
    EXPECT_EQ(6u, pages.front().Mip);
    for (uint32 x : {11u, 12u})
        for (uint32 y : {31u, 32u, 33u})
            EXPECT_NE(std::find(pages.begin(), pages.end(), (RuntimeVirtualTexturePageKey{0u, x, y})),
                      pages.end()) << x << ", " << y;
}

TEST(RuntimeVirtualTextureTests, OldReaderDrainsBeforeFineLayerIsReassigned)
{
    RuntimeVirtualTexturePageCache cache(MakeTestDesc(2u));
    const RuntimeVirtualTexturePageKey left[] = {{1u, 0u, 0u}, {0u, 0u, 0u}};
    const RuntimeVirtualTexturePageKey right[] = {{0u, 1u, 0u}, {1u, 0u, 0u}};
    std::vector<RuntimeVirtualTexturePageRequest> requests;
    ASSERT_EQ(2u, cache.RequestPages(left, 1u, 2u, requests));
    for (const auto& page : requests)
        cache.MarkPageProjected(page.PhysicalLayer, page.Generation);
    cache.SetPagePinned(1u, true);
    requests.clear();
    EXPECT_EQ(0u, cache.RequestPages(right, 2u, 2u, requests));
    EXPECT_TRUE(cache.Slot(0u)->Published());
    EXPECT_FALSE(cache.Slot(1u)->Published());
    EXPECT_EQ(1u, cache.FindPhysicalLayer(left[1]));
    std::vector<uint32> words;
    ASSERT_TRUE(cache.PackPageTableWords(2u, words));
    EXPECT_EQ(kRuntimeVirtualTextureInvalidLayer, words[22]);
    EXPECT_EQ(0u, words[24]);
    cache.SetPagePinned(1u, false);
    ASSERT_EQ(1u, cache.RequestPages(right, 3u, 2u, requests));
    EXPECT_EQ(1u, requests[0].PhysicalLayer);
    EXPECT_EQ(right[0], requests[0].Key);
    EXPECT_TRUE(cache.Slot(0u)->Published());
}

TEST(RuntimeVirtualTextureTests, ProjectionCompositesLayersAndSamplingFallsBackToCoarsePage)
{
    if (!ShaderCompileService::IsCompilerAvailable())
        GTEST_SKIP() << "Shader compiler unavailable in this build";
    std::unique_ptr<IDevice> device = CreateVulkanDeviceFast();
    if (!device)
        GTEST_SKIP() << "No Vulkan device available";

    std::vector<uint8_t> probeSpv;
    std::string error;
    ASSERT_TRUE(CompileSampleProbe(probeSpv, error)) << error;

    // A non-power-of-two table above the minimum slot size needs alignment padding.
    RuntimeVirtualTextureDesc large = MakeTestDesc(2u);
    large.PageCountX = 17u;
    large.PageCountY = 17u;
    RuntimeVirtualTextureGpuCache largeCache;
    ASSERT_TRUE(largeCache.Initialize(*device, large));
    const auto alignment = device->GetCapabilities().minStorageBufferOffsetAlignment;
    if (alignment > 0u)
        EXPECT_EQ(0u, largeCache.TableSliceForSlot(1u).ByteOffset % alignment);
    largeCache.Release(device.get());

    RuntimeVirtualTextureDesc desc = MakeTestDesc(4u);
    // Mip 1 has 192 texels. The second page starts at 2/3 of the width.
    desc.PageCountX = 3u;
    desc.Projection = RuntimeVirtualTextureProjection::YZ;
    desc.WorldMax = Mathematics::Vector3(1.0f, 1.0f, 1.0f);
    RuntimeVirtualTexturePageCache cpuCache(desc);
    const RuntimeVirtualTexturePageKey fineKey{1u, 0u, 0u};
    const RuntimeVirtualTexturePageKey coarseKey{2u, 0u, 0u};
    ASSERT_EQ(0, cpuCache.RequestPage(fineKey, 0u));
    ASSERT_EQ(1, cpuCache.RequestPage(coarseKey, 0u));
    const RuntimeVirtualTexturePageRequest fineRequest{fineKey, 0u, cpuCache.Slot(0u)->Generation};
    const RuntimeVirtualTexturePageRequest coarseRequest{coarseKey, 1u, cpuCache.Slot(1u)->Generation};

    RuntimeVirtualTextureGpuCache gpuCache;
    ASSERT_TRUE(gpuCache.Initialize(*device, desc));
    RuntimeVirtualTextureProjector projector;
    ASSERT_TRUE(projector.Initialize(*device));

    const TextureHandle red = CreateTestTexture(*device, 255u, 0u, 0u, 255u, true);
    const TextureHandle blue = CreateTestTexture(*device, 0u, 0u, 255u, 255u);
    const TextureHandle white = CreateTestTexture(*device, 255u, 255u, 255u, 255u);
    ASSERT_TRUE(red.IsValid());
    ASSERT_TRUE(blue.IsValid());
    ASSERT_TRUE(white.IsValid());

    RuntimeVirtualTextureProjectionInputs inputs{};
    inputs.Layers = {red, blue, red, red};
    inputs.WeightMap = white;
    inputs.LayerConfigs[0] = {1.0f, 1.0f, RuntimeVirtualTextureWeightSource::Constant};
    inputs.LayerConfigs[1] = {1.0f, 1.0f, RuntimeVirtualTextureWeightSource::Constant};
    inputs.LayerConfigs[2] = {1.0f, 0.0f, RuntimeVirtualTextureWeightSource::Constant};
    inputs.LayerConfigs[3] = {1.0f, 0.0f, RuntimeVirtualTextureWeightSource::Constant};

    {
        std::unique_ptr<CommandList> cmd = device->CreateCommandList(IDevice::QueueType::Graphics);
        ASSERT_TRUE(cmd != nullptr);
        cmd->Begin();
        cmd->Barrier(ResourceBarrier::CreateTextureBarrier(
            gpuCache.Texture(), ResourceState::Undefined, ResourceState::UnorderedAccess, 0u, 1u, 0u,
            desc.PhysicalPages));
        ASSERT_TRUE(projector.RecordProjection(*device, *cmd, gpuCache, fineRequest, inputs));
        ASSERT_TRUE(projector.RecordProjection(*device, *cmd, gpuCache, coarseRequest, inputs));
        cmd->End();
        device->ExecuteCommandLists({cmd.get()});
        device->WaitForIdle();
    }
    cpuCache.MarkPageProjected(fineRequest.PhysicalLayer, fineRequest.Generation);
    cpuCache.MarkPageProjected(coarseRequest.PhysicalLayer, coarseRequest.Generation);

    RuntimeVirtualTextureGpuTableSlice tableSlice{};
    ASSERT_TRUE(gpuCache.SyncPageTable(*device, 0u, cpuCache, 1u, tableSlice));

    DescriptorSetLayoutDesc layout{};
    auto addBinding = [&layout](uint32_t slot, DescriptorType type)
    {
        DescriptorBinding b{};
        b.binding = slot;
        b.type = type;
        b.count = 1u;
        b.shaderStages = kShaderStageCompute;
        b.imageDim = 2u;
        if (type == DescriptorType::Texture)
        {
            b.imageArrayed = true;
            b.imageFilterableFloat = true;
        }
        layout.bindings.push_back(b);
    };
    addBinding(0u, DescriptorType::StorageBuffer);
    addBinding(1u, DescriptorType::Texture);
    addBinding(2u, DescriptorType::Sampler);
    addBinding(3u, DescriptorType::StorageBuffer);
    addBinding(4u, DescriptorType::StorageBuffer);

    ComputePipelineDesc pipeDesc{};
    pipeDesc.ComputeShader = std::make_shared<const std::vector<uint8_t>>(std::move(probeSpv));
    pipeDesc.DescriptorSetLayouts.push_back(device->InternDescriptorSetLayout(layout));
    pipeDesc.DebugName = "RuntimeVirtualTextureSampleProbe";
    const PipelineHandle pipeline =
        device->GetOrCreateComputePipeline(device->InternComputePipeline(pipeDesc));
    ASSERT_TRUE(pipeline.IsValid());

    const ProbeInputGpu probes[2] = {
        {{0.6f, 0.5f, 1.0f, 0.0f}, {0.0f, 0.0f, 0.0f, 0.0f}},
        {{0.9f, 0.5f, 1.0f, 0.0f}, {0.0f, 0.0f, 0.0f, 0.0f}},
    };
    BufferDesc inputDesc{};
    inputDesc.size = sizeof(probes);
    inputDesc.usage = static_cast<uint32_t>(BufferUsage::Storage);
    inputDesc.memoryUsage = BufferMemoryUsage::Upload;
    inputDesc.debugName = "RvtTest.ProbeInputs";
    const BufferHandle inputBuffer = device->CreateBuffer(inputDesc);
    ASSERT_TRUE(inputBuffer.IsValid());
    device->UpdateBuffer(inputBuffer, 0u, sizeof(probes), probes);

    ProbeOutputGpu outputs[2]{};
    BufferDesc outputDesc{};
    outputDesc.size = sizeof(outputs);
    outputDesc.usage = static_cast<uint32_t>(BufferUsage::Storage);
    outputDesc.memoryUsage = BufferMemoryUsage::Upload;
    outputDesc.debugName = "RvtTest.ProbeOutputs";
    const BufferHandle outputBuffer = device->CreateBuffer(outputDesc);
    ASSERT_TRUE(outputBuffer.IsValid());
    device->UpdateBuffer(outputBuffer, 0u, sizeof(outputs), outputs);

    DescriptorSetDesc setDesc{};
    setDesc.layout = layout;
    const DescriptorSetHandle set = device->CreateDescriptorSet(setDesc);
    ASSERT_TRUE(set.IsValid());
    device->UpdateStorageBufferBinding(set, 0u, tableSlice.Buffer, tableSlice.ByteOffset,
                                       tableSlice.ByteSize);
    device->UpdateImageBinding(set, 1u, gpuCache.ArrayView());
    device->UpdateSamplerBinding(set, 2u, gpuCache.LinearClampSampler());
    device->UpdateStorageBufferBinding(set, 3u, outputBuffer, 0u, sizeof(outputs));
    device->UpdateStorageBufferBinding(set, 4u, inputBuffer, 0u, sizeof(probes));

    {
        std::unique_ptr<CommandList> cmd = device->CreateCommandList(IDevice::QueueType::Graphics);
        ASSERT_TRUE(cmd != nullptr);
        cmd->Begin();
        cmd->Barrier(ResourceBarrier::CreateTextureBarrier(
            gpuCache.Texture(), ResourceState::UnorderedAccess, ResourceState::ShaderResource, 0u, 1u,
            0u, desc.PhysicalPages));
        cmd->SetPipeline(pipeline);
        cmd->BindDescriptorSet(0u, set, pipeline);
        cmd->Dispatch(2u, 1u, 1u);
        cmd->End();
        device->ExecuteCommandLists({cmd.get()});
        device->WaitForIdle();
    }

    const void* mapped = device->MapBuffer(outputBuffer);
    ASSERT_NE(nullptr, mapped);
    std::memcpy(outputs, mapped, sizeof(outputs));
    device->UnmapBuffer(outputBuffer);

    EXPECT_EQ(0u, outputs[0].Meta[0]);
    EXPECT_EQ(1u, outputs[0].Meta[1]);
    EXPECT_EQ(1u, outputs[0].Meta[2]);
    EXPECT_EQ(0u, outputs[0].Meta[3]);
    EXPECT_NEAR(0.5f, outputs[0].Color[0], 0.02f);
    EXPECT_NEAR(0.30f, outputs[0].Color[1], 0.005f);
    EXPECT_NEAR(0.5f, outputs[0].Color[2], 0.02f);

    EXPECT_EQ(1u, outputs[1].Meta[0]);
    EXPECT_EQ(2u, outputs[1].Meta[1]);
    EXPECT_EQ(1u, outputs[1].Meta[2]);
    EXPECT_EQ(1u, outputs[1].Meta[3]);
    EXPECT_NEAR(0.5f, outputs[1].Color[0], 0.02f);
    EXPECT_NEAR(0.45f, outputs[1].Color[1], 0.005f);
    EXPECT_NEAR(0.5f, outputs[1].Color[2], 0.02f);

    device->DestroyDescriptorSet(set);
    device->DestroyBuffer(inputBuffer);
    device->DestroyBuffer(outputBuffer);
    device->DestroyTexture(red);
    device->DestroyTexture(blue);
    device->DestroyTexture(white);
    projector.Release(device.get());
    gpuCache.Release(device.get());
    device->Shutdown();
}

TEST(RuntimeVirtualTextureTests, SinglePageCacheDefaultViewSamplesAsTexture2DArray)
{
    if (!ShaderCompileService::IsCompilerAvailable())
        GTEST_SKIP() << "Shader compiler unavailable in this build";

    class CapturingTextureDescDevice final : public VulkanDevice
    {
      public:
        TextureHandle CreateTexture(const TextureDesc& desc) override
        {
            const TextureHandle handle = VulkanDevice::CreateTexture(desc);
            if (handle.IsValid() && desc.debugName &&
                std::strcmp(desc.debugName, "RuntimeVirtualTexture.Cache") == 0)
            {
                LastCacheTexture = handle;
                LastCacheDesc = desc;
            }
            return handle;
        }

        TextureHandle LastCacheTexture{};
        TextureDesc LastCacheDesc{};
    };

    auto device = std::make_unique<CapturingTextureDescDevice>();
    DeviceDesc deviceDesc{};
    deviceDesc.preferredAPI = GraphicsAPI::Vulkan;
    deviceDesc.enableDynamicRendering = true;
    deviceDesc.enableSwapchain = false;
    if (!device->Initialize(deviceDesc))
        GTEST_SKIP() << "No Vulkan device available";

    std::vector<uint8_t> probeSpv;
    std::string error;
    ASSERT_TRUE(CompileSampleProbe(probeSpv, error)) << error;

    RuntimeVirtualTextureDesc desc = MakeTestDesc(1u);
    desc.PageCountX = 1u;
    desc.PageCountY = 1u;
    desc.MaxMipLevels = 1u;
    RuntimeVirtualTexturePageCache cpuCache(desc);
    const RuntimeVirtualTexturePageKey pageKey{0u, 0u, 0u};
    ASSERT_EQ(0, cpuCache.RequestPage(pageKey, 0u));
    const RuntimeVirtualTexturePageRequest request{pageKey, 0u, cpuCache.Slot(0u)->Generation};

    RuntimeVirtualTextureGpuCache gpuCache;
    ASSERT_TRUE(gpuCache.Initialize(*device, desc));
    ASSERT_EQ(device->LastCacheTexture, gpuCache.Texture());
    EXPECT_TRUE(NeedsArrayView(device->LastCacheDesc))
        << "1-page RVT cache must request an array default view for texture2DArray bindings";
    RuntimeVirtualTextureProjector projector;
    ASSERT_TRUE(projector.Initialize(*device));

    const TextureHandle red = CreateTestTexture(*device, 255u, 0u, 0u, 255u);
    const TextureHandle white = CreateTestTexture(*device, 255u, 255u, 255u, 255u);
    ASSERT_TRUE(red.IsValid());
    ASSERT_TRUE(white.IsValid());

    RuntimeVirtualTextureProjectionInputs inputs{};
    inputs.Layers = {red, red, red, red};
    inputs.WeightMap = white;
    inputs.LayerConfigs[0] = {1.0f, 1.0f, RuntimeVirtualTextureWeightSource::Constant};
    inputs.LayerConfigs[1] = {1.0f, 0.0f, RuntimeVirtualTextureWeightSource::Constant};
    inputs.LayerConfigs[2] = {1.0f, 0.0f, RuntimeVirtualTextureWeightSource::Constant};
    inputs.LayerConfigs[3] = {1.0f, 0.0f, RuntimeVirtualTextureWeightSource::Constant};

    {
        std::unique_ptr<CommandList> cmd = device->CreateCommandList(IDevice::QueueType::Graphics);
        ASSERT_TRUE(cmd != nullptr);
        cmd->Begin();
        cmd->Barrier(ResourceBarrier::CreateTextureBarrier(
            gpuCache.Texture(), ResourceState::Undefined, ResourceState::UnorderedAccess, 0u, 1u, 0u,
            desc.PhysicalPages));
        ASSERT_TRUE(projector.RecordProjection(*device, *cmd, gpuCache, request, inputs));
        cmd->End();
        device->ExecuteCommandLists({cmd.get()});
        device->WaitForIdle();
    }
    cpuCache.MarkPageProjected(request.PhysicalLayer, request.Generation);

    RuntimeVirtualTextureGpuTableSlice tableSlice{};
    ASSERT_TRUE(gpuCache.SyncPageTable(*device, 0u, cpuCache, 1u, tableSlice));

    DescriptorSetLayoutDesc layout{};
    auto addBinding = [&layout](uint32_t slot, DescriptorType type)
    {
        DescriptorBinding b{};
        b.binding = slot;
        b.type = type;
        b.count = 1u;
        b.shaderStages = kShaderStageCompute;
        b.imageDim = 2u;
        if (type == DescriptorType::Texture)
        {
            b.imageArrayed = true;
            b.imageFilterableFloat = true;
        }
        layout.bindings.push_back(b);
    };
    addBinding(0u, DescriptorType::StorageBuffer);
    addBinding(1u, DescriptorType::Texture);
    addBinding(2u, DescriptorType::Sampler);
    addBinding(3u, DescriptorType::StorageBuffer);
    addBinding(4u, DescriptorType::StorageBuffer);

    ComputePipelineDesc pipeDesc{};
    pipeDesc.ComputeShader = std::make_shared<const std::vector<uint8_t>>(std::move(probeSpv));
    pipeDesc.DescriptorSetLayouts.push_back(device->InternDescriptorSetLayout(layout));
    pipeDesc.DebugName = "RuntimeVirtualTextureSinglePageProbe";
    const PipelineHandle pipeline =
        device->GetOrCreateComputePipeline(device->InternComputePipeline(pipeDesc));
    ASSERT_TRUE(pipeline.IsValid());

    const ProbeInputGpu probe{{0.5f, 0.5f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f, 0.0f}};
    BufferDesc inputDesc{};
    inputDesc.size = sizeof(probe);
    inputDesc.usage = static_cast<uint32_t>(BufferUsage::Storage);
    inputDesc.memoryUsage = BufferMemoryUsage::Upload;
    inputDesc.debugName = "RvtTest.SinglePageProbeInput";
    const BufferHandle inputBuffer = device->CreateBuffer(inputDesc);
    ASSERT_TRUE(inputBuffer.IsValid());
    device->UpdateBuffer(inputBuffer, 0u, sizeof(probe), &probe);

    ProbeOutputGpu output{};
    BufferDesc outputDesc{};
    outputDesc.size = sizeof(output);
    outputDesc.usage = static_cast<uint32_t>(BufferUsage::Storage);
    outputDesc.memoryUsage = BufferMemoryUsage::Upload;
    outputDesc.debugName = "RvtTest.SinglePageProbeOutput";
    const BufferHandle outputBuffer = device->CreateBuffer(outputDesc);
    ASSERT_TRUE(outputBuffer.IsValid());
    device->UpdateBuffer(outputBuffer, 0u, sizeof(output), &output);

    // Bind the texture's default view (as RenderServicesWorldPass does) to texture2DArray.
    DescriptorSetDesc setDesc{};
    setDesc.layout = layout;
    const DescriptorSetHandle set = device->CreateDescriptorSet(setDesc);
    ASSERT_TRUE(set.IsValid());
    device->UpdateStorageBufferBinding(set, 0u, tableSlice.Buffer, tableSlice.ByteOffset,
                                       tableSlice.ByteSize);
    device->UpdateImageBinding(set, 1u, gpuCache.Texture());
    device->UpdateSamplerBinding(set, 2u, gpuCache.LinearClampSampler());
    device->UpdateStorageBufferBinding(set, 3u, outputBuffer, 0u, sizeof(output));
    device->UpdateStorageBufferBinding(set, 4u, inputBuffer, 0u, sizeof(probe));

    {
        std::unique_ptr<CommandList> cmd = device->CreateCommandList(IDevice::QueueType::Graphics);
        ASSERT_TRUE(cmd != nullptr);
        cmd->Begin();
        cmd->Barrier(ResourceBarrier::CreateTextureBarrier(
            gpuCache.Texture(), ResourceState::UnorderedAccess, ResourceState::ShaderResource, 0u, 1u,
            0u, desc.PhysicalPages));
        cmd->SetPipeline(pipeline);
        cmd->BindDescriptorSet(0u, set, pipeline);
        cmd->Dispatch(1u, 1u, 1u);
        cmd->End();
        device->ExecuteCommandLists({cmd.get()});
        device->WaitForIdle();
    }

    const void* mapped = device->MapBuffer(outputBuffer);
    ASSERT_NE(nullptr, mapped);
    std::memcpy(&output, mapped, sizeof(output));
    device->UnmapBuffer(outputBuffer);

    EXPECT_EQ(0u, output.Meta[0]);
    EXPECT_EQ(0u, output.Meta[1]);
    EXPECT_EQ(1u, output.Meta[2]);
    EXPECT_NEAR(1.0f, output.Color[0], 0.02f);
    EXPECT_NEAR(0.0f, output.Color[1], 0.02f);
    EXPECT_NEAR(0.0f, output.Color[2], 0.02f);

    device->DestroyDescriptorSet(set);
    device->DestroyBuffer(inputBuffer);
    device->DestroyBuffer(outputBuffer);
    device->DestroyTexture(red);
    device->DestroyTexture(white);
    projector.Release(device.get());
    gpuCache.Release(device.get());
    device->Shutdown();
}
