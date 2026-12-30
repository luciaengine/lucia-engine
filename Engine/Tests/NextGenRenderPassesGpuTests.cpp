#include "Engine/Rendering/AdaptiveVoxelOitFeature.h"
#include "Engine/Rendering/ClusterLOD/ClusterLODVisPipelineFeature.h"
#include "Engine/Rendering/LightBvh.h"
#include "Engine/Rendering/Pipeline/Features/HairRenderFeature.h"
#include "Engine/Rendering/Pipeline/Features/NextGenDebugOverlayFeature.h"
#include "Engine/Rendering/Pipeline/Features/VisBufferDecalFeature.h"
#include "Engine/Rendering/Pipeline/Features/VolumetricFroxelLightingFeature.h"
#include "Engine/Rendering/Pipeline/Features/WorldPosReconstructFeature.h"
#include "Engine/Rendering/Pipeline/Nodes/WorldRenderNode.h"
#include "Engine/Rendering/Pipeline/RenderPipelineNodes.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/RestirDirectLighting.h"
#include "Engine/Rendering/RestirDirectLightingFeature.h"
#include "Engine/Rendering/SubsurfaceScatteringFeature.h"
#include "Engine/Rendering/TemporalSuperResolutionFeature.h"
#include "Engine/Rendering/VariableRateShadingFeature.h"
#include "Engine/Rendering/ViewReadbackUtils.h"
#include "Engine/Rendering/WorldRadianceCache.h"
#include "Engine/Rendering/WorldRadianceCacheFeature.h"
#include "Rendering/Common/Utils.h"
#include "Mathematics/MatrixOps.h"
#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
#include "Rendering/Core/RenderGraph/RGResourcePool.h"
#include "Rendering/Core/RenderGraph/RGTransientPool.h"
#include "Rendering/Core/RenderGraph/RGUploadRing.h"
#include "Rendering/Core/VariableRateShading.h"
#include "Rendering/Passes/NextGenRenderOptions.h"
#include "TestDeviceHelper.h"

#include <glm/gtc/packing.hpp>
#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <vector>

using namespace GameEngine;
using namespace GameEngine::Rendering;
using namespace GameEngine::Engine::Renderer;

namespace
{

RenderGraph::RGTexture UploadRgba16fTexture(
    RenderGraph::RGFrame& frame, IDevice& device, const char* name, uint32_t w, uint32_t h,
    const std::vector<glm::vec4>& pixels, uint32_t extraUsage = 0u)
{
    TextureDesc desc{};
    desc.width = w;
    desc.height = h;
    desc.depth = desc.mipLevels = desc.arrayLayers = desc.sampleCount = 1u;
    desc.format = static_cast<uint32_t>(TextureFormat::R16G16B16A16_FLOAT);
    desc.usage = static_cast<uint32_t>(TextureUsage::TransferDst | TextureUsage::ShaderResource) | extraUsage;
    const auto rgTex = frame.CreateTexture(name, desc);

    const size_t rowAlign = std::max<size_t>(4u, device.GetCapabilities().textureCopyRowPitchAlignment);
    const size_t srcRowBytes = size_t(w) * 8u;
    const size_t rowPitch = ((srcRowBytes + rowAlign - 1u) / rowAlign) * rowAlign;
    const auto staging = frame.AllocUpload(rowPitch * h, std::max<uint64_t>(rowAlign, 16u));
    if (staging.Valid())
    {
        auto* base = static_cast<uint8_t*>(staging.Ptr);
        for (uint32_t y = 0; y < h; ++y)
        {
            uint16_t* row = reinterpret_cast<uint16_t*>(base + size_t(y) * rowPitch);
            for (uint32_t x = 0; x < w; ++x)
            {
                const glm::vec4& p = pixels[size_t(y) * w + x];
                row[x * 4u + 0u] = glm::packHalf1x16(p.r);
                row[x * 4u + 1u] = glm::packHalf1x16(p.g);
                row[x * 4u + 2u] = glm::packHalf1x16(p.b);
                row[x * 4u + 3u] = glm::packHalf1x16(p.a);
            }
        }
        const std::string passName = std::string("Upload.") + name;
        frame.AddPass(
            passName.c_str(), PassPhase::kDefault,
            [rgTex](RenderGraph::RGPassBuilder& p) { p.Write(rgTex, RenderGraph::RGTextureWrite::CopyDst); },
            [staging, rgTex, w, h, rowPitch](RenderGraph::RGContext& ctx) {
                ctx.Cmd->CopyBufferToTextureSubresource(staging.Buffer, ctx.GetTexture(rgTex), 0u, 0u, w, h,
                                                        staging.Offset, rowPitch, 1u, 0u, 0u, 0u,
                                                        ResourceState::CopyDest);
            });
    }
    return rgTex;
}

RenderGraph::RGTexture UploadR32fTexture(
    RenderGraph::RGFrame& frame, IDevice& device, const char* name, uint32_t w, uint32_t h,
    const std::vector<float>& values)
{
    TextureDesc desc{};
    desc.width = w;
    desc.height = h;
    desc.depth = desc.mipLevels = desc.arrayLayers = desc.sampleCount = 1u;
    desc.format = static_cast<uint32_t>(TextureFormat::R32_FLOAT);
    desc.usage = static_cast<uint32_t>(TextureUsage::TransferDst | TextureUsage::ShaderResource);
    const auto rgTex = frame.CreateTexture(name, desc);

    const size_t rowAlign = std::max<size_t>(4u, device.GetCapabilities().textureCopyRowPitchAlignment);
    const size_t srcRowBytes = size_t(w) * sizeof(float);
    const size_t rowPitch = ((srcRowBytes + rowAlign - 1u) / rowAlign) * rowAlign;
    const auto staging = frame.AllocUpload(rowPitch * h, std::max<uint64_t>(rowAlign, 16u));
    if (staging.Valid())
    {
        auto* base = static_cast<uint8_t*>(staging.Ptr);
        for (uint32_t y = 0; y < h; ++y)
            std::memcpy(base + size_t(y) * rowPitch, values.data() + size_t(y) * w, srcRowBytes);
        const std::string passName = std::string("Upload.") + name;
        frame.AddPass(
            passName.c_str(), PassPhase::kDefault,
            [rgTex](RenderGraph::RGPassBuilder& p) { p.Write(rgTex, RenderGraph::RGTextureWrite::CopyDst); },
            [staging, rgTex, w, h, rowPitch](RenderGraph::RGContext& ctx) {
                ctx.Cmd->CopyBufferToTextureSubresource(staging.Buffer, ctx.GetTexture(rgTex), 0u, 0u, w, h,
                                                        staging.Offset, rowPitch, 1u, 0u, 0u, 0u,
                                                        ResourceState::CopyDest);
            });
    }
    return rgTex;
}

RenderGraph::RGTexture UploadRgba32fTexture(
    RenderGraph::RGFrame& frame, IDevice& device, const char* name, uint32_t w, uint32_t h,
    const std::vector<glm::vec4>& pixels)
{
    TextureDesc desc{};
    desc.width = w;
    desc.height = h;
    desc.depth = desc.mipLevels = desc.arrayLayers = desc.sampleCount = 1u;
    desc.format = static_cast<uint32_t>(TextureFormat::R32G32B32A32_FLOAT);
    desc.usage = static_cast<uint32_t>(TextureUsage::TransferDst | TextureUsage::ShaderResource);
    const auto rgTex = frame.CreateTexture(name, desc);

    const size_t rowAlign = std::max<size_t>(4u, device.GetCapabilities().textureCopyRowPitchAlignment);
    const size_t srcRowBytes = size_t(w) * 16u;
    const size_t rowPitch = ((srcRowBytes + rowAlign - 1u) / rowAlign) * rowAlign;
    const auto staging = frame.AllocUpload(rowPitch * h, std::max<uint64_t>(rowAlign, 16u));
    if (staging.Valid())
    {
        auto* base = static_cast<uint8_t*>(staging.Ptr);
        for (uint32_t y = 0; y < h; ++y)
            std::memcpy(base + size_t(y) * rowPitch, pixels.data() + size_t(y) * w, srcRowBytes);
        const std::string passName = std::string("Upload.") + name;
        frame.AddPass(
            passName.c_str(), PassPhase::kDefault,
            [rgTex](RenderGraph::RGPassBuilder& p) { p.Write(rgTex, RenderGraph::RGTextureWrite::CopyDst); },
            [staging, rgTex, w, h, rowPitch](RenderGraph::RGContext& ctx) {
                ctx.Cmd->CopyBufferToTextureSubresource(staging.Buffer, ctx.GetTexture(rgTex), 0u, 0u, w, h,
                                                        staging.Offset, rowPitch, 1u, 0u, 0u, 0u,
                                                        ResourceState::CopyDest);
            });
    }
    return rgTex;
}

std::vector<glm::vec4> UnpackRgba16fReadback(const ViewReadbackResult& rb)
{
    std::vector<glm::vec4> out(size_t(rb.width) * size_t(rb.height));
    for (uint32_t y = 0; y < rb.height; ++y)
    {
        const uint8_t* row = rb.pixels.data() + size_t(y) * size_t(rb.width) * 8u;
        for (uint32_t x = 0; x < rb.width; ++x)
        {
            uint16_t h[4] = {};
            std::memcpy(h, row + size_t(x) * 8u, 8u);
            out[size_t(y) * rb.width + x] = glm::vec4(
                glm::unpackHalf1x16(h[0]), glm::unpackHalf1x16(h[1]),
                glm::unpackHalf1x16(h[2]), glm::unpackHalf1x16(h[3]));
        }
    }
    return out;
}

void ExpectAllFinite(const std::vector<glm::vec4>& pixels, const char* label)
{
    for (size_t i = 0; i < pixels.size(); ++i)
    {
        ASSERT_TRUE(std::isfinite(pixels[i].r) && std::isfinite(pixels[i].g) &&
                    std::isfinite(pixels[i].b) && std::isfinite(pixels[i].a))
            << label << " produced non-finite pixel at index " << i;
    }
}

} // namespace

TEST(NextGenRenderPassesGpuTests, SubsurfaceScatteringBurleyBlurBleedsWarmRedAndStopsAtDepthCliff)
{
    auto device = CreateVulkanDeviceFast();
    if (!device)
        GTEST_SKIP() << "No headless GPU device available";

    constexpr uint32_t kSize = 32u;
    std::vector<glm::vec4> color(size_t(kSize) * kSize, glm::vec4(0.0f, 0.0f, 0.0f, 1.0f));
    std::vector<glm::vec4> mask(size_t(kSize) * kSize, glm::vec4(1.0f, 1.0f, 1.0f, 1.0f));
    std::vector<float> depth(size_t(kSize) * kSize, 0.5f);

    // Bright central spot at (16, 16) on a close plane (raw Reverse-Z depth = 0.5 -> ~0.2 m with near=0.1, far=100).
    for (uint32_t y = 15u; y <= 17u; ++y)
    {
        for (uint32_t x = 15u; x <= 17u; ++x)
            color[size_t(y) * kSize + x] = glm::vec4(6.0f, 6.0f, 6.0f, 1.0f);
    }
    // Depth cliff starting at x >= 19 (far background at raw depth 0.02 -> ~4.8 m away): blur must stop here.
    for (uint32_t y = 0u; y < kSize; ++y)
    {
        for (uint32_t x = 19u; x < kSize; ++x)
            depth[size_t(y) * kSize + x] = 0.02f;
    }

    RenderGraph::RGResourcePool persistent(device.get());
    RenderGraph::RGTransientPool transient(device.get());
    RenderGraph::RGUploadRing ring(device.get(), 2, 1024 * 1024);
    RenderGraph::RGFrame frame(device.get(), &persistent, &transient, &ring);

    SubsurfaceScatteringFeature feature;
    SubsurfaceScatteringSettings settings{};
    settings.Enabled = true;
    settings.HalfKernelTaps = 8u;
    settings.Profile = SubsurfaceProfile::Skin();
    settings.Profile.ScatterScale = 4.0f;

    frame.BeginFrame(1u);
    const auto colorRg = UploadRgba16fTexture(frame, *device, "SsssColor", kSize, kSize, color);
    const auto maskRg = UploadRgba16fTexture(frame, *device, "SsssMask", kSize, kSize, mask);
    const auto depthRg = UploadR32fTexture(frame, *device, "SsssDepth", kSize, kSize, depth);

    const auto outRg = feature.DeclareSeparablePasses(
        frame, *device, colorRg, depthRg, maskRg, kSize, kSize, 1.5f, 1.5f, 0.1f, 100.0f, settings);
    ASSERT_TRUE(feature.IsReady()) << "ssss_blur.shaderpkg failed to load";
    ASSERT_TRUE(outRg.IsValid());

    auto ticket = RequestTextureReadbackRG(device.get(), frame, outRg, "SsssReadback");
    ASSERT_NE(ticket, nullptr);

    frame.Execute();
    OnFrameSubmittedReadbacksRG(frame, frame.SubmissionToken());
    device->WaitForIdle();

    ViewReadbackResult rb{};
    ASSERT_TRUE(ticket->TryGet(rb));
    const auto pixels = UnpackRgba16fReadback(rb);
    ASSERT_NO_FATAL_FAILURE(ExpectAllFinite(pixels, "SSSS"));

    // Pixel (5, 16) sits 10 px left of the bright patch (~0.083 m away, beyond both blue's and green's
    // 3*mfp decay lengths while still inside red's broad diffusion tail): skin must bleed warm red (R > G > B).
    const glm::vec4 tailBleed = pixels[16u * kSize + 5u];
    EXPECT_GT(tailBleed.r, 0.03f) << "Expected warm subsurface scatter in the diffusion tail";
    EXPECT_GT(tailBleed.r, tailBleed.g) << "Skin Burley MFP should bleed red farther than green in scatter tail";
    EXPECT_GT(tailBleed.g, tailBleed.b) << "Skin Burley MFP should bleed green farther than blue in scatter tail";

    // Pixel (20, 16) is 3 px right of the bright patch across the depth cliff -> edge-stopped near zero.
    const glm::vec4 acrossCliff = pixels[16u * kSize + 20u];
    EXPECT_LT(std::max({acrossCliff.r, acrossCliff.g, acrossCliff.b}), 0.01f)
        << "Depth cliff should prevent subsurface bleed onto background";

    feature.OnDeviceRebuilt(nullptr);
    device->Shutdown();
}

TEST(NextGenRenderPassesGpuTests, TsrSharpeningRelaxesOnMovingAndReactiveDetail)
{
    auto device = CreateVulkanDeviceFast();
    if (!device)
        GTEST_SKIP() << "No headless GPU device available";

    constexpr uint32_t size = 16;
    constexpr uint32_t center = 8 * size + 8;
    std::vector<glm::vec4> color(size * size, glm::vec4(0.3f));
    color[center] = glm::vec4(0.5f);
    const std::vector<float> depth(size * size, 0.5f);
    RenderGraph::RGResourcePool persistent(device.get());
    RenderGraph::RGTransientPool transient(device.get());
    RenderGraph::RGUploadRing ring(device.get(), 2, 2 * 1024 * 1024);
    RenderGraph::RGFrame frame(device.get(), &persistent, &transient, &ring);
    TemporalSuperResolutionFeature feature;
    float samples[3]{};
    for (uint32_t i = 0; i < 3; ++i)
    {
        frame.BeginFrame(i);
        const std::vector<glm::vec4> motion(size * size, glm::vec4(i == 1 ? 0.25f : 0.0f, 0, 0, 0));
        const std::vector<float> reactive(size * size, i == 2 ? 1.0f : 0.0f);
        TemporalSuperResolutionInputs in{};
        in.ColorInput = UploadRgba16fTexture(frame, *device, "Detail", size, size, color);
        in.DepthInput = UploadR32fTexture(frame, *device, "Depth", size, size, depth);
        in.MotionVectors = UploadRgba16fTexture(frame, *device, "Motion", size, size, motion);
        in.ReactiveMask = UploadR32fTexture(frame, *device, "Reactive", size, size, reactive);
        in.RenderWidth = in.RenderHeight = in.OutputWidth = in.OutputHeight = size;
        TemporalSuperResolutionSettings settings{};
        settings.Enabled = settings.EnableRcas = true;
        settings.Sharpness = settings.ReactiveScale = 1.0f;
        const auto out = feature.DeclarePasses(frame, *device, in, settings);
        auto ticket = RequestTextureReadbackRG(device.get(), frame, out.UpscaledColor, "DetailOut");
        ASSERT_NE(ticket, nullptr);
        frame.Execute();
        OnFrameSubmittedReadbacksRG(frame, frame.SubmissionToken());
        device->WaitForIdle();
        ViewReadbackResult result{};
        ASSERT_TRUE(ticket->TryGet(result));
        const auto pixels = UnpackRgba16fReadback(result);
        ASSERT_EQ(pixels.size(), size * size);
        samples[i] = pixels[center].r;
        EXPECT_FLOAT_EQ(pixels[center].a, 1.0f);
    }
    EXPECT_GT(samples[0], 0.51f);
    EXPECT_GT(samples[0], samples[1] + 0.01f);
    EXPECT_GE(samples[1], 0.5f);
    EXPECT_NEAR(samples[2], 0.5f, 0.001f);
}

TEST(NextGenRenderPassesGpuTests, TemporalSuperResolutionUpscalesWithRcasAndAccumulatesHistory)
{
    auto device = CreateVulkanDeviceFast();
    if (!device)
        GTEST_SKIP() << "No headless GPU device available";

    constexpr uint32_t kInW = 16u;
    constexpr uint32_t kInH = 16u;
    constexpr uint32_t kOutW = 32u;
    constexpr uint32_t kOutH = 32u;

    std::vector<glm::vec4> colorF1(size_t(kInW) * kInH, glm::vec4(0.1f, 0.1f, 0.1f, 1.0f));
    std::vector<glm::vec4> colorF2(size_t(kInW) * kInH, glm::vec4(0.1f, 0.1f, 0.1f, 1.0f));
    // Frame 2: place a red/blue checkerboard inside [4..12) so the 3x3 YCoCg variance box spans both
    // red and blue; a center pixel that is blue in Frame 2 must still accumulate Frame 1's red history!
    for (uint32_t y = 4u; y < 12u; ++y)
    {
        for (uint32_t x = 4u; x < 12u; ++x)
        {
            colorF1[size_t(y) * kInW + x] = glm::vec4(1.0f, 0.2f, 0.2f, 1.0f);
            const bool alt = ((x + y) & 1u) == 0u;
            colorF2[size_t(y) * kInW + x] =
                alt ? glm::vec4(0.2f, 0.2f, 1.0f, 1.0f) : glm::vec4(0.95f, 0.2f, 0.2f, 1.0f);
        }
    }
    const std::vector<float> depth(size_t(kInW) * kInH, 0.5f);
    const std::vector<glm::vec4> zeroMotion(size_t(kInW) * kInH, glm::vec4(0.0f));
    const std::vector<float> zeroReactive(size_t(kInW) * kInH, 0.0f);

    RenderGraph::RGResourcePool persistent(device.get());
    RenderGraph::RGTransientPool transient(device.get());
    RenderGraph::RGUploadRing ring(device.get(), 2, 2 * 1024 * 1024);
    RenderGraph::RGFrame frame(device.get(), &persistent, &transient, &ring);

    TemporalSuperResolutionFeature feature;

    // Frame 1: cold start with ResetHistory=true -> upscales red square cleanly from 16x16 to 32x32.
    std::vector<glm::vec4> histF1Pixels;
    {
        frame.BeginFrame(1u);
        TemporalSuperResolutionInputs in{};
        in.ColorInput = UploadRgba16fTexture(frame, *device, "TsrInF1", kInW, kInH, colorF1);
        in.DepthInput = UploadR32fTexture(frame, *device, "TsrDepthF1", kInW, kInH, depth);
        in.MotionVectors = UploadRgba16fTexture(frame, *device, "TsrMotionF1", kInW, kInH, zeroMotion);
        in.ReactiveMask = UploadR32fTexture(frame, *device, "TsrReactF1", kInW, kInH, zeroReactive);
        in.RenderWidth = kInW;
        in.RenderHeight = kInH;
        in.OutputWidth = kOutW;
        in.OutputHeight = kOutH;

        TemporalSuperResolutionSettings s{};
        s.Enabled = true;
        s.EnableRcas = true;
        s.Sharpness = 0.4f;
        s.ResetHistory = true;

        const auto out = feature.DeclarePasses(frame, *device, in, s);
        ASSERT_TRUE(feature.IsReady()) << "tsr_resolve/tsr_rcas shaderpkgs failed to load";
        ASSERT_TRUE(out.UpscaledColor.IsValid());
        ASSERT_TRUE(out.HistoryColor.IsValid());

        auto upTicket = RequestTextureReadbackRG(device.get(), frame, out.UpscaledColor, "TsrUpF1");
        auto histTicket = RequestTextureReadbackRG(device.get(), frame, out.HistoryColor, "TsrHistF1");
        ASSERT_NE(upTicket, nullptr);
        ASSERT_NE(histTicket, nullptr);

        frame.Execute();
        OnFrameSubmittedReadbacksRG(frame, frame.SubmissionToken());
        device->WaitForIdle();

        ViewReadbackResult upRb{}, histRb{};
        ASSERT_TRUE(upTicket->TryGet(upRb));
        ASSERT_TRUE(histTicket->TryGet(histRb));
        ASSERT_EQ(upRb.width, kOutW);
        ASSERT_EQ(upRb.height, kOutH);

        const auto upPixels = UnpackRgba16fReadback(upRb);
        histF1Pixels = UnpackRgba16fReadback(histRb);
        ASSERT_NO_FATAL_FAILURE(ExpectAllFinite(upPixels, "TSR.UpF1"));
        ASSERT_NO_FATAL_FAILURE(ExpectAllFinite(histF1Pixels, "TSR.HistF1"));

        const glm::vec4 center = upPixels[16u * kOutW + 16u];
        EXPECT_GT(center.r, 0.75f);
        EXPECT_LT(center.b, 0.35f);
        const glm::vec4 corner = upPixels[2u * kOutW + 2u];
        EXPECT_LT(corner.r, 0.25f);
    }

    // Frame 2: feed Frame 1's history into a blue input with high BaseHistoryBlend -> output must retain
    // temporal contribution from previous frame (not collapse purely to zero-red).
    {
        frame.BeginFrame(2u);
        TemporalSuperResolutionInputs in{};
        in.ColorInput = UploadRgba16fTexture(frame, *device, "TsrInF2", kInW, kInH, colorF2);
        in.DepthInput = UploadR32fTexture(frame, *device, "TsrDepthF2", kInW, kInH, depth);
        in.MotionVectors = UploadRgba16fTexture(frame, *device, "TsrMotionF2", kInW, kInH, zeroMotion);
        in.ReactiveMask = UploadR32fTexture(frame, *device, "TsrReactF2", kInW, kInH, zeroReactive);
        in.PrevHistory = UploadRgba16fTexture(frame, *device, "TsrPrevHistF2", kOutW, kOutH, histF1Pixels);
        in.RenderWidth = kInW;
        in.RenderHeight = kInH;
        in.OutputWidth = kOutW;
        in.OutputHeight = kOutH;

        TemporalSuperResolutionSettings s{};
        s.Enabled = true;
        s.EnableRcas = false;
        s.BaseHistoryBlend = 0.85f;
        s.VarianceClipGamma = 4.0f;
        s.ResetHistory = false;

        const auto out = feature.DeclarePasses(frame, *device, in, s);
        ASSERT_TRUE(out.UpscaledColor.IsValid());
        auto upTicket = RequestTextureReadbackRG(device.get(), frame, out.UpscaledColor, "TsrUpF2");
        ASSERT_NE(upTicket, nullptr);

        frame.Execute();
        OnFrameSubmittedReadbacksRG(frame, frame.SubmissionToken());
        device->WaitForIdle();

        ViewReadbackResult upRb{};
        ASSERT_TRUE(upTicket->TryGet(upRb));
        const auto upPixels = UnpackRgba16fReadback(upRb);
        ASSERT_NO_FATAL_FAILURE(ExpectAllFinite(upPixels, "TSR.UpF2"));

        const glm::vec4 center = upPixels[16u * kOutW + 16u];
        EXPECT_GT(center.r, 0.50f) << "Previous red history inside the 3x3 variance box should accumulate into Frame 2";
        EXPECT_GT(center.b, 0.20f) << "Current frame blue input should also contribute";
    }

    feature.OnDeviceRebuilt(nullptr);
    device->Shutdown();
}

TEST(NextGenRenderPassesGpuTests, WorldRadianceCacheInjectsAndProducesFiniteIndirectLight)
{
    auto device = CreateVulkanDeviceFast();
    if (!device)
        GTEST_SKIP() << "No headless GPU device available";

    constexpr uint32_t kSize = 32u;
    std::vector<glm::vec4> worldPosDepth(size_t(kSize) * kSize);
    std::vector<glm::vec4> worldNormal(size_t(kSize) * kSize);
    std::vector<glm::vec4> albedoMetallic(size_t(kSize) * kSize, glm::vec4(0.8f, 0.8f, 0.8f, 0.0f));
    std::vector<glm::vec4> directLight(size_t(kSize) * kSize, glm::vec4(0.0f, 0.0f, 0.0f, 1.0f));
    std::vector<glm::vec4> zeroTex(size_t(kSize) * kSize, glm::vec4(0.0f, 0.0f, 0.0f, 1.0f));

    for (uint32_t y = 0; y < kSize; ++y)
    {
        for (uint32_t x = 0; x < kSize; ++x)
        {
            const size_t idx = size_t(y) * kSize + x;
            const float fy = (float(y) / float(kSize) - 0.5f) * 2.0f;
            if (x < kSize / 2u)
            {
                // Left half: brightly lit red wall at x = -1 facing +X.
                worldPosDepth[idx] = glm::vec4(-1.0f, fy, 0.0f, 2.0f);
                worldNormal[idx] = glm::vec4(1.0f, 0.0f, 0.0f, 1.0f);
                directLight[idx] = glm::vec4(8.0f, 0.4f, 0.2f, 1.0f);
            }
            else
            {
                // Right half: receiver wall at x = +0.5 facing -X toward the lit red wall.
                worldPosDepth[idx] = glm::vec4(0.5f, fy, 0.0f, 2.0f);
                worldNormal[idx] = glm::vec4(-1.0f, 0.0f, 0.0f, 1.0f);
                directLight[idx] = glm::vec4(0.0f, 0.0f, 0.0f, 1.0f);
            }
        }
    }

    RenderGraph::RGResourcePool persistent(device.get());
    RenderGraph::RGTransientPool transient(device.get());
    RenderGraph::RGUploadRing ring(device.get(), 2, 2 * 1024 * 1024);
    RenderGraph::RGFrame frame(device.get(), &persistent, &transient, &ring);

    WorldRadianceCacheFeature feature;
    WorldRadianceCacheSettings settings{};
    settings.Enabled = true;
    settings.MaxHashCells = 4096u;
    settings.BaseCellSize = 0.5f;
    settings.TileSize = 8u;
    settings.RaysPerProbe = 32u;
    settings.MaxTraceDistance = 4.0f;
    settings.SkyRadiance = glm::vec3(0.05f, 0.08f, 0.14f);
    settings.CameraPos = glm::vec3(0.0f, 0.0f, 2.0f);
    settings.EnableScreenSpaceTrace = false;
    settings.ResetCache = true;
    settings.FrameIndex = 1u;

    frame.BeginFrame(1u);
    WorldRadianceCacheInputs in{};
    in.WorldPosDepth = UploadRgba32fTexture(frame, *device, "WrcPos", kSize, kSize, worldPosDepth);
    in.WorldNormal = UploadRgba16fTexture(frame, *device, "WrcNorm", kSize, kSize, worldNormal);
    in.AlbedoMetallic = UploadRgba16fTexture(frame, *device, "WrcAlbedo", kSize, kSize, albedoMetallic);
    in.DirectLight = UploadRgba16fTexture(frame, *device, "WrcDirect", kSize, kSize, directLight);
    in.SceneColor = UploadRgba16fTexture(frame, *device, "WrcScene", kSize, kSize, directLight);
    in.PrevIndirect = UploadRgba16fTexture(frame, *device, "WrcPrevInd", kSize, kSize, zeroTex);
    in.Width = kSize;
    in.Height = kSize;

    const auto out = feature.DeclarePasses(frame, *device, in, settings);
    ASSERT_TRUE(feature.IsReady()) << "WorldRadianceCache compute shaders failed to load";
    ASSERT_TRUE(out.IndirectLight.IsValid());
    ASSERT_GT(out.ProbeGridWidth, 0u);
    ASSERT_GT(out.ProbeGridHeight, 0u);

    auto ticket = RequestTextureReadbackRG(device.get(), frame, out.IndirectLight, "WrcReadback");
    ASSERT_NE(ticket, nullptr);

    frame.Execute();
    OnFrameSubmittedReadbacksRG(frame, frame.SubmissionToken());
    device->WaitForIdle();

    ViewReadbackResult rb{};
    ASSERT_TRUE(ticket->TryGet(rb));
    const auto pixels = UnpackRgba16fReadback(rb);
    ASSERT_NO_FATAL_FAILURE(ExpectAllFinite(pixels, "WorldRadianceCache"));

    // Receiver wall on the right half should receive non-zero finite indirect radiance from the hash grid/sky.
    const glm::vec4 recv = pixels[16u * kSize + 24u];
    EXPECT_GT(std::max({recv.r, recv.g, recv.b}), 0.01f)
        << "WorldRadianceCache should produce non-zero indirect light on receiver pixels";

    feature.OnDeviceRebuilt(nullptr);
    device->Shutdown();
}

TEST(NextGenRenderPassesGpuTests, AdaptiveVoxelOitCompositesScrambledFragmentsMatchingReference)
{
    auto device = CreateVulkanDeviceFast();
    if (!device)
        GTEST_SKIP() << "No headless GPU device available";

    constexpr uint32_t kSize = 16u;
    constexpr float kNear = 0.1f;
    constexpr float kFar = 100.0f;
    // Raw Reverse-Z depth for opaque wall at linear Z = 10.0 m:
    // z_lin = (near * far) / (near + raw * (far - near)) => raw = (near * (far - z)) / (z * (far - near))
    constexpr float kOpaqueZ = 10.0f;
    const float rawOpaqueDepth = (kNear * (kFar - kOpaqueZ)) / (kOpaqueZ * (kFar - kNear));

    const glm::vec4 bgColor(0.10f, 0.10f, 0.80f, 1.0f);
    std::vector<glm::vec4> opaqueColor(size_t(kSize) * kSize, bgColor);
    std::vector<float> opaqueDepth(size_t(kSize) * kSize, rawOpaqueDepth);

    // Submit 3 fragments at (8, 8) in deliberately SCRAMBLED order:
    // 1. Far green (z = 5.0, alpha = 0.5)
    // 2. Occluded yellow BEHIND opaque wall (z = 25.0, alpha = 0.9) — must be rejected!
    // 3. Near red (z = 1.5, alpha = 0.6)
    const std::vector<AvboitFragment> frags = {
        {8u, 8u, 5.0f, 0.50f, 0.10f, 0.95f, 0.10f, 0.0f},
        {8u, 8u, 25.0f, 0.90f, 1.00f, 1.00f, 0.00f, 0.0f},
        {8u, 8u, 1.5f, 0.60f, 0.95f, 0.10f, 0.10f, 0.0f},
    };
    const Mathematics::Vector3 expected = AvboitCompositeReference(
        Mathematics::Vector3(bgColor.r, bgColor.g, bgColor.b), kOpaqueZ, frags);

    RenderGraph::RGResourcePool persistent(device.get());
    RenderGraph::RGTransientPool transient(device.get());
    RenderGraph::RGUploadRing ring(device.get(), 2, 1024 * 1024);
    RenderGraph::RGFrame frame(device.get(), &persistent, &transient, &ring);

    AdaptiveVoxelOitFeature feature;
    AvboitSettings settings{};
    settings.Enabled = true;
    settings.SlabCount = 8u;

    frame.BeginFrame(1u);
    const auto colorRg = UploadRgba16fTexture(frame, *device, "AvboitBg", kSize, kSize, opaqueColor);
    const auto depthRg = UploadR32fTexture(frame, *device, "AvboitDepth", kSize, kSize, opaqueDepth);

    BufferDesc fragBufDesc{};
    fragBufDesc.size = frags.size() * sizeof(AvboitFragment);
    fragBufDesc.usage = static_cast<uint32_t>(BufferUsage::Storage | BufferUsage::TransferDst);
    fragBufDesc.debugName = "AvboitFragments";
    const auto fragBufRg = frame.CreateBuffer("AvboitFragments", fragBufDesc);
    const auto fragUpload = frame.AllocUpload(fragBufDesc.size, 16u);
    ASSERT_TRUE(fragUpload.Valid());
    std::memcpy(fragUpload.Ptr, frags.data(), fragBufDesc.size);
    frame.AddPass(
        "Upload.AvboitFragments", PassPhase::kDefault,
        [fragBufRg](RenderGraph::RGPassBuilder& p) { p.Write(fragBufRg, RenderGraph::RGBufferWrite::CopyDst); },
        [fragUpload, fragBufRg, sz = fragBufDesc.size](RenderGraph::RGContext& ctx) {
            ctx.Cmd->CopyBuffer(fragUpload.Buffer, ctx.GetBuffer(fragBufRg), sz, fragUpload.Offset, 0u);
        });

    const auto outRg = feature.DeclarePasses(
        frame, *device, colorRg, depthRg, fragBufRg, static_cast<uint32_t>(frags.size()),
        kSize, kSize, kNear, kFar, settings);
    ASSERT_TRUE(feature.IsReady()) << "AVBOIT compute shaders failed to load";
    ASSERT_TRUE(outRg.IsValid());

    auto ticket = RequestTextureReadbackRG(device.get(), frame, outRg, "AvboitReadback");
    ASSERT_NE(ticket, nullptr);

    frame.Execute();
    OnFrameSubmittedReadbacksRG(frame, frame.SubmissionToken());
    device->WaitForIdle();

    ViewReadbackResult rb{};
    ASSERT_TRUE(ticket->TryGet(rb));
    const auto pixels = UnpackRgba16fReadback(rb);
    ASSERT_NO_FATAL_FAILURE(ExpectAllFinite(pixels, "AVBOIT"));

    // Uncovered pixel (2, 2) stays exact opaque blue background.
    const glm::vec4 uncovered = pixels[2u * kSize + 2u];
    EXPECT_NEAR(uncovered.r, bgColor.r, 1e-2f);
    EXPECT_NEAR(uncovered.g, bgColor.g, 1e-2f);
    EXPECT_NEAR(uncovered.b, bgColor.b, 1e-2f);

    // Covered pixel (8, 8) matches exact front-to-back Porter-Duff reference (near red over far green over blue;
    // occluded yellow behind opaque wall rejected).
    const glm::vec4 covered = pixels[8u * kSize + 8u];
    EXPECT_NEAR(covered.r, expected[0], 0.08f) << "AVBOIT red channel mismatch vs sorted Porter-Duff reference";
    EXPECT_NEAR(covered.g, expected[1], 0.08f) << "AVBOIT green channel mismatch vs sorted Porter-Duff reference";
    EXPECT_NEAR(covered.b, expected[2], 0.08f) << "AVBOIT blue channel mismatch vs sorted Porter-Duff reference";

    feature.OnDeviceRebuilt(nullptr);
    device->Shutdown();
}

TEST(NextGenRenderPassesGpuTests, ClusterLodCompositeRespectsReverseZDepthOverSceneColor)
{
    auto device = CreateVulkanDeviceFast();
    if (!device)
        GTEST_SKIP() << "No headless GPU device available";

    constexpr uint32_t kSize = 16u;
    std::vector<glm::vec4> sceneColor(size_t(kSize) * kSize, glm::vec4(0.10f, 0.20f, 0.90f, 1.0f));
    std::vector<float> sceneDepth(size_t(kSize) * kSize, 0.50f);
    std::vector<glm::vec4> clodColor(size_t(kSize) * kSize);
    std::vector<float> clodDepth(size_t(kSize) * kSize);
    for (uint32_t y = 0; y < kSize; ++y)
    {
        for (uint32_t x = 0; x < kSize; ++x)
        {
            const bool leftHalf = (x < kSize / 2u);
            clodColor[size_t(y) * kSize + x] =
                leftHalf ? glm::vec4(0.95f, 0.10f, 0.10f, 1.0f) : glm::vec4(0.10f, 0.95f, 0.10f, 1.0f);
            // Reverse-Z: 0.8 is closer than 0.5 (replaces background); 0.2 is farther (rejected).
            clodDepth[size_t(y) * kSize + x] = leftHalf ? 0.80f : 0.20f;
        }
    }

    RenderGraph::RGResourcePool persistent(device.get());
    RenderGraph::RGTransientPool transient(device.get());
    RenderGraph::RGUploadRing ring(device.get(), 2, 1024 * 1024);
    RenderGraph::RGFrame frame(device.get(), &persistent, &transient, &ring);

    ClusterLODVisPipelineFeature feature;
    frame.BeginFrame(1u);
    const auto sceneColorRg = UploadRgba16fTexture(frame, *device, "ClodCompBgColor", kSize, kSize, sceneColor);
    const auto sceneDepthRg = UploadR32fTexture(frame, *device, "ClodCompBgDepth", kSize, kSize, sceneDepth);
    const auto clodColorRg = UploadRgba16fTexture(frame, *device, "ClodCompFgColor", kSize, kSize, clodColor);
    const auto clodDepthRg = UploadR32fTexture(frame, *device, "ClodCompFgDepth", kSize, kSize, clodDepth);

    const auto compOut = feature.DeclareCompositePass(
        frame, *device, sceneColorRg, sceneDepthRg, clodColorRg, clodDepthRg, kSize, kSize);
    ASSERT_TRUE(feature.IsReady()) << "ClusterLOD composite shader failed to load";
    ASSERT_TRUE(compOut.CompositeColor.IsValid());

    auto ticket = RequestTextureReadbackRG(device.get(), frame, compOut.CompositeColor, "ClodCompReadback");
    ASSERT_NE(ticket, nullptr);

    frame.Execute();
    OnFrameSubmittedReadbacksRG(frame, frame.SubmissionToken());
    device->WaitForIdle();

    ViewReadbackResult rb{};
    ASSERT_TRUE(ticket->TryGet(rb));
    const auto pixels = UnpackRgba16fReadback(rb);
    ASSERT_NO_FATAL_FAILURE(ExpectAllFinite(pixels, "ClusterLodComposite"));

    const glm::vec4 left = pixels[8u * kSize + 4u];
    const glm::vec4 right = pixels[8u * kSize + 12u];
    EXPECT_GT(left.r, 0.85f) << "Closer ClusterLOD fragment should win reverse-Z test over background";
    EXPECT_LT(left.b, 0.25f);
    EXPECT_GT(right.b, 0.80f) << "Occluded ClusterLOD fragment behind scene depth must preserve background blue";
    EXPECT_LT(right.g, 0.30f);

    feature.OnDeviceRebuilt(nullptr);
    device->Shutdown();
}

TEST(NextGenRenderPassesGpuTests, ClusterLodAnalyticalSpecularAAWidensRoughnessOnCurvedTriangle)
{
    auto device = CreateVulkanDeviceFast();
    if (!device)
        GTEST_SKIP() << "No headless GPU device available";

    constexpr uint32_t kSize = 64u;
    ClusterLODCullViewGPU view{};
    view.viewProj[0] = 1.0f;
    view.viewProj[5] = 1.0f;
    view.viewProj[10] = 1.0f;
    view.viewProj[15] = 1.0f;
    const std::vector<Mathematics::Vector4> planes = {
        { 1.0f,  0.0f,  0.0f, 10.0f},
        {-1.0f,  0.0f,  0.0f, 10.0f},
        { 0.0f,  1.0f,  0.0f, 10.0f},
        { 0.0f, -1.0f,  0.0f, 10.0f},
        { 0.0f,  0.0f,  1.0f, 10.0f},
        { 0.0f,  0.0f, -1.0f, 10.0f},
    };
    for (size_t i = 0; i < 6; ++i)
    {
        view.frustumPlanes[i][0] = planes[i].x;
        view.frustumPlanes[i][1] = planes[i].y;
        view.frustumPlanes[i][2] = planes[i].z;
        view.frustumPlanes[i][3] = planes[i].w;
    }
    view.cameraPosAndNear[2] = -2.0f;
    view.cameraPosAndNear[3] = 0.1f;
    view.viewportAndError[0] = static_cast<float>(kSize);
    view.viewportAndError[1] = static_cast<float>(kSize);
    view.viewportAndError[2] = 100.0f;
    view.viewportAndError[3] = 32.0f;
    view.candidateAndHzb[0] = 1u;
    view.candidateAndHzb[3] = 1u;
    view.extraParams[0] = 0.0f;

    auto runNormalRoughnessArm = [&](bool curvedNormals, float& outRoughness)
    {
        std::vector<ClusterLODInstanceGPU> instances(1);
        instances[0].boundsScaleFlags[1] = 1.0f;

        std::vector<ClusterLODClusterGPU> clusters(1);
        clusters[0].boundSphere[2] = 0.5f;
        clusters[0].boundSphere[3] = 0.5f;
        clusters[0].geomRange[1] = 4u;
        clusters[0].geomRange[3] = 2u;
        clusters[0].lodErrorAndFlags[1] = 1.0e9f;

        const float halfSize = curvedNormals ? 0.12f : 0.60f;
        std::vector<ClusterLODVertexGPU> vertices(4);
        auto setV = [&](size_t idx, float x, float y, float nx, float ny, float nz)
        {
            const float len = std::max(std::sqrt(nx * nx + ny * ny + nz * nz), 1e-4f);
            vertices[idx].posU[0] = x;
            vertices[idx].posU[1] = y;
            vertices[idx].posU[2] = 0.5f;
            vertices[idx].posU[3] = 0.5f;
            vertices[idx].normalV[0] = nx / len;
            vertices[idx].normalV[1] = ny / len;
            vertices[idx].normalV[2] = nz / len;
            vertices[idx].normalV[3] = 0.5f;
        };
        if (curvedNormals)
        {
            setV(0u, -halfSize, -halfSize, -0.80f, -0.40f, -0.45f);
            setV(1u,  halfSize, -halfSize,  0.80f, -0.40f, -0.45f);
            setV(2u,  halfSize,  halfSize,  0.80f,  0.40f, -0.45f);
            setV(3u, -halfSize,  halfSize, -0.80f,  0.40f, -0.45f);
        }
        else
        {
            setV(0u, -halfSize, -halfSize, 0.0f, 0.0f, -1.0f);
            setV(1u,  halfSize, -halfSize, 0.0f, 0.0f, -1.0f);
            setV(2u,  halfSize,  halfSize, 0.0f, 0.0f, -1.0f);
            setV(3u, -halfSize,  halfSize, 0.0f, 0.0f, -1.0f);
        }

        const std::vector<uint32_t> indices = {0u, 1u, 2u, 0u, 2u, 3u};
        std::vector<ClusterLODVisibleClusterGPU> candidates(1);
        candidates[0].instanceIndex = 0u;
        candidates[0].clusterIndex = 0u;
        candidates[0].reserved = 0u;

        std::vector<ClusterLODVisMaterialGPU> materials(1);
        materials[0].BaseColorAndAlpha = Mathematics::Vector4(0.8f, 0.8f, 0.8f, 1.0f);
        materials[0].EmissiveAndRoughness[3] = 0.08f;

        RenderGraph::RGResourcePool persistent(device.get());
        RenderGraph::RGTransientPool transient(device.get());
        RenderGraph::RGUploadRing ring(device.get(), 2, 1024 * 1024);
        RenderGraph::RGFrame frame(device.get(), &persistent, &transient, &ring);

        auto uploadBuf = [&](const char* name, BufferUsage usage, size_t bytes, const void* data)
        {
            BufferDesc bd{};
            bd.size = bytes;
            bd.usage = static_cast<uint32_t>(usage | BufferUsage::TransferDst);
            bd.memoryUsage = BufferMemoryUsage::DeviceLocal;
            bd.debugName = name;
            const auto rg = frame.CreateBuffer(name, bd);
            const auto stg = frame.AllocUpload(bytes, 16u);
            if (stg.Valid())
            {
                std::memcpy(stg.Ptr, data, bytes);
                frame.AddPass(
                    name, PassPhase::kDefault,
                    [rg](RenderGraph::RGPassBuilder& b) { b.Write(rg, RenderGraph::RGBufferWrite::CopyDst); },
                    [stg, rg, bytes](RenderGraph::RGContext& ctx) {
                        ctx.Cmd->CopyBuffer(stg.Buffer, ctx.GetBuffer(rg), bytes, stg.Offset, 0u);
                    });
            }
            return rg;
        };

        ClusterLODVisPipelineFeature feature;
        frame.BeginFrame(1u);
        ClusterLODVisPipelineInputs in{};
        in.Width = kSize;
        in.Height = kSize;
        in.CandidateCount = 1u;
        in.VisibleCapacity = 32u;
        in.MaterialCount = 1u;
        in.PreferMeshShaders = false;
        in.Params.SunDirectionAndIntensity = Mathematics::Vector4(0.0f, 0.0f, -1.0f, 2.0f);
        in.ViewBufferBytes = sizeof(view);
        in.InstancesBytes = sizeof(ClusterLODInstanceGPU);
        in.ClustersBytes = sizeof(ClusterLODClusterGPU);
        in.CandidatesBytes = sizeof(ClusterLODVisibleClusterGPU);
        in.VerticesBytes = sizeof(ClusterLODVertexGPU) * vertices.size();
        in.IndicesBytes = sizeof(uint32_t) * indices.size();
        in.MaterialsBytes = sizeof(ClusterLODVisMaterialGPU);
        in.ViewBuffer = uploadBuf("ClodSpecAA.View", BufferUsage::Uniform, in.ViewBufferBytes, &view);
        in.InstancesBuffer = uploadBuf("ClodSpecAA.Inst", BufferUsage::Storage, in.InstancesBytes, instances.data());
        in.ClustersBuffer = uploadBuf("ClodSpecAA.Clus", BufferUsage::Storage, in.ClustersBytes, clusters.data());
        in.CandidatesBuffer = uploadBuf("ClodSpecAA.Cand", BufferUsage::Storage, in.CandidatesBytes, candidates.data());
        in.VerticesBuffer = uploadBuf("ClodSpecAA.Vtx", BufferUsage::Storage, in.VerticesBytes, vertices.data());
        in.IndicesBuffer = uploadBuf("ClodSpecAA.Idx", BufferUsage::Storage, in.IndicesBytes, indices.data());
        in.MaterialsBuffer = uploadBuf("ClodSpecAA.Mat", BufferUsage::Storage, in.MaterialsBytes, materials.data());

        const auto out = feature.DeclarePasses(frame, *device, in);
        ASSERT_TRUE(out.NormalRoughness.IsValid());
        auto ticket = RequestTextureReadbackRG(device.get(), frame, out.NormalRoughness, "ClodSpecAANormReadback");
        ASSERT_NE(ticket, nullptr);

        frame.Execute();
        OnFrameSubmittedReadbacksRG(frame, frame.SubmissionToken());
        device->WaitForIdle();

        ViewReadbackResult rb{};
        ASSERT_TRUE(ticket->TryGet(rb));
        const auto pixels = UnpackRgba16fReadback(rb);
        ASSERT_NO_FATAL_FAILURE(ExpectAllFinite(pixels, curvedNormals ? "ClodSpecAA_Curved" : "ClodSpecAA_Flat"));
        outRoughness = pixels[32u * kSize + 32u].a;
        feature.OnDeviceRebuilt(nullptr);
    };

    float flatRoughness = 0.0f;
    float curvedRoughness = 0.0f;
    ASSERT_NO_FATAL_FAILURE(runNormalRoughnessArm(false, flatRoughness));
    ASSERT_NO_FATAL_FAILURE(runNormalRoughnessArm(true, curvedRoughness));

    EXPECT_NEAR(flatRoughness, 0.08f, 0.02f);
    EXPECT_GT(curvedRoughness, flatRoughness + 0.05f)
        << "Analytical Specular AA must widen roughness under high normal curvature";

    device->Shutdown();
}

TEST(NextGenRenderPassesGpuTests, VisBufferDecalProjectsInsideObbAndRespectsAngleFade)
{
    auto device = CreateVulkanDeviceFast();
    if (!device)
        GTEST_SKIP() << "No headless GPU device available";

    constexpr uint32_t kSize = 32u;
    std::vector<glm::vec4> sceneColor(size_t(kSize) * kSize, glm::vec4(0.30f, 0.30f, 0.30f, 1.0f));
    std::vector<glm::vec4> worldPos(size_t(kSize) * kSize);
    std::vector<glm::vec4> worldNormal(size_t(kSize) * kSize);
    for (uint32_t y = 0; y < kSize; ++y)
    {
        for (uint32_t x = 0; x < kSize; ++x)
        {
            const float wx = static_cast<float>(x) - 16.0f;
            const float wz = static_cast<float>(y) - 16.0f;
            worldPos[size_t(y) * kSize + x] = glm::vec4(wx, 0.0f, wz, 5.0f);
            // Lower rows (y >= 20) have perpendicular normal (1,0,0) -> rejected by angle fade.
            worldNormal[size_t(y) * kSize + x] =
                (y < 20u) ? glm::vec4(0.0f, 1.0f, 0.0f, 0.5f) : glm::vec4(1.0f, 0.0f, 0.0f, 0.5f);
        }
    }

    const Mathematics::Matrix4x4 scaleM = Mathematics::MakeScale({10.0f, 4.0f, 24.0f});
    VisBufferDecalGPU decal{};
    decal.WorldToLocal = Mathematics::Inverse(scaleM);
    decal.AlbedoOpacity = Mathematics::Vector4(0.95f, 0.10f, 0.10f, 1.0f);
    decal.RoughnessMetallicEdge = Mathematics::Vector4(0.5f, 0.0f, 0.05f, 0.40f);
    decal.DecalForwardAndFlags = Mathematics::Vector4(0.0f, 1.0f, 0.0f, 0.0f);

    RenderGraph::RGResourcePool persistent(device.get());
    RenderGraph::RGTransientPool transient(device.get());
    RenderGraph::RGUploadRing ring(device.get(), 2, 1024 * 1024);
    RenderGraph::RGFrame frame(device.get(), &persistent, &transient, &ring);

    VisBufferDecalFeature feature;
    frame.BeginFrame(1u);
    VisBufferDecalInputs in{};
    in.SceneColor = UploadRgba16fTexture(frame, *device, "VisDecalScene", kSize, kSize, sceneColor);
    in.WorldPosDepth = UploadRgba32fTexture(frame, *device, "VisDecalPos", kSize, kSize, worldPos);
    in.NormalRoughness = UploadRgba16fTexture(frame, *device, "VisDecalNorm", kSize, kSize, worldNormal);
    in.Width = kSize;
    in.Height = kSize;
    in.Decals = std::span<const VisBufferDecalGPU>(&decal, 1u);

    const VisBufferDecalOutputs out = feature.DeclarePasses(frame, *device, in);
    ASSERT_TRUE(feature.IsReady());
    ASSERT_TRUE(out.OutputColor.IsValid());

    auto ticket = RequestTextureReadbackRG(device.get(), frame, out.OutputColor, "VisDecalReadback");
    ASSERT_NE(ticket, nullptr);

    frame.Execute();
    OnFrameSubmittedReadbacksRG(frame, frame.SubmissionToken());
    device->WaitForIdle();

    ViewReadbackResult rb{};
    ASSERT_TRUE(ticket->TryGet(rb));
    const auto pixels = UnpackRgba16fReadback(rb);
    ASSERT_NO_FATAL_FAILURE(ExpectAllFinite(pixels, "VisBufferDecal"));

    const glm::vec4 insideFacing = pixels[12u * kSize + 16u];  // (0,0,-4): inside OBB, facing decal
    const glm::vec4 outsideObb = pixels[12u * kSize + 2u];     // (-14,0,-4): outside OBB
    const glm::vec4 insideGrazing = pixels[22u * kSize + 16u]; // (0,0,6): inside OBB, grazing normal

    EXPECT_GT(insideFacing.r, 0.80f);
    EXPECT_LT(insideFacing.g, 0.25f);
    EXPECT_NEAR(outsideObb.r, 0.30f, 0.05f);
    EXPECT_NEAR(insideGrazing.r, 0.30f, 0.05f);

    feature.OnDeviceRebuilt(nullptr);
    device->Shutdown();
}

TEST(NextGenRenderPassesGpuTests, HairSimulateXpbdAndMarschnerShadingProducesRAndTtLobes)
{
    auto device = CreateVulkanDeviceFast();
    if (!device)
        GTEST_SKIP() << "No headless GPU device available";

    // Part A: XPBD strand simulation with pinned root + rest-length constraint + capsule collision.
    constexpr uint32_t kVerts = 8u;
    constexpr float kRestLen = 0.08f;
    std::vector<HairStrandHeaderGPU> headers(1);
    headers[0].FirstVertex = 0u;
    headers[0].VertexCount = kVerts;
    headers[0].MaterialIndex = 0u;

    std::vector<HairStrandVertexGPU> initVerts(kVerts);
    for (uint32_t i = 0; i < kVerts; ++i)
    {
        const float px = static_cast<float>(i) * kRestLen;
        initVerts[i].PositionInvMass = Mathematics::Vector4(px, 0.40f, 0.0f, (i == 0u) ? 0.0f : 1.0f);
        initVerts[i].PrevPositionRestLen = Mathematics::Vector4(px, 0.40f, 0.0f, kRestLen);
        initVerts[i].VelocityThickness = Mathematics::Vector4(0.0f, 0.0f, 0.0f, 0.015f);
        initVerts[i].TangentAndCoord =
            Mathematics::Vector4(1.0f, 0.0f, 0.0f, static_cast<float>(i) / static_cast<float>(kVerts - 1u));
    }

    HairCapsuleColliderGPU collider{};
    collider.PointARadius = Mathematics::Vector4(0.28f, 0.10f, -0.20f, 0.18f);
    collider.PointBFriction = Mathematics::Vector4(0.28f, 0.10f, 0.20f, 0.10f);

    HairRenderFeature feature;
    {
        BufferDesc hdrDesc{};
        hdrDesc.size = sizeof(HairStrandHeaderGPU);
        hdrDesc.usage = static_cast<uint32_t>(BufferUsage::Storage | BufferUsage::TransferDst);
        hdrDesc.memoryUsage = BufferMemoryUsage::DeviceLocal;
        const auto hdrHandle = device->CreateBuffer(hdrDesc);

        BufferDesc vtxDesc{};
        vtxDesc.size = sizeof(HairStrandVertexGPU) * initVerts.size();
        vtxDesc.usage = static_cast<uint32_t>(BufferUsage::Storage | BufferUsage::TransferDst | BufferUsage::TransferSrc);
        vtxDesc.memoryUsage = BufferMemoryUsage::DeviceLocal;
        const auto vtxHandle = device->CreateBuffer(vtxDesc);

        BufferDesc colDesc{};
        colDesc.size = sizeof(HairCapsuleColliderGPU);
        colDesc.usage = static_cast<uint32_t>(BufferUsage::Storage | BufferUsage::TransferDst);
        colDesc.memoryUsage = BufferMemoryUsage::DeviceLocal;
        const auto colHandle = device->CreateBuffer(colDesc);

        BufferDesc rbDesc{};
        rbDesc.size = vtxDesc.size;
        rbDesc.usage = static_cast<uint32_t>(BufferUsage::TransferDst);
        rbDesc.memoryUsage = BufferMemoryUsage::Readback;
        const auto rbHandle = device->CreateBuffer(rbDesc);

        RenderGraph::RGResourcePool persistent(device.get());
        RenderGraph::RGTransientPool transient(device.get());
        RenderGraph::RGUploadRing ring(device.get(), 2, 1024 * 1024);
        RenderGraph::RGFrame frame(device.get(), &persistent, &transient, &ring);

        for (uint32_t step = 0; step < 8u; ++step)
        {
            frame.BeginFrame(step + 1u);
            const auto hdrRg = frame.ImportExternalBuffer("HairTest.Hdr", hdrHandle, hdrDesc.size);
            const auto vtxRg = frame.ImportExternalBuffer("HairTest.Vtx", vtxHandle, vtxDesc.size);
            const auto colRg = frame.ImportExternalBuffer("HairTest.Col", colHandle, colDesc.size);
            if (step == 0u)
            {
                const auto uH = frame.AllocUpload(hdrDesc.size, 16u);
                const auto uV = frame.AllocUpload(vtxDesc.size, 16u);
                const auto uC = frame.AllocUpload(colDesc.size, 16u);
                std::memcpy(uH.Ptr, headers.data(), hdrDesc.size);
                std::memcpy(uV.Ptr, initVerts.data(), vtxDesc.size);
                std::memcpy(uC.Ptr, &collider, colDesc.size);
                frame.AddPass(
                    "Upload.HairSim", PassPhase::kDefault,
                    [hdrRg, vtxRg, colRg](RenderGraph::RGPassBuilder& b) {
                        b.Write(hdrRg, RenderGraph::RGBufferWrite::CopyDst);
                        b.Write(vtxRg, RenderGraph::RGBufferWrite::CopyDst);
                        b.Write(colRg, RenderGraph::RGBufferWrite::CopyDst);
                    },
                    [uH, uV, uC, hdrRg, vtxRg, colRg, hSz = hdrDesc.size, vSz = vtxDesc.size,
                     cSz = colDesc.size](RenderGraph::RGContext& ctx) {
                        ctx.Cmd->CopyBuffer(uH.Buffer, ctx.GetBuffer(hdrRg), hSz, uH.Offset, 0u);
                        ctx.Cmd->CopyBuffer(uV.Buffer, ctx.GetBuffer(vtxRg), vSz, uV.Offset, 0u);
                        ctx.Cmd->CopyBuffer(uC.Buffer, ctx.GetBuffer(colRg), cSz, uC.Offset, 0u);
                    });
            }

            HairSimulateInputs simIn{};
            simIn.HeadersBuffer = hdrRg;
            simIn.HeadersBytes = hdrDesc.size;
            simIn.VerticesBuffer = vtxRg;
            simIn.VerticesBytes = vtxDesc.size;
            simIn.CollidersBuffer = colRg;
            simIn.CollidersBytes = colDesc.size;
            simIn.StrandCount = 1u;
            simIn.ColliderCount = 1u;
            simIn.Settings.DeltaTime = 1.0f / 60.0f;
            simIn.Settings.Substeps = 6u;
            simIn.Settings.Stiffness = 0.98f;
            feature.DeclareSimulatePass(frame, *device, simIn);
            ASSERT_TRUE(feature.IsReady());

            if (step == 7u)
            {
                const auto rbRg = frame.ImportExternalBuffer("HairTest.Rb", rbHandle, rbDesc.size);
                frame.AddPass(
                    "Copy.HairRb", PassPhase::kDefault,
                    [vtxRg, rbRg](RenderGraph::RGPassBuilder& b) {
                        b.Read(vtxRg, RenderGraph::RGBufferRead::CopySrc);
                        b.Write(rbRg, RenderGraph::RGBufferWrite::CopyDst);
                        b.PreventCulling();
                    },
                    [vtxRg, rbRg, sz = vtxDesc.size](RenderGraph::RGContext& ctx) {
                        ctx.Cmd->CopyBuffer(ctx.GetBuffer(vtxRg), ctx.GetBuffer(rbRg), sz, 0u, 0u);
                    });
            }
            frame.Execute();
            device->WaitForIdle();
        }

        const auto* outV = static_cast<const HairStrandVertexGPU*>(device->MapBuffer(rbHandle));
        ASSERT_NE(outV, nullptr);
        EXPECT_NEAR(outV[0].PositionInvMass.x, 0.0f, 1e-4f);
        EXPECT_NEAR(outV[0].PositionInvMass.y, 0.40f, 1e-4f);
        EXPECT_LT(outV[kVerts - 1u].PositionInvMass.y, 0.36f) << "Strand tip must droop under gravity";
        for (uint32_t i = 1; i < kVerts; ++i)
        {
            const Mathematics::Vector3 p0(outV[i - 1u].PositionInvMass.x, outV[i - 1u].PositionInvMass.y,
                                          outV[i - 1u].PositionInvMass.z);
            const Mathematics::Vector3 p1(outV[i].PositionInvMass.x, outV[i].PositionInvMass.y,
                                          outV[i].PositionInvMass.z);
            const float segLen = (p1 - p0).Length();
            EXPECT_NEAR(segLen, kRestLen, kRestLen * 0.12f);

            const float zClamped = std::clamp(p1.z, -0.20f, 0.20f);
            const Mathematics::Vector3 closest(0.28f, 0.10f, zClamped);
            EXPECT_GE((p1 - closest).Length(), 0.18f + 0.015f - 5e-3f)
                << "XPBD vertex " << i << " penetrated capsule collider";
        }
        device->UnmapBuffer(rbHandle);
        device->DestroyBuffer(rbHandle);
        device->DestroyBuffer(colHandle);
        device->DestroyBuffer(vtxHandle);
        device->DestroyBuffer(hdrHandle);
    }

    // Part B: Marschner shading over background (front-lit R + backlit TT transmission).
    constexpr uint32_t kSize = 32u;
    const glm::vec4 bg(0.02f, 0.02f, 0.04f, 1.0f);
    std::vector<glm::vec4> sceneColor(size_t(kSize) * kSize, bg);

    HairStrandHeaderGPU shadeHdr{};
    shadeHdr.FirstVertex = 0u;
    shadeHdr.VertexCount = 2u;
    shadeHdr.MaterialIndex = 0u;
    std::vector<HairStrandVertexGPU> shadeVerts(2);
    shadeVerts[0].PositionInvMass = Mathematics::Vector4(0.0f, 0.6f, 0.5f, 0.0f);
    shadeVerts[0].VelocityThickness = Mathematics::Vector4(0.0f, 0.0f, 0.0f, 0.12f);
    shadeVerts[0].TangentAndCoord = Mathematics::Vector4(0.0f, -1.0f, 0.0f, 0.0f);
    shadeVerts[1].PositionInvMass = Mathematics::Vector4(0.0f, -0.6f, 0.5f, 1.0f);
    shadeVerts[1].VelocityThickness = Mathematics::Vector4(0.0f, 0.0f, 0.0f, 0.12f);
    shadeVerts[1].TangentAndCoord = Mathematics::Vector4(0.0f, -1.0f, 0.0f, 1.0f);

    HairMaterialParamsGPU mat{};
    mat.BaseColorAlpha = Mathematics::Vector4(0.65f, 0.25f, 0.12f, 1.0f);
    mat.SunColorAndIntensity = Mathematics::Vector4(1.0f, 0.95f, 0.90f, 4.0f);

    std::vector<HairStrandHeaderGPU> shadeHeaders{shadeHdr};
    auto runShadeArm = [&](const Mathematics::Vector3& sunDir, glm::vec4& outCenter, glm::vec4& outCorner)
    {
        RenderGraph::RGResourcePool persistent(device.get());
        RenderGraph::RGTransientPool transient(device.get());
        RenderGraph::RGUploadRing ring(device.get(), 2, 1024 * 1024);
        RenderGraph::RGFrame frame(device.get(), &persistent, &transient, &ring);

        frame.BeginFrame(1u);
        const auto sceneRg = UploadRgba16fTexture(frame, *device, "HairShadeBg", kSize, kSize, sceneColor);
        auto makeSsbo = [&](const char* name, size_t bytes, const void* ptr)
        {
            BufferDesc bd{};
            bd.size = bytes;
            bd.usage = static_cast<uint32_t>(BufferUsage::Storage | BufferUsage::TransferDst);
            bd.memoryUsage = BufferMemoryUsage::DeviceLocal;
            bd.debugName = name;
            const auto rg = frame.CreateBuffer(name, bd);
            const auto stg = frame.AllocUpload(bytes, 16u);
            std::memcpy(stg.Ptr, ptr, bytes);
            frame.AddPass(
                name, PassPhase::kDefault,
                [rg](RenderGraph::RGPassBuilder& b) { b.Write(rg, RenderGraph::RGBufferWrite::CopyDst); },
                [stg, rg, bytes](RenderGraph::RGContext& ctx) {
                    ctx.Cmd->CopyBuffer(stg.Buffer, ctx.GetBuffer(rg), bytes, stg.Offset, 0u);
                });
            return rg;
        };

        HairShadeInputs shadeIn{};
        shadeIn.SceneColor = sceneRg;
        shadeIn.OpacityBounds = Mathematics::Vector4(0, 0, 0, 0.5f);
        shadeIn.HeadersBytes = sizeof(HairStrandHeaderGPU) * shadeHeaders.size();
        shadeIn.VerticesBytes = sizeof(HairStrandVertexGPU) * shadeVerts.size();
        shadeIn.MaterialsBytes = sizeof(HairMaterialParamsGPU);
        shadeIn.HeadersBuffer = makeSsbo("HairShade.Hdr", shadeIn.HeadersBytes, shadeHeaders.data());
        shadeIn.VerticesBuffer = makeSsbo("HairShade.Vtx", shadeIn.VerticesBytes, shadeVerts.data());
        shadeIn.MaterialsBuffer = makeSsbo("HairShade.Mat", shadeIn.MaterialsBytes, &mat);
        shadeIn.StrandCount = static_cast<uint32_t>(shadeHeaders.size());
        shadeIn.MaterialCount = 1u;
        shadeIn.Settings.ViewProj = Mathematics::Matrix4x4::Identity();
        shadeIn.Settings.CameraPos = Mathematics::Vector3(0.0f, 0.0f, -2.0f);
        shadeIn.Settings.SunDirection = sunDir;
        shadeIn.Settings.SunIntensity = 4.0f;
        shadeIn.Settings.Width = kSize;
        shadeIn.Settings.Height = kSize;

        const auto outRg = feature.DeclareShadePass(frame, *device, shadeIn);
        ASSERT_TRUE(outRg.IsValid());
        auto ticket = RequestTextureReadbackRG(device.get(), frame, outRg, "HairShadeReadback");
        ASSERT_NE(ticket, nullptr);
        frame.Execute();
        OnFrameSubmittedReadbacksRG(frame, frame.SubmissionToken());
        device->WaitForIdle();

        ViewReadbackResult rb{};
        ASSERT_TRUE(ticket->TryGet(rb));
        const auto pixels = UnpackRgba16fReadback(rb);
        ASSERT_NO_FATAL_FAILURE(ExpectAllFinite(pixels, "HairMarschnerShade"));
        outCenter = pixels[16u * kSize + 16u];
        outCorner = pixels[2u * kSize + 2u];
    };

    glm::vec4 frontCenter{}, frontCorner{}, backCenter{}, backCorner{};
    ASSERT_NO_FATAL_FAILURE(runShadeArm({0.0f, 0.0f, -1.0f}, frontCenter, frontCorner));
    ASSERT_NO_FATAL_FAILURE(runShadeArm({0.0f, 0.0f,  1.0f}, backCenter, backCorner));

    EXPECT_GT(frontCenter.r, 0.08f) << "Front-lit Marschner R+diffuse lobe must illuminate strand";
    EXPECT_GT(backCenter.r, 0.08f) << "Backlit Marschner TT transmission must illuminate strand";
    EXPECT_NEAR(frontCorner.r, bg.r, 1e-2f);
    EXPECT_NEAR(backCorner.b, bg.b, 1e-2f);

    // A second strand toward the light is outside the camera clip volume. Only its shadow
    // should change the center pixel. The reversed light puts it behind the receiver.
    shadeHdr.FirstVertex = 2;
    shadeHeaders.push_back(shadeHdr);
    shadeVerts.resize(4);
    for (size_t i = 0; i < 2; ++i)
    {
        shadeVerts[i + 2] = shadeVerts[i];
        shadeVerts[i + 2].PositionInvMass.z = -0.5f;
    }
    glm::vec4 shadow{}, corner{}, reversed{};
    ASSERT_NO_FATAL_FAILURE(runShadeArm({0.0f, 0.0f, -1.0f}, shadow, corner));
    ASSERT_NO_FATAL_FAILURE(runShadeArm({0.0f, 0.0f, 1.0f}, reversed, corner));
    EXPECT_LT(shadow.r, frontCenter.r * 0.75f);
    EXPECT_NEAR(reversed.r, backCenter.r, 0.01f);
    EXPECT_NEAR(corner.b, bg.b, 0.01f);

    feature.OnDeviceRebuilt(nullptr);
    device->Shutdown();
}

TEST(NextGenRenderPassesGpuTests, HairWetnessAddsLockCurvedWaterFilmSpecularAndDarkensAbsorption)
{
    auto device = CreateVulkanDeviceFast();
    if (!device)
        GTEST_SKIP() << "No headless GPU device available";

    constexpr uint32_t kSize = 32u;
    const glm::vec4 bg(0.05f, 0.05f, 0.08f, 1.0f);
    const std::vector<glm::vec4> sceneColor(size_t(kSize) * kSize, bg);

    HairStrandHeaderGPU shadeHdr{};
    shadeHdr.FirstVertex = 0u;
    shadeHdr.VertexCount = 2u;
    shadeHdr.MaterialIndex = 0u;

    std::vector<HairStrandVertexGPU> shadeVerts(2);
    shadeVerts[0].PositionInvMass = Mathematics::Vector4(0.0f, 0.6f, 0.5f, 0.0f);
    shadeVerts[0].VelocityThickness = Mathematics::Vector4(0.0f, 0.0f, 0.0f, 0.12f);
    shadeVerts[0].TangentAndCoord = Mathematics::Vector4(0.0f, -1.0f, 0.0f, 0.0f);
    shadeVerts[1].PositionInvMass = Mathematics::Vector4(0.0f, -0.6f, 0.5f, 1.0f);
    shadeVerts[1].VelocityThickness = Mathematics::Vector4(0.0f, 0.0f, 0.0f, 0.12f);
    shadeVerts[1].TangentAndCoord = Mathematics::Vector4(0.0f, -1.0f, 0.0f, 1.0f);
    const std::vector<HairStrandHeaderGPU> shadeHeaders{shadeHdr};

    HairRenderFeature feature;
    auto runArm = [&](float wetness, const Mathematics::Vector3& sunDir, glm::vec4& outCenter)
    {
        HairMaterialParamsGPU mat{};
        mat.BaseColorAlpha = Mathematics::Vector4(0.65f, 0.25f, 0.12f, 1.0f);
        mat.SunColorAndIntensity = Mathematics::Vector4(1.0f, 0.95f, 0.90f, 4.0f);
        mat.WetnessParams = Mathematics::Vector4(wetness, 0.08f, 1.333f, 0.55f);

        RenderGraph::RGResourcePool persistent(device.get());
        RenderGraph::RGTransientPool transient(device.get());
        RenderGraph::RGUploadRing ring(device.get(), 2, 1024 * 1024);
        RenderGraph::RGFrame frame(device.get(), &persistent, &transient, &ring);

        frame.BeginFrame(1u);
        const auto sceneRg = UploadRgba16fTexture(frame, *device, "HairWetBg", kSize, kSize, sceneColor);
        auto makeSsbo = [&](const char* name, size_t bytes, const void* ptr)
        {
            BufferDesc bd{};
            bd.size = bytes;
            bd.usage = static_cast<uint32_t>(BufferUsage::Storage | BufferUsage::TransferDst);
            bd.memoryUsage = BufferMemoryUsage::DeviceLocal;
            bd.debugName = name;
            const auto rg = frame.CreateBuffer(name, bd);
            const auto stg = frame.AllocUpload(bytes, 16u);
            std::memcpy(stg.Ptr, ptr, bytes);
            frame.AddPass(
                name, PassPhase::kDefault,
                [rg](RenderGraph::RGPassBuilder& b) { b.Write(rg, RenderGraph::RGBufferWrite::CopyDst); },
                [stg, rg, bytes](RenderGraph::RGContext& ctx) {
                    ctx.Cmd->CopyBuffer(stg.Buffer, ctx.GetBuffer(rg), bytes, stg.Offset, 0u);
                });
            return rg;
        };

        HairShadeInputs shadeIn{};
        shadeIn.SceneColor = sceneRg;
        shadeIn.HeadersBytes = sizeof(HairStrandHeaderGPU) * shadeHeaders.size();
        shadeIn.VerticesBytes = sizeof(HairStrandVertexGPU) * shadeVerts.size();
        shadeIn.MaterialsBytes = sizeof(HairMaterialParamsGPU);
        shadeIn.HeadersBuffer = makeSsbo("HairWet.Hdr", shadeIn.HeadersBytes, shadeHeaders.data());
        shadeIn.VerticesBuffer = makeSsbo("HairWet.Vtx", shadeIn.VerticesBytes, shadeVerts.data());
        shadeIn.MaterialsBuffer = makeSsbo("HairWet.Mat", shadeIn.MaterialsBytes, &mat);
        shadeIn.StrandCount = 1u;
        shadeIn.MaterialCount = 1u;
        shadeIn.Settings.ViewProj = Mathematics::Matrix4x4::Identity();
        shadeIn.Settings.CameraPos = Mathematics::Vector3(0.0f, 0.0f, -2.0f);
        shadeIn.Settings.SunDirection = sunDir;
        shadeIn.Settings.SunIntensity = 4.0f;
        shadeIn.Settings.Width = kSize;
        shadeIn.Settings.Height = kSize;

        const auto outRg = feature.DeclareShadePass(frame, *device, shadeIn);
        ASSERT_TRUE(outRg.IsValid());
        auto ticket = RequestTextureReadbackRG(device.get(), frame, outRg, "HairWetReadback");
        ASSERT_NE(ticket, nullptr);
        frame.Execute();
        OnFrameSubmittedReadbacksRG(frame, frame.SubmissionToken());
        device->WaitForIdle();

        ViewReadbackResult rb{};
        ASSERT_TRUE(ticket->TryGet(rb));
        const auto pixels = UnpackRgba16fReadback(rb);
        ASSERT_NO_FATAL_FAILURE(ExpectAllFinite(pixels, "HairWetMarschnerShade"));
        outCenter = pixels[16u * kSize + 16u];
    };

    auto luma = [](const glm::vec4& c) { return 0.2126f * c.r + 0.7152f * c.g + 0.0722f * c.b; };

    glm::vec4 drySpec{}, wetSpec{}, dryBack{}, wetBack{};
    ASSERT_NO_FATAL_FAILURE(runArm(0.0f, {0.0f, 0.0f, -1.0f}, drySpec));
    ASSERT_NO_FATAL_FAILURE(runArm(1.0f, {0.0f, 0.0f, -1.0f}, wetSpec));
    ASSERT_NO_FATAL_FAILURE(runArm(0.0f, {0.0f, 0.0f,  1.0f}, dryBack));
    ASSERT_NO_FATAL_FAILURE(runArm(1.0f, {0.0f, 0.0f,  1.0f}, wetBack));

    EXPECT_GT(luma(wetSpec), luma(drySpec)) << "Wet water film must sharpen lock-aligned specular highlight";
    EXPECT_LT(luma(wetBack), luma(dryBack)) << "Wet hair must darken transmitted/diffuse scattering";

    feature.OnDeviceRebuilt(nullptr);
    device->Shutdown();
}

TEST(NextGenRenderPassesGpuTests, VolumetricFroxelLightingScattersLocalLightAndAttenuatesBeerLambert)
{
    auto device = CreateVulkanDeviceFast();
    if (!device)
        GTEST_SKIP() << "No headless GPU device available";

    constexpr uint32_t kSize = 32u;
    constexpr float kNear = 0.1f;
    constexpr float kFar = 100.0f;
    const Mathematics::Matrix4x4 view = Mathematics::MakeLookAtLH(
        Mathematics::Vector3(0.0f, 0.0f, 0.0f),
        Mathematics::Vector3(0.0f, 0.0f, 1.0f),
        Mathematics::Vector3(0.0f, 1.0f, 0.0f));
    const Mathematics::Matrix4x4 proj = Mathematics::MakePerspectiveLH_ZO_ReverseZ(1.04719755f, 1.0f, kNear, kFar);
    const Mathematics::Matrix4x4 viewProj = proj * view;

    // Distant wall at z = +20.0 m -> reverse-Z depth = (near*(far-z)) / (z*(far-near))
    constexpr float kWallZ = 20.0f;
    const float rawWallDepth = (kNear * (kFar - kWallZ)) / (kWallZ * (kFar - kNear));
    std::vector<glm::vec4> sceneColor(size_t(kSize) * kSize, glm::vec4(0.80f, 0.80f, 0.80f, 1.0f));
    std::vector<float> depth(size_t(kSize) * kSize, rawWallDepth);

    VolumetricFroxelLightGPU pointLight{};
    pointLight.PositionAndRange = Mathematics::Vector4(-3.0f, 0.0f, 6.0f, 9.0f);
    pointLight.ColorAndIntensity = Mathematics::Vector4(1.0f, 0.45f, 0.15f, 45.0f);
    pointLight.DirectionAndCone = Mathematics::Vector4(0.0f, -1.0f, 0.0f, -1.0f);

    RenderGraph::RGResourcePool persistent(device.get());
    RenderGraph::RGTransientPool transient(device.get());
    RenderGraph::RGUploadRing ring(device.get(), 2, 1024 * 1024);
    RenderGraph::RGFrame frame(device.get(), &persistent, &transient, &ring);

    VolumetricFroxelLightingFeature feature;
    frame.BeginFrame(1u);
    VolumetricFroxelInputs in{};
    in.SceneColor = UploadRgba16fTexture(frame, *device, "FroxelScene", kSize, kSize, sceneColor);
    in.Depth = UploadR32fTexture(frame, *device, "FroxelDepth", kSize, kSize, depth);
    in.InvViewProj = Mathematics::Inverse(viewProj);
    in.CameraPos = Mathematics::Vector3(0.0f, 0.0f, 0.0f);
    in.CameraForward = Mathematics::Vector3(0.0f, 0.0f, 1.0f);
    in.Width = kSize;
    in.Height = kSize;
    in.Lights = std::span<const VolumetricFroxelLightGPU>(&pointLight, 1u);
    in.Settings.GridWidth = 32u;
    in.Settings.GridHeight = 32u;
    in.Settings.GridDepth = 32u;
    in.Settings.NearPlane = kNear;
    in.Settings.FarPlane = 60.0f;
    in.Settings.BaseDensity = 0.05f;
    in.Settings.HeightFalloff = 0.0f;
    in.Settings.AerialPerspectiveDensity = 0.0f;
    in.Settings.SunIntensity = 0.0f;

    const VolumetricFroxelOutputs out = feature.DeclarePasses(frame, *device, in);
    ASSERT_TRUE(feature.IsReady());
    ASSERT_TRUE(out.OutputColor.IsValid());

    auto ticket = RequestTextureReadbackRG(device.get(), frame, out.OutputColor, "FroxelReadback");
    ASSERT_NE(ticket, nullptr);

    frame.Execute();
    OnFrameSubmittedReadbacksRG(frame, frame.SubmissionToken());
    device->WaitForIdle();

    ViewReadbackResult rb{};
    ASSERT_TRUE(ticket->TryGet(rb));
    const auto pixels = UnpackRgba16fReadback(rb);
    ASSERT_NO_FATAL_FAILURE(ExpectAllFinite(pixels, "VolumetricFroxelLighting"));

    const glm::vec4 nearLight = pixels[16u * kSize + 4u];
    const glm::vec4 farFromLight = pixels[16u * kSize + 28u];
    EXPECT_LT(farFromLight.g, 0.72f) << "Beer-Lambert transmittance must attenuate distant surface";
    EXPECT_GT(nearLight.r, farFromLight.r + 0.05f) << "Point light must inject warm volumetric scatter near x < 0";

    feature.OnDeviceRebuilt(nullptr);
    device->Shutdown();
}

TEST(NextGenRenderPassesGpuTests, NextGenDebugOverlayVisualizesAllFiveModesWithoutCorruption)
{
    auto device = CreateVulkanDeviceFast();
    if (!device)
        GTEST_SKIP() << "No headless GPU device available";

    constexpr uint32_t kSize = 32u;
    std::vector<glm::vec4> sceneColor(size_t(kSize) * kSize, glm::vec4(0.25f, 0.25f, 0.25f, 1.0f));
    std::vector<glm::vec4> worldPos(size_t(kSize) * kSize);
    std::vector<float> reactive(size_t(kSize) * kSize, 0.0f);
    for (uint32_t y = 0; y < kSize; ++y)
    {
        for (uint32_t x = 0; x < kSize; ++x)
        {
            worldPos[size_t(y) * kSize + x] =
                glm::vec4(static_cast<float>(x) * 0.25f, 0.0f, static_cast<float>(y) * 0.25f, 5.0f);
            reactive[size_t(y) * kSize + x] = (x < kSize / 2u) ? 1.0f : 0.0f;
        }
    }

    std::vector<uint32_t> visBufData(size_t(kSize) * kSize * 2u, 0u);
    for (uint32_t y = 0; y < kSize; ++y)
    {
        for (uint32_t x = 0; x < kSize; ++x)
        {
            visBufData[size_t(y) * kSize + x] = 0x3F000000u;
            visBufData[size_t(kSize) * kSize + size_t(y) * kSize + x] = ((x / 8u + 1u) << 7u) | 1u;
        }
    }

    std::array<glm::vec4, 5> samplePixels{};
    const std::array<Passes::NextGenDebugView, 5> modes = {
        Passes::NextGenDebugView::VrsRate,
        Passes::NextGenDebugView::RestirConfidence,
        Passes::NextGenDebugView::GiCacheCells,
        Passes::NextGenDebugView::ReactiveMask,
        Passes::NextGenDebugView::ClusterLodId,
    };

    NextGenDebugOverlayFeature feature;
    for (size_t i = 0; i < modes.size(); ++i)
    {
        RenderGraph::RGResourcePool persistent(device.get());
        RenderGraph::RGTransientPool transient(device.get());
        RenderGraph::RGUploadRing ring(device.get(), 2, 1024 * 1024);
        RenderGraph::RGFrame frame(device.get(), &persistent, &transient, &ring);

        frame.BeginFrame(static_cast<uint64_t>(i + 1u));
        NextGenDebugOverlayInputs in{};
        in.SceneColor = UploadRgba16fTexture(frame, *device, "DbgScene", kSize, kSize, sceneColor);
        in.WorldPosDepth = UploadRgba32fTexture(frame, *device, "DbgPos", kSize, kSize, worldPos);
        in.ReactiveMask = UploadR32fTexture(frame, *device, "DbgReact", kSize, kSize, reactive);
        in.RestirDirect = in.SceneColor;
        in.Width = kSize;
        in.Height = kSize;
        in.Mode = modes[i];

        BufferDesc visDesc{};
        visDesc.size = visBufData.size() * sizeof(uint32_t);
        visDesc.usage = static_cast<uint32_t>(BufferUsage::Storage | BufferUsage::TransferDst);
        visDesc.memoryUsage = BufferMemoryUsage::DeviceLocal;
        in.ClusterLodVisBuffer = frame.CreateBuffer("DbgClodVis", visDesc);
        in.ClusterLodVisBufferBytes = visDesc.size;
        const auto visStg = frame.AllocUpload(visDesc.size, 16u);
        std::memcpy(visStg.Ptr, visBufData.data(), visDesc.size);
        frame.AddPass(
            "Upload.DbgVis", PassPhase::kDefault,
            [b = in.ClusterLodVisBuffer](RenderGraph::RGPassBuilder& p) { p.Write(b, RenderGraph::RGBufferWrite::CopyDst); },
            [visStg, b = in.ClusterLodVisBuffer, sz = visDesc.size](RenderGraph::RGContext& ctx) {
                ctx.Cmd->CopyBuffer(visStg.Buffer, ctx.GetBuffer(b), sz, visStg.Offset, 0u);
            });

        const auto outRg = feature.DeclarePass(frame, *device, in);
        ASSERT_TRUE(feature.IsReady());
        ASSERT_TRUE(outRg.IsValid());
        auto ticket = RequestTextureReadbackRG(device.get(), frame, outRg, "DbgReadback");
        ASSERT_NE(ticket, nullptr);

        frame.Execute();
        OnFrameSubmittedReadbacksRG(frame, frame.SubmissionToken());
        device->WaitForIdle();

        ViewReadbackResult rb{};
        ASSERT_TRUE(ticket->TryGet(rb));
        const auto pixels = UnpackRgba16fReadback(rb);
        ASSERT_NO_FATAL_FAILURE(ExpectAllFinite(pixels, "NextGenDebugOverlay"));

        if (modes[i] == Passes::NextGenDebugView::ReactiveMask)
        {
            const glm::vec4 left = pixels[16u * kSize + 4u];
            const glm::vec4 right = pixels[16u * kSize + 24u];
            EXPECT_GT(left.r, right.r + 0.50f) << "Reactive pixels must turn bright red in ReactiveMask overlay";
        }
        else if (modes[i] == Passes::NextGenDebugView::ClusterLodId)
        {
            const glm::vec4 clusterA = pixels[16u * kSize + 4u];
            const glm::vec4 clusterB = pixels[16u * kSize + 20u];
            const float diff = std::abs(clusterA.r - clusterB.r) + std::abs(clusterA.g - clusterB.g) +
                               std::abs(clusterA.b - clusterB.b);
            EXPECT_GT(diff, 0.02f) << "Different cluster IDs must map to distinct heatmap colors";
        }
        samplePixels[i] = pixels[16u * kSize + 10u];
        EXPECT_GT(samplePixels[i].r + samplePixels[i].g + samplePixels[i].b, 0.1f);
    }

    feature.OnDeviceRebuilt(nullptr);
    device->Shutdown();
}

TEST(NextGenRenderPassesGpuTests, NextGenDebugOverlaySupportsSplitWipeIsolationAndInstanceSaltedHash)
{
    auto device = CreateVulkanDeviceFast();
    if (!device)
        GTEST_SKIP() << "Headless Vulkan device unavailable";

    constexpr uint32_t kSize = 32u;
    const std::vector<glm::vec4> sceneColor(kSize * kSize, glm::vec4(0.10f, 0.20f, 0.30f, 1.0f));
    std::vector<uint32_t> visBufData(kSize * kSize * 2u, 0u);
    for (uint32_t y = 0u; y < kSize; ++y)
    {
        for (uint32_t x = 0u; x < kSize; ++x)
        {
            const uint32_t idx = y * kSize + x;
            visBufData[idx] = std::bit_cast<uint32_t>(0.5f);
            // Left half -> visible entry 0 (instance 0, cluster 0); right half -> entry 1 (instance 1, cluster 0).
            const uint32_t entryIdx = (x < kSize / 2u) ? 0u : 1u;
            visBufData[kSize * kSize + idx] = ((entryIdx + 1u) << 7u) | 1u;
        }
    }
    const std::array<glm::uvec4, 2> visibleEntries = {
        glm::uvec4(0u, 0u, 0u, 0u),
        glm::uvec4(1u, 0u, 0u, 0u),
    };

    NextGenDebugOverlayFeature feature;
    auto runOverlay = [&](float splitPos, uint32_t isolatedInst) -> std::vector<glm::vec4>
    {
        RenderGraph::RGResourcePool persistent(device.get());
        RenderGraph::RGTransientPool transient(device.get());
        RenderGraph::RGUploadRing ring(device.get(), 2, 1024 * 1024);
        RenderGraph::RGFrame frame(device.get(), &persistent, &transient, &ring);
        frame.BeginFrame(1u);

        NextGenDebugOverlayInputs in{};
        in.SceneColor = UploadRgba16fTexture(frame, *device, "SplitScene", kSize, kSize, sceneColor);
        in.Width = kSize;
        in.Height = kSize;
        in.Mode = Passes::NextGenDebugView::ClusterLodId;
        in.SplitPosition = splitPos;
        in.IsolatedInstance = isolatedInst;

        BufferDesc visDesc{};
        visDesc.size = visBufData.size() * sizeof(uint32_t);
        visDesc.usage = static_cast<uint32_t>(BufferUsage::Storage | BufferUsage::TransferDst);
        visDesc.memoryUsage = BufferMemoryUsage::DeviceLocal;
        in.ClusterLodVisBuffer = frame.CreateBuffer("SplitVis", visDesc);
        in.ClusterLodVisBufferBytes = visDesc.size;

        BufferDesc listDesc{};
        listDesc.size = sizeof(visibleEntries);
        listDesc.usage = static_cast<uint32_t>(BufferUsage::Storage | BufferUsage::TransferDst);
        listDesc.memoryUsage = BufferMemoryUsage::DeviceLocal;
        in.ClusterLodVisibleBuffer = frame.CreateBuffer("SplitVisible", listDesc);
        in.ClusterLodVisibleBufferBytes = listDesc.size;

        const auto visStg = frame.AllocUpload(visDesc.size, 16u);
        const auto listStg = frame.AllocUpload(listDesc.size, 16u);
        std::memcpy(visStg.Ptr, visBufData.data(), visDesc.size);
        std::memcpy(listStg.Ptr, visibleEntries.data(), listDesc.size);
        frame.AddPass(
            "Upload.SplitVis", PassPhase::kDefault,
            [b0 = in.ClusterLodVisBuffer, b1 = in.ClusterLodVisibleBuffer](RenderGraph::RGPassBuilder& p)
            {
                p.Write(b0, RenderGraph::RGBufferWrite::CopyDst);
                p.Write(b1, RenderGraph::RGBufferWrite::CopyDst);
            },
            [visStg, listStg, b0 = in.ClusterLodVisBuffer, b1 = in.ClusterLodVisibleBuffer, sz0 = visDesc.size,
             sz1 = listDesc.size](RenderGraph::RGContext& ctx)
            {
                ctx.Cmd->CopyBuffer(visStg.Buffer, ctx.GetBuffer(b0), sz0, visStg.Offset, 0u);
                ctx.Cmd->CopyBuffer(listStg.Buffer, ctx.GetBuffer(b1), sz1, listStg.Offset, 0u);
            });

        const auto outRg = feature.DeclarePass(frame, *device, in);
        EXPECT_TRUE(feature.IsReady());
        auto ticket = RequestTextureReadbackRG(device.get(), frame, outRg, "SplitRb");
        frame.Execute();
        OnFrameSubmittedReadbacksRG(frame, frame.SubmissionToken());
        device->WaitForIdle();
        ViewReadbackResult rb{};
        EXPECT_TRUE(ticket->TryGet(rb));
        return UnpackRgba16fReadback(rb);
    };

    // 1. Instance-salted hash distinguishes two instances sharing clusterIndex=0.
    const auto full = runOverlay(1.0f, 0xFFFFFFFFu);
    ASSERT_EQ(full.size(), kSize * kSize);
    const glm::vec4 inst0 = full[16u * kSize + 4u];
    const glm::vec4 inst1 = full[16u * kSize + 24u];
    const float instDiff = std::abs(inst0.r - inst1.r) + std::abs(inst0.g - inst1.g) + std::abs(inst0.b - inst1.b);
    EXPECT_GT(instDiff, 0.02f) << "Neighboring instances with identical clusterIndex must get distinct colors";

    // 2. Split wipe at 0.5 tints the left side and preserves scene color on the right side.
    const auto split = runOverlay(0.5f, 0xFFFFFFFFu);
    const glm::vec4 left = split[16u * kSize + 4u];
    const glm::vec4 right = split[16u * kSize + 28u];
    EXPECT_GT(std::abs(left.r - 0.10f) + std::abs(left.g - 0.20f) + std::abs(left.b - 0.30f), 0.02f);
    EXPECT_NEAR(right.r, 0.10f, 0.01f);
    EXPECT_NEAR(right.g, 0.20f, 0.01f);
    EXPECT_NEAR(right.b, 0.30f, 0.01f);

    // 3. Single-instance isolation keeps instance 0 unshaded while tinting instance 1.
    const auto iso = runOverlay(1.0f, 1u);
    const glm::vec4 iso0 = iso[16u * kSize + 4u];
    const glm::vec4 iso1 = iso[16u * kSize + 24u];
    EXPECT_NEAR(iso0.r, 0.10f, 0.01f);
    EXPECT_NEAR(iso0.g, 0.20f, 0.01f);
    EXPECT_NEAR(iso0.b, 0.30f, 0.01f);
    EXPECT_GT(std::abs(iso1.r - 0.10f) + std::abs(iso1.g - 0.20f) + std::abs(iso1.b - 0.30f), 0.02f);

    feature.OnDeviceRebuilt(nullptr);
    device->Shutdown();
}

TEST(NextGenRenderPassesGpuTests, GiCellHashingAndDebugOverlayStayStableOnAxisAlignedBoundaryPlane)
{
    using GameEngine::Engine::Renderer::ComputeRadianceCellKey;
    using GameEngine::Engine::Renderer::RadianceCellKey;

    const glm::vec3 camPos(0.0f, 2.5f, -5.5f);
    {
        const RadianceCellKey kYPos = ComputeRadianceCellKey(glm::vec3(0.25f, 1e-4f, 0.25f), glm::vec3(0.0f, 1.0f, 0.0f), camPos, 0.25f);
        const RadianceCellKey kYNeg = ComputeRadianceCellKey(glm::vec3(0.25f, -1e-4f, 0.25f), glm::vec3(0.0f, 1.0f, 0.0f), camPos, 0.25f);
        EXPECT_EQ(kYPos.CellCoord, kYNeg.CellCoord);
        EXPECT_EQ(kYPos.LoBits, kYNeg.LoBits);
        EXPECT_EQ(kYPos.HiBits, kYNeg.HiBits);

        const RadianceCellKey kXPos = ComputeRadianceCellKey(glm::vec3(1e-4f, 0.25f, 0.25f), glm::vec3(1.0f, 0.0f, 0.0f), camPos, 0.25f);
        const RadianceCellKey kXNeg = ComputeRadianceCellKey(glm::vec3(-1e-4f, 0.25f, 0.25f), glm::vec3(1.0f, 0.0f, 0.0f), camPos, 0.25f);
        EXPECT_EQ(kXPos.CellCoord, kXNeg.CellCoord);
        EXPECT_EQ(kXPos.LoBits, kXNeg.LoBits);

        const RadianceCellKey kZPos = ComputeRadianceCellKey(glm::vec3(0.25f, 0.25f, 1e-4f), glm::vec3(0.0f, 0.0f, 1.0f), camPos, 0.25f);
        const RadianceCellKey kZNeg = ComputeRadianceCellKey(glm::vec3(0.25f, 0.25f, -1e-4f), glm::vec3(0.0f, 0.0f, 1.0f), camPos, 0.25f);
        EXPECT_EQ(kZPos.CellCoord, kZNeg.CellCoord);
        EXPECT_EQ(kZPos.LoBits, kZNeg.LoBits);
        EXPECT_EQ(kZPos.HiBits, kZNeg.HiBits);

        const RadianceCellKey kFarYPos = ComputeRadianceCellKey(glm::vec3(0.25f, 64.0f + 1e-4f, 0.25f), glm::vec3(0.0f, 1.0f, 0.0f), camPos, 0.25f);
        const RadianceCellKey kFarYNeg = ComputeRadianceCellKey(glm::vec3(0.25f, 64.0f - 1e-4f, 0.25f), glm::vec3(0.0f, 1.0f, 0.0f), camPos, 0.25f);
        EXPECT_EQ(kFarYPos.CellCoord, kFarYNeg.CellCoord);
        EXPECT_EQ(kFarYPos.LoBits, kFarYNeg.LoBits);
        EXPECT_EQ(kFarYPos.HiBits, kFarYNeg.HiBits);
    }

    auto device = CreateVulkanDeviceFast();
    if (!device)
        GTEST_SKIP() << "No headless GPU device available";

    constexpr uint32_t kSize = 16u;
    std::vector<glm::vec4> sceneColor(size_t(kSize) * kSize, glm::vec4(0.50f, 0.50f, 0.50f, 1.0f));
    std::vector<glm::vec4> worldPos(size_t(kSize) * kSize);
    std::vector<glm::vec4> normalRough(size_t(kSize) * kSize, glm::vec4(0.0f, 1.0f, 0.0f, 0.5f));
    for (uint32_t y = 0u; y < kSize; ++y)
    {
        for (uint32_t x = 0u; x < kSize; ++x)
        {
            const float jitterY = ((x + y) & 1u) ? -2e-4f : 2e-4f;
            worldPos[size_t(y) * kSize + x] = glm::vec4(0.25f, jitterY, 0.25f, 5.0f);
        }
    }

    const Mathematics::Matrix4x4 view = Mathematics::MakeLookAtLH(
        Mathematics::Vector3(0.25f, 2.5f, -5.25f),
        Mathematics::Vector3(0.25f, 0.0f, 0.25f),
        Mathematics::Vector3(0.0f, 1.0f, 0.0f));
    const Mathematics::Matrix4x4 proj = Mathematics::MakePerspectiveLH_ZO_ReverseZ(1.04719755f, 1.0f, 0.1f, 100.0f);
    const Mathematics::Matrix4x4 invViewProj = Mathematics::Inverse(proj * view);
    const glm::mat4 invVpGlm = invViewProj.GetGLM();
    std::vector<float> depthBuf(size_t(kSize) * kSize, 0.0f);
    for (uint32_t y = 0u; y < kSize; ++y)
    {
        for (uint32_t x = 0u; x < kSize; ++x)
        {
            const float targetY = ((x + y) & 1u) ? -1e-4f : 1e-4f;
            const float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(kSize);
            const float v = (static_cast<float>(y) + 0.5f) / static_cast<float>(kSize);
            const float ndcX = u * 2.0f - 1.0f;
            const float ndcY = (1.0f - v) * 2.0f - 1.0f;
            const glm::vec4 base = invVpGlm * glm::vec4(ndcX, ndcY, 0.0f, 1.0f);
            const glm::vec4 col2 = invVpGlm * glm::vec4(0.0f, 0.0f, 1.0f, 0.0f);
            const float denom = col2.y - targetY * col2.w;
            depthBuf[size_t(y) * kSize + x] =
                (std::abs(denom) > 1e-6f) ? std::clamp((targetY * base.w - base.y) / denom, 0.005f, 0.995f) : 0.05f;
        }
    }

    NextGenDebugOverlayFeature feature;
    RenderGraph::RGResourcePool persistent(device.get());
    RenderGraph::RGTransientPool transient(device.get());
    RenderGraph::RGUploadRing ring(device.get(), 2, 1024 * 1024);
    RenderGraph::RGFrame frame(device.get(), &persistent, &transient, &ring);

    // 1. Legacy WorldPosDepth fallback path
    frame.BeginFrame(1u);
    NextGenDebugOverlayInputs inFallback{};
    inFallback.SceneColor = UploadRgba16fTexture(frame, *device, "GiPlaneSceneFallback", kSize, kSize, sceneColor);
    inFallback.WorldPosDepth = UploadRgba16fTexture(frame, *device, "GiPlanePos", kSize, kSize, worldPos);
    inFallback.WorldNormalRoughness = UploadRgba16fTexture(frame, *device, "GiPlaneNormFallback", kSize, kSize, normalRough);
    inFallback.Width = kSize;
    inFallback.Height = kSize;
    inFallback.Mode = Passes::NextGenDebugView::GiCacheCells;

    const auto outFallbackRg = feature.DeclarePass(frame, *device, inFallback);
    ASSERT_TRUE(feature.IsReady());
    ASSERT_TRUE(outFallbackRg.IsValid());
    auto ticketFallback = RequestTextureReadbackRG(device.get(), frame, outFallbackRg, "GiPlaneFallbackReadback");
    ASSERT_NE(ticketFallback, nullptr);
    frame.Execute();
    OnFrameSubmittedReadbacksRG(frame, frame.SubmissionToken());
    device->WaitForIdle();

    ViewReadbackResult rbFallback{};
    ASSERT_TRUE(ticketFallback->TryGet(rbFallback));
    const auto fallbackPixels = UnpackRgba16fReadback(rbFallback);
    ASSERT_NO_FATAL_FAILURE(ExpectAllFinite(fallbackPixels, "GiCellBoundaryPlaneFallback"));
    {
        const glm::vec4 pxEven = fallbackPixels[8u * kSize + 7u];
        const glm::vec4 pxOdd = fallbackPixels[8u * kSize + 8u];
        EXPECT_NEAR(pxEven.r, pxOdd.r, 1e-3f) << "Fallback boundary jitter across y=0 must not flip GI cell color";
        EXPECT_NEAR(pxEven.g, pxOdd.g, 1e-3f) << "Fallback boundary jitter across y=0 must not flip GI cell color";
        EXPECT_NEAR(pxEven.b, pxOdd.b, 1e-3f) << "Fallback boundary jitter across y=0 must not flip GI cell color";
        EXPECT_GT(pxEven.r + pxEven.g + pxEven.b, 0.85f)
            << "Cell interior on y=0 plane must not be darkened by normal-axis border check";
    }

    // 2. Live R32_FLOAT Depth reconstruction path (no WorldPosDepth input)
    frame.BeginFrame(2u);
    NextGenDebugOverlayInputs inDepth{};
    inDepth.SceneColor = UploadRgba16fTexture(frame, *device, "GiPlaneSceneDepth", kSize, kSize, sceneColor);
    inDepth.Depth = UploadR32fTexture(frame, *device, "GiPlaneDepth", kSize, kSize, depthBuf);
    inDepth.WorldNormalRoughness = UploadRgba16fTexture(frame, *device, "GiPlaneNormDepth", kSize, kSize, normalRough);
    inDepth.InvViewProj = invViewProj;
    inDepth.CameraPosRel = Mathematics::Vector3(0.25f, 2.5f, -5.25f);
    inDepth.Width = kSize;
    inDepth.Height = kSize;
    inDepth.Mode = Passes::NextGenDebugView::GiCacheCells;

    const auto outDepthRg = feature.DeclarePass(frame, *device, inDepth);
    ASSERT_TRUE(outDepthRg.IsValid());
    auto ticketDepth = RequestTextureReadbackRG(device.get(), frame, outDepthRg, "GiPlaneDepthReadback");
    ASSERT_NE(ticketDepth, nullptr);
    frame.Execute();
    OnFrameSubmittedReadbacksRG(frame, frame.SubmissionToken());
    device->WaitForIdle();

    ViewReadbackResult rbDepth{};
    ASSERT_TRUE(ticketDepth->TryGet(rbDepth));
    const auto depthPixels = UnpackRgba16fReadback(rbDepth);
    ASSERT_NO_FATAL_FAILURE(ExpectAllFinite(depthPixels, "GiCellBoundaryPlaneDepth"));
    {
        const glm::vec4 pxEven = depthPixels[8u * kSize + 7u];
        const glm::vec4 pxOdd = depthPixels[8u * kSize + 8u];
        EXPECT_NEAR(pxEven.r, pxOdd.r, 1e-3f) << "R32_FLOAT depth reconstruction jitter across y=0 must not flip GI cell color";
        EXPECT_NEAR(pxEven.g, pxOdd.g, 1e-3f) << "R32_FLOAT depth reconstruction jitter across y=0 must not flip GI cell color";
        EXPECT_NEAR(pxEven.b, pxOdd.b, 1e-3f) << "R32_FLOAT depth reconstruction jitter across y=0 must not flip GI cell color";
        EXPECT_GT(pxEven.r + pxEven.g + pxEven.b, 0.85f)
            << "Depth-reconstructed cell interior on y=0 plane must not be darkened by normal-axis border check";
    }

    feature.OnDeviceRebuilt(nullptr);
    device->Shutdown();
}

TEST(NextGenRenderPassesGpuTests, DepthOnlyReconstructionMatchesWorldPosPathForWrcAndComposite)
{
    auto device = CreateVulkanDeviceFast();
    if (!device)
        GTEST_SKIP() << "No headless GPU device available";

    constexpr uint32_t kSize = 32u;
    const Mathematics::Matrix4x4 view = Mathematics::MakeLookAtLH(
        Mathematics::Vector3(0.0f, 1.5f, -4.0f),
        Mathematics::Vector3(0.0f, 0.0f, 0.0f),
        Mathematics::Vector3(0.0f, 1.0f, 0.0f));
    const Mathematics::Matrix4x4 proj = Mathematics::MakePerspectiveLH_ZO_ReverseZ(1.04719755f, 1.0f, 0.1f, 100.0f);
    const Mathematics::Matrix4x4 viewProj = proj * view;
    const Mathematics::Matrix4x4 invViewProj = Mathematics::Inverse(viewProj);

    std::vector<float> depth(size_t(kSize) * kSize, 0.0f);
    const glm::vec4 skyColor(0.11f, 0.22f, 0.33f, 1.0f);
    const glm::vec4 geomColor(0.40f, 0.40f, 0.40f, 1.0f);
    std::vector<glm::vec4> sceneColor(size_t(kSize) * kSize, skyColor);
    std::vector<glm::vec4> directLight(size_t(kSize) * kSize, glm::vec4(0.0f));
    for (uint32_t y = 8u; y < kSize; ++y)
    {
        for (uint32_t x = 0u; x < kSize; ++x)
        {
            depth[size_t(y) * kSize + x] = 0.04f;
            sceneColor[size_t(y) * kSize + x] = geomColor;
            directLight[size_t(y) * kSize + x] = glm::vec4(1.6f, 1.2f, 0.8f, 1.0f);
        }
    }

    RenderGraph::RGResourcePool persistent(device.get());
    RenderGraph::RGTransientPool transient(device.get());
    RenderGraph::RGUploadRing ring(device.get(), 2, 2 * 1024 * 1024);
    RenderGraph::RGFrame frame(device.get(), &persistent, &transient, &ring);

    WorldPosReconstructFeature reconstructFeature;
    WorldRadianceCacheFeature wrcFeature;

    frame.BeginFrame(1u);
    const auto depthRg = UploadR32fTexture(frame, *device, "WrcDepthOnly", kSize, kSize, depth);
    const auto sceneRg = UploadRgba16fTexture(frame, *device, "WrcSceneOnly", kSize, kSize, sceneColor);
    const auto directRg = UploadRgba16fTexture(frame, *device, "WrcDirectOnly", kSize, kSize, directLight);

    WorldPosReconstructInputs reconIn{};
    reconIn.Depth = depthRg;
    reconIn.SceneColor = sceneRg;
    reconIn.InvViewProj = invViewProj;
    reconIn.InvView = Mathematics::Inverse(view);
    reconIn.CameraPosRel = Mathematics::Vector3(0.0f, 1.5f, -4.0f);
    reconIn.Width = kSize;
    reconIn.Height = kSize;
    reconIn.WriteWorldPosDepth = false;

    const WorldPosReconstructOutputs reconOut = reconstructFeature.DeclareReconstructPasses(frame, *device, reconIn);
    ASSERT_TRUE(reconstructFeature.IsReady());
    EXPECT_FALSE(reconOut.WorldPosDepth.IsValid())
        << "WriteWorldPosDepth = false must skip publishing full-res View.WorldPosDepth";
    ASSERT_TRUE(reconOut.WorldNormalRoughness.IsValid());
    ASSERT_TRUE(reconOut.AlbedoMetallic.IsValid());

    WorldRadianceCacheSettings wrcSettings{};
    wrcSettings.Enabled = true;
    wrcSettings.MaxHashCells = 4096u;
    wrcSettings.BaseCellSize = 0.5f;
    wrcSettings.TileSize = 8u;
    wrcSettings.RaysPerProbe = 32u;
    wrcSettings.MaxTraceDistance = 4.0f;
    wrcSettings.SkyRadiance = glm::vec3(0.15f, 0.25f, 0.40f);
    wrcSettings.CameraPos = glm::vec3(0.0f, 1.5f, -4.0f);
    wrcSettings.ViewProj = viewProj.GetGLM();
    wrcSettings.InvViewProj = invViewProj.GetGLM();
    wrcSettings.EnableScreenSpaceTrace = true;
    wrcSettings.ResetCache = true;
    wrcSettings.FrameIndex = 1u;

    WorldRadianceCacheInputs wrcIn{};
    wrcIn.Depth = depthRg;
    wrcIn.WorldNormal = reconOut.WorldNormalRoughness;
    wrcIn.AlbedoMetallic = reconOut.AlbedoMetallic;
    wrcIn.DirectLight = directRg;
    wrcIn.SceneColor = sceneRg;
    wrcIn.Width = kSize;
    wrcIn.Height = kSize;

    const WorldRadianceCacheOutputs wrcOut = wrcFeature.DeclarePasses(frame, *device, wrcIn, wrcSettings);
    ASSERT_TRUE(wrcFeature.IsReady());
    ASSERT_TRUE(wrcOut.IndirectLight.IsValid());

    const auto compRg = reconstructFeature.DeclareCompositePass(
        frame, *device, sceneRg, wrcOut.IndirectLight, depthRg, kSize, kSize, 1.0f, 1.0f, {}, true);
    ASSERT_TRUE(compRg.IsValid());

    auto ticketWrc = RequestTextureReadbackRG(device.get(), frame, wrcOut.IndirectLight, "WrcDepthIndirectReadback");
    auto ticketComp = RequestTextureReadbackRG(device.get(), frame, compRg, "WrcDepthCompositeReadback");
    ASSERT_NE(ticketWrc, nullptr);
    ASSERT_NE(ticketComp, nullptr);

    frame.Execute();
    OnFrameSubmittedReadbacksRG(frame, frame.SubmissionToken());
    device->WaitForIdle();

    ViewReadbackResult rbWrc{}, rbComp{};
    ASSERT_TRUE(ticketWrc->TryGet(rbWrc));
    ASSERT_TRUE(ticketComp->TryGet(rbComp));
    const auto wrcPixels = UnpackRgba16fReadback(rbWrc);
    const auto compPixels = UnpackRgba16fReadback(rbComp);
    ASSERT_NO_FATAL_FAILURE(ExpectAllFinite(wrcPixels, "WrcDepthOnlyIndirect"));
    ASSERT_NO_FATAL_FAILURE(ExpectAllFinite(compPixels, "WrcDepthOnlyComposite"));

    const glm::vec4 skyPixel = compPixels[2u * kSize + 16u];
    EXPECT_NEAR(skyPixel.r, skyColor.r, 1e-3f) << "Depth-masked composite must keep sky unmodified";
    EXPECT_NEAR(skyPixel.g, skyColor.g, 1e-3f);
    EXPECT_NEAR(skyPixel.b, skyColor.b, 1e-3f);

    const glm::vec4 geomIndirect = wrcPixels[20u * kSize + 16u];
    EXPECT_GT(std::max({geomIndirect.r, geomIndirect.g, geomIndirect.b}), 0.01f)
        << "Depth-reconstructed WRC must produce positive finite indirect irradiance";

    wrcFeature.OnDeviceRebuilt(nullptr);
    reconstructFeature.OnDeviceRebuilt(nullptr);
    device->Shutdown();
}

TEST(NextGenRenderPassesGpuTests, VolumetricFroxelOutputSupportsDownstreamColorTargetAttachment)
{
    auto device = CreateVulkanDeviceFast();
    if (!device)
        GTEST_SKIP() << "No headless GPU device available";

    constexpr uint32_t kSize = 32u;
    const Mathematics::Matrix4x4 view = Mathematics::MakeLookAtLH(
        Mathematics::Vector3(0.0f, 0.0f, 0.0f),
        Mathematics::Vector3(0.0f, 0.0f, 1.0f),
        Mathematics::Vector3(0.0f, 1.0f, 0.0f));
    const Mathematics::Matrix4x4 proj = Mathematics::MakePerspectiveLH_ZO_ReverseZ(1.04719755f, 1.0f, 0.1f, 100.0f);
    std::vector<glm::vec4> sceneColor(size_t(kSize) * kSize, glm::vec4(0.5f, 0.5f, 0.5f, 1.0f));
    std::vector<float> depth(size_t(kSize) * kSize, 0.05f);

    RenderGraph::RGResourcePool persistent(device.get());
    RenderGraph::RGTransientPool transient(device.get());
    RenderGraph::RGUploadRing ring(device.get(), 2, 1024 * 1024);
    RenderGraph::RGFrame frame(device.get(), &persistent, &transient, &ring);

    VolumetricFroxelLightingFeature froxelFeature;
    WorldPosReconstructFeature compositeFeature;

    frame.BeginFrame(1u);
    const auto sceneRg = UploadRgba16fTexture(frame, *device, "FroxelRtScene", kSize, kSize, sceneColor);
    const auto depthRg = UploadR32fTexture(frame, *device, "FroxelRtDepth", kSize, kSize, depth);

    VolumetricFroxelInputs in{};
    in.SceneColor = sceneRg;
    in.Depth = depthRg;
    in.InvViewProj = Mathematics::Inverse(proj * view);
    in.Width = kSize;
    in.Height = kSize;
    const VolumetricFroxelOutputs out = froxelFeature.DeclarePasses(frame, *device, in);
    ASSERT_TRUE(froxelFeature.IsReady());
    ASSERT_TRUE(out.OutputColor.IsValid());

    const auto& outDesc = frame.Graph().ResourceDesc(out.OutputColor.Id);
    EXPECT_NE(outDesc.Usage & static_cast<uint32_t>(TextureUsage::RenderTarget), 0u)
        << "NextGen.FroxelOutput must declare TextureUsage::RenderTarget so downstream SunGlare/LensFlare passes can attach it";

    const auto compRg = compositeFeature.DeclareCompositePass(
        frame, *device, sceneRg, out.OutputColor, depthRg, kSize, kSize, 1.0f, 1.0f, {}, true);
    ASSERT_TRUE(compRg.IsValid());
    const auto& compDesc = frame.Graph().ResourceDesc(compRg.Id);
    EXPECT_NE(compDesc.Usage & static_cast<uint32_t>(TextureUsage::RenderTarget), 0u)
        << "NextGen.LightingComposite must declare TextureUsage::RenderTarget";

    bool colorPassRecorded = false;
    const auto downstreamPass = frame.AddPass(
        "Test.SunGlareColorTarget", PassPhase::kPostProcess,
        [&](RenderGraph::RGPassBuilder& b)
        {
            RenderGraph::RGAttachmentOps ops{};
            ops.Load = RenderGraph::RGLoadOp::Load;
            ops.Store = RenderGraph::RGStoreOp::Store;
            b.AttachColor(0, out.OutputColor, ops);
        },
        [&colorPassRecorded](RenderGraph::RGContext&) { colorPassRecorded = true; });
    EXPECT_TRUE(downstreamPass.IsValid());
    frame.MarkOutput(out.OutputColor);
    frame.Execute();
    device->WaitForIdle();
    EXPECT_TRUE(colorPassRecorded)
        << "Downstream ColorTarget pass attaching NextGen.FroxelOutput must compile and execute cleanly";

    compositeFeature.OnDeviceRebuilt(nullptr);
    froxelFeature.OnDeviceRebuilt(nullptr);
    device->Shutdown();
}

TEST(NextGenRenderPassesGpuTests, ResolveViewVrsTargetsDoesNotAttachShrinkingMetalRateMapToScreenSpaceWorldPass)
{
    DeviceDesc desc{};
#ifdef PLATFORM_MACOS
    desc.preferredAPI = GraphicsAPI::Metal;
#else
    desc.preferredAPI = GraphicsAPI::Vulkan;
#endif
    auto device = DeviceFactory::CreateDevice(desc);
    if (!device || !device->Initialize(desc))
        GTEST_SKIP() << "No headless GPU device available";

    const auto prevVrsMode = Passes::GetVrsMode();
    struct RestoreVrs
    {
        Passes::VrsMode Prev;
        ~RestoreVrs() { Passes::SetVrsMode(Prev); }
    } restoreVrs{prevVrsMode};

    auto rs = std::make_unique<RenderServices>();
    ASSERT_TRUE(rs->Initialize(device.get()));
    const CameraId camId = rs->Views().AllocateCamera("VrsWorldCam");
    const ViewId viewId = rs->Views().AllocateView("VrsWorldView", camId);
    const Rendering::ViewDesc* foundView = nullptr;
    for (const auto& v : rs->Views().GetViews())
    {
        if (v.id == viewId)
        {
            foundView = &v;
            break;
        }
    }
    ASSERT_NE(foundView, nullptr);

    RenderGraph::RGResourcePool persistent(device.get());
    RenderGraph::RGTransientPool transient(device.get());
    RenderGraph::RGUploadRing ring(device.get(), 2, 1024 * 1024);
    RenderGraph::RGFrame frame(device.get(), &persistent, &transient, &ring);
    frame.BeginFrame(1u);

    for (const auto mode : {Passes::VrsMode::Adaptive, Passes::VrsMode::Foveated})
    {
        Passes::SetVrsMode(mode);
        Pipeline::ViewDeclare d(frame, *foundView, *rs, "World");
        d.RenderWidth = 1531u;
        d.RenderHeight = 997u;

        RenderGraph::RGTexture rateImg{};
        uint32_t tileW = 0u;
        uint32_t tileH = 0u;
        const IRasterizationRateMap* rateMap = nullptr;
        Pipeline::Nodes::ResolveViewVrsTargets(d, rateImg, tileW, tileH, rateMap);

        if (rateMap != nullptr)
        {
            EXPECT_EQ(rateMap->PhysicalWidth(), d.RenderWidth)
                << "Screen-space World pass must not receive a shrinking physical rate map without a dedicated VRR resolve";
            EXPECT_EQ(rateMap->PhysicalHeight(), d.RenderHeight);
        }
    }

    rs.reset();
    device->Shutdown();
}

TEST(NextGenRenderPassesGpuTests, MetalVrrUnwarpRestoresFullViewportDimensionsAndEdgeCoverage)
{
    DeviceDesc desc{};
#ifdef PLATFORM_MACOS
    desc.preferredAPI = GraphicsAPI::Metal;
#else
    desc.preferredAPI = GraphicsAPI::Vulkan;
#endif
    auto device = DeviceFactory::CreateDevice(desc);
    if (!device || !device->Initialize(desc))
        GTEST_SKIP() << "No headless GPU device available";
    if (!device->GetCapabilities().supportsRasterizationRateMap)
    {
        device->Shutdown();
        GTEST_SKIP() << "Hardware RasterizationRateMap unavailable on this device";
    }

    constexpr uint32_t kScreenW = 256u;
    constexpr uint32_t kScreenH = 192u;
    VariableRateShadingFeature vrsFeature;
    VariableRateShadingSettings settings{};
    settings.Enabled = true;
    settings.FoveationRadius = 0.45f;
    settings.FoveationPeripheryRate = 0.5f;
    const IRasterizationRateMap* rateMap = vrsFeature.AcquireFoveatedRateMap(*device, kScreenW, kScreenH, settings);
    ASSERT_NE(rateMap, nullptr);
    ASSERT_LT(rateMap->PhysicalWidth(), kScreenW);
    ASSERT_LT(rateMap->PhysicalHeight(), kScreenH);
    ASSERT_TRUE(vrsFeature.EnsureUnwarpReady(*device)) << "vrr_unwarp.shaderpkg failed to load";

    const uint32_t physW = rateMap->PhysicalWidth();
    const uint32_t physH = rateMap->PhysicalHeight();
    std::vector<glm::vec4> physColor(size_t(physW) * physH, glm::vec4(0.0f, 0.0f, 0.0f, 0.0f));
    std::vector<float> physDepth(size_t(physW) * physH, 0.0f);
    for (uint32_t y = physH / 3u; y < physH; ++y)
    {
        for (uint32_t x = 0u; x < physW; ++x)
        {
            physColor[size_t(y) * physW + x] = glm::vec4(0.90f, 0.40f, 0.10f, 1.0f);
            physDepth[size_t(y) * physW + x] = 0.50f;
        }
    }
    const std::vector<glm::vec4> backdrop(size_t(kScreenW) * kScreenH, glm::vec4(0.05f, 0.20f, 0.60f, 1.0f));

    RenderGraph::RGResourcePool persistent(device.get());
    RenderGraph::RGTransientPool transient(device.get());
    RenderGraph::RGUploadRing ring(device.get(), 2, 2 * 1024 * 1024);
    RenderGraph::RGFrame frame(device.get(), &persistent, &transient, &ring);

    frame.BeginFrame(1u);
    const auto vrrColorRg = UploadRgba16fTexture(frame, *device, "VrrPhysColor", physW, physH, physColor);
    const auto vrrDepthRg = UploadR32fTexture(frame, *device, "VrrPhysDepth", physW, physH, physDepth);
    const auto backdropRg = UploadRgba16fTexture(frame, *device, "VrrBackdrop", kScreenW, kScreenH, backdrop);

    const auto outRg = vrsFeature.DeclareUnwarpPass(frame, *device, *rateMap, vrrColorRg, vrrDepthRg, backdropRg);
    ASSERT_TRUE(outRg.IsValid());
    const auto& outDesc = frame.Graph().ResourceDesc(outRg.Id);
    EXPECT_EQ(outDesc.Width, kScreenW);
    EXPECT_EQ(outDesc.Height, kScreenH);
    EXPECT_NE(outDesc.Usage & static_cast<uint32_t>(TextureUsage::RenderTarget), 0u);

    auto ticket = RequestTextureReadbackRG(device.get(), frame, outRg, "VrrUnwarpReadback");
    ASSERT_NE(ticket, nullptr);

    frame.Execute();
    OnFrameSubmittedReadbacksRG(frame, frame.SubmissionToken());
    device->WaitForIdle();

    ViewReadbackResult rb{};
    ASSERT_TRUE(ticket->TryGet(rb));
    const auto pixels = UnpackRgba16fReadback(rb);
    ASSERT_NO_FATAL_FAILURE(ExpectAllFinite(pixels, "VrrUnwarp"));

    // Outer bottom-right 5% corner must resolve unwarped world orange cleanly instead of being black.
    const glm::vec4 cornerWorld = pixels[size_t(kScreenH - 4u) * kScreenW + (kScreenW - 4u)];
    EXPECT_GT(cornerWorld.r, 0.80f);
    EXPECT_LT(cornerWorld.b, 0.20f);

    // Top-right uncovered sky pixel (depth == 0) must preserve backdrop sky blue.
    const glm::vec4 topSky = pixels[size_t(2u) * kScreenW + (kScreenW - 4u)];
    EXPECT_GT(topSky.b, 0.50f);
    EXPECT_LT(topSky.r, 0.15f);

    vrsFeature.OnDeviceRebuilt(nullptr);
    device->Shutdown();
}

TEST(NextGenRenderPassesGpuTests, LightBvhReducesManyLightVarianceAndEvaluatesAreaSpecular)
{
    using Pipeline::Nodes::LightUploadNode;
    constexpr uint32_t kLightCount = 256u;
    std::vector<LightUploadNode::GPULightPacked> lights(kLightCount);

    // Light 0: nearby bright one-sided rectangular area light above center
    {
        auto& hero = lights[0u];
        hero.type = 4u;
        hero.areaShape = 0u;
        hero.castsLight = 1u;
        hero.position[0] = 0.0f;
        hero.position[1] = 2.0f;
        hero.position[2] = 0.0f;
        hero.directionWS[0] = 0.0f;
        hero.directionWS[1] = -1.0f;
        hero.directionWS[2] = 0.0f;
        hero.areaRightWS[0] = 1.0f;
        hero.areaRightWS[1] = 0.0f;
        hero.areaRightWS[2] = 0.0f;
        hero.areaWidth = 1.5f;
        hero.areaHeight = 1.0f;
        hero.range = 25.0f;
        hero.intensity = 30.0f;
        hero.color[0] = 1.0f;
        hero.color[1] = 0.75f;
        hero.color[2] = 0.45f;
    }
    // Lights 1..255: dim distant clutter far away
    for (uint32_t i = 1u; i < kLightCount; ++i)
    {
        auto& d = lights[i];
        d.type = 1u;
        d.castsLight = 1u;
        const float angle = static_cast<float>(i) * 0.6180339887f * 6.2831853f;
        d.position[0] = std::cos(angle) * 28.0f;
        d.position[1] = 2.5f + static_cast<float>(i % 5u);
        d.position[2] = std::sin(angle) * 28.0f;
        d.range = 35.0f;
        d.intensity = 0.02f;
        d.color[0] = 0.8f;
        d.color[1] = 0.85f;
        d.color[2] = 1.0f;
    }

    std::vector<RestirLightBvhNodeGPU> bvhNodes;
    uint32_t activeCount = 0u;
    BuildRestirLightBvh(lights, bvhNodes, &activeCount);
    EXPECT_EQ(activeCount, kLightCount);
    EXPECT_FALSE(bvhNodes.empty());

    uint32_t rng = 0x12345678u;
    uint32_t heroPicks = 0u;
    for (uint32_t s = 0u; s < 256u; ++s)
    {
        float pdf = 0.0f;
        const uint32_t picked =
            SampleRestirLightBvhCpu(bvhNodes, glm::vec3(0.0f), glm::vec3(0.0f, 1.0f, 0.0f), rng, pdf);
        ASSERT_LT(picked, kLightCount);
        EXPECT_TRUE(std::isfinite(pdf) && pdf > 0.0f);
        if (picked == 0u)
            ++heroPicks;
    }
    EXPECT_GT(heroPicks, 80u) << "Light-BVH must heavily prioritize bright nearby area light over 255 dim lights";

    auto device = CreateVulkanDeviceFast();
    if (!device)
        GTEST_SKIP() << "No headless GPU device available";

    constexpr uint32_t kSize = 32u;
    const size_t lightBufBytes = LightUploadNode::kLightBufferHeaderBytes + kLightCount * sizeof(LightUploadNode::GPULightPacked);
    std::vector<uint8_t> packedLights(lightBufBytes, 0u);
    const std::array<uint32_t, 4> lightHeader = {kLightCount, 0u, 0u, 0u};
    std::memcpy(packedLights.data(), lightHeader.data(), LightUploadNode::kLightBufferHeaderBytes);
    std::memcpy(packedLights.data() + LightUploadNode::kLightBufferHeaderBytes, lights.data(),
                kLightCount * sizeof(LightUploadNode::GPULightPacked));

    BufferDesc lightBufDesc{};
    lightBufDesc.size = lightBufBytes;
    lightBufDesc.usage = static_cast<uint32_t>(BufferUsage::Storage | BufferUsage::TransferDst);
    lightBufDesc.memoryUsage = BufferMemoryUsage::Upload;
    lightBufDesc.debugName = "LightBvhTest.Lights";
    const BufferHandle lightGpuBuf = device->CreateBuffer(lightBufDesc);
    ASSERT_TRUE(lightGpuBuf.IsValid());
    device->UpdateBuffer(lightGpuBuf, 0u, lightBufBytes, packedLights.data());

    std::vector<glm::vec4> worldPos(size_t(kSize) * kSize);
    const std::vector<glm::vec4> normRough(size_t(kSize) * kSize, glm::vec4(0.0f, 1.0f, 0.0f, 0.35f));
    const std::vector<glm::vec4> albedoMet(size_t(kSize) * kSize, glm::vec4(0.75f, 0.75f, 0.75f, 0.20f));
    const glm::vec3 camPosRel(0.0f, 2.0f, -2.0f);
    double gtSumLuma = 0.0;
    for (uint32_t y = 0u; y < kSize; ++y)
    {
        for (uint32_t x = 0u; x < kSize; ++x)
        {
            const float px = (static_cast<float>(x) - 16.0f) * 0.08f;
            const float pz = (static_cast<float>(y) - 16.0f) * 0.08f;
            worldPos[size_t(y) * kSize + x] = glm::vec4(px, 0.0f, pz, 5.0f);
            const auto gt = RestirBruteForceDirectRadiancePbr(
                {px, 0.0f, pz}, {0.0f, 1.0f, 0.0f}, {camPosRel.x, camPosRel.y, camPosRel.z},
                {0.75f, 0.75f, 0.75f}, 0.20f, 0.35f, true, lights);
            gtSumLuma += 0.2126 * gt[0] + 0.7152 * gt[1] + 0.0722 * gt[2];
        }
    }
    const double gtMeanLuma = gtSumLuma / double(kSize * kSize);

    RestirDirectLightingFeature restirFeature;
    auto runSingleFrame = [&](bool withBvh) -> std::pair<double, double>
    {
        RenderGraph::RGResourcePool persistent(device.get());
        RenderGraph::RGTransientPool transient(device.get());
        RenderGraph::RGUploadRing ring(device.get(), 2, 2 * 1024 * 1024);
        RenderGraph::RGFrame frame(device.get(), &persistent, &transient, &ring);
        frame.BeginFrame(withBvh ? 2u : 1u);

        RestirDiInputs in{};
        in.Width = kSize;
        in.Height = kSize;
        in.WorldPosDepth = UploadRgba32fTexture(frame, *device, "BvhWD", kSize, kSize, worldPos);
        in.NormalRoughness = UploadRgba16fTexture(frame, *device, "BvhNR", kSize, kSize, normRough);
        in.AlbedoMetallic = UploadRgba16fTexture(frame, *device, "BvhAM", kSize, kSize, albedoMet);
        in.LightBuffer = frame.ImportExternalBuffer("BvhLights", lightGpuBuf, lightBufBytes);
        in.LightBufferBytes = lightBufBytes;
        if (withBvh)
            in.LightBvhBuffer = restirFeature.UploadLightBvh(frame, bvhNodes, activeCount, &in.LightBvhBufferBytes);

        RestirDiSettings settings{};
        settings.Enabled = true;
        settings.CandidateCount = 4u;
        settings.EnableTemporalReuse = false;
        settings.EnableSpatialReuse = false;
        settings.EnableDenoise = false;
        settings.EnablePbrSpecular = true;
        settings.CameraPosRel = camPosRel;
        settings.FrameIndex = withBvh ? 2u : 1u;

        const RestirDiOutputs out = restirFeature.DeclarePasses(frame, *device, in, settings);
        EXPECT_TRUE(out.DirectLighting.IsValid());
        auto ticket = RequestTextureReadbackRG(device.get(), frame, out.DirectLighting, "BvhReadback");
        frame.Execute();
        OnFrameSubmittedReadbacksRG(frame, frame.SubmissionToken());
        device->WaitForIdle();

        ViewReadbackResult rb{};
        EXPECT_TRUE(ticket && ticket->TryGet(rb));
        const auto pixels = UnpackRgba16fReadback(rb);
        double sum = 0.0;
        std::vector<double> lumas;
        lumas.reserve(pixels.size());
        for (const glm::vec4& p : pixels)
        {
            const double l = 0.2126 * p.r + 0.7152 * p.g + 0.0722 * p.b;
            sum += l;
            lumas.push_back(l);
        }
        const double mean = sum / double(lumas.size());
        double relErrSq = 0.0;
        for (double l : lumas)
        {
            const double d = l - mean;
            relErrSq += d * d;
        }
        return {mean, relErrSq / double(lumas.size())};
    };

    const auto [uniformMean, uniformVar] = runSingleFrame(false);
    const auto [bvhMean, bvhVar] = runSingleFrame(true);
    EXPECT_NEAR(bvhMean, gtMeanLuma, gtMeanLuma * 0.20)
        << "Light-BVH + PBR/Area ReSTIR DI must converge accurately to CPU Area+GGX ground truth";
    EXPECT_LT(bvhVar, uniformVar * 0.5 + 1e-4)
        << "4-candidate Light-BVH sampling must substantially lower variance over 256 lights compared to uniform sampling (uniformMean="
        << uniformMean << ", uniformVar=" << uniformVar << ", bvhVar=" << bvhVar << ")";

    restirFeature.OnDeviceRebuilt(nullptr);
    device->DestroyBuffer(lightGpuBuf);
    device->Shutdown();
}

TEST(NextGenRenderPassesGpuTests, RestirTemporalHistoryPersistsAcrossFramesInLiveFeature)
{
    auto device = CreateVulkanDeviceFast();
    if (!device)
        GTEST_SKIP() << "No headless GPU device available";

    using Pipeline::Nodes::LightUploadNode;
    LightUploadNode::GPULightPacked light{};
    light.type = 1u;
    light.castsLight = 1u;
    light.position[0] = 0.0f;
    light.position[1] = 2.0f;
    light.position[2] = 0.0f;
    light.range = 15.0f;
    light.intensity = 12.0f;
    light.color[0] = 1.0f;
    light.color[1] = 1.0f;
    light.color[2] = 1.0f;

    const size_t lightBufBytes = LightUploadNode::kLightBufferHeaderBytes + sizeof(LightUploadNode::GPULightPacked);
    std::vector<uint8_t> packedLights(lightBufBytes, 0u);
    const std::array<uint32_t, 4> lightHeader = {1u, 0u, 0u, 0u};
    std::memcpy(packedLights.data(), lightHeader.data(), LightUploadNode::kLightBufferHeaderBytes);
    std::memcpy(packedLights.data() + LightUploadNode::kLightBufferHeaderBytes, &light, sizeof(light));

    BufferDesc lightBufDesc{};
    lightBufDesc.size = lightBufBytes;
    lightBufDesc.usage = static_cast<uint32_t>(BufferUsage::Storage | BufferUsage::TransferDst);
    lightBufDesc.memoryUsage = BufferMemoryUsage::Upload;
    const BufferHandle lightGpuBuf = device->CreateBuffer(lightBufDesc);
    ASSERT_TRUE(lightGpuBuf.IsValid());
    device->UpdateBuffer(lightGpuBuf, 0u, lightBufBytes, packedLights.data());

    constexpr uint32_t kSize = 16u;
    const std::vector<float> depth(size_t(kSize) * kSize, 0.5f);
    const std::vector<glm::vec4> normRough(size_t(kSize) * kSize, glm::vec4(0.0f, 1.0f, 0.0f, 0.5f));
    const std::vector<glm::vec4> albedoMet(size_t(kSize) * kSize, glm::vec4(0.8f, 0.8f, 0.8f, 0.0f));
    const Mathematics::Matrix4x4 view = Mathematics::MakeLookAtLH(
        Mathematics::Vector3(0.0f, 2.0f, -4.0f),
        Mathematics::Vector3(0.0f, 0.0f, 0.0f),
        Mathematics::Vector3(0.0f, 1.0f, 0.0f));
    const Mathematics::Matrix4x4 proj = Mathematics::MakePerspectiveLH_ZO_ReverseZ(1.04719755f, 1.0f, 0.1f, 100.0f);
    const glm::mat4 invViewProj = Mathematics::Inverse(proj * view).GetGLM();

    constexpr size_t kResBytes = size_t(kSize) * kSize * sizeof(RestirReservoir);
    BufferDesc rbDesc{};
    rbDesc.size = kResBytes;
    rbDesc.usage = static_cast<uint32_t>(BufferUsage::TransferDst);
    rbDesc.memoryUsage = BufferMemoryUsage::Readback;
    const BufferHandle rbBuf = device->CreateBuffer(rbDesc);
    ASSERT_TRUE(rbBuf.IsValid());

    RenderGraph::RGResourcePool persistent(device.get());
    RenderGraph::RGTransientPool transient(device.get());
    RenderGraph::RGUploadRing ring(device.get(), 2, 2 * 1024 * 1024);
    RestirDirectLightingFeature feature;
    constexpr Rendering::ViewId kViewId = 42u;

    for (uint32_t frameIdx = 0u; frameIdx < 2u; ++frameIdx)
    {
        RenderGraph::RGFrame frame(device.get(), &persistent, &transient, &ring);
        frame.BeginFrame(frameIdx + 1u);

        RestirDiInputs in{};
        in.Width = kSize;
        in.Height = kSize;
        in.Depth = UploadR32fTexture(frame, *device, "HistDepth", kSize, kSize, depth);
        in.NormalRoughness = UploadRgba16fTexture(frame, *device, "HistNR", kSize, kSize, normRough);
        in.AlbedoMetallic = UploadRgba16fTexture(frame, *device, "HistAM", kSize, kSize, albedoMet);
        in.LightBuffer = frame.ImportExternalBuffer("HistLights", lightGpuBuf, lightBufBytes);
        in.LightBufferBytes = lightBufBytes;

        RestirDiSettings s{};
        s.Enabled = true;
        s.CandidateCount = 8u;
        s.EnableTemporalReuse = true;
        s.EnableSpatialReuse = false;
        s.EnableDenoise = false;
        s.EnablePbrSpecular = true;
        s.InvViewProj = invViewProj;
        s.PrevInvViewProj = invViewProj;
        s.CameraPosRel = glm::vec3(0.0f, 2.0f, -4.0f);
        s.PrevCameraPosRel = s.CameraPosRel;
        s.FrameIndex = frameIdx;

        const RestirDiOutputs out = feature.DeclarePassesWithViewHistory(frame, *device, kViewId, in, s);
        ASSERT_TRUE(out.DirectLighting.IsValid());
        ASSERT_TRUE(out.Reservoirs.IsValid());
        frame.MarkOutput(out.DirectLighting);

        if (frameIdx == 1u)
        {
            const auto rbRg = frame.ImportExternalBuffer("HistResReadback", rbBuf, kResBytes);
            frame.AddPass(
                "HistResCopy", PassPhase::kDefault,
                [&](RenderGraph::RGPassBuilder& b)
                {
                    b.Read(out.Reservoirs, RenderGraph::RGBufferRead::CopySrc);
                    b.Write(rbRg, RenderGraph::RGBufferWrite::CopyDst);
                },
                [src = out.Reservoirs, rbRg](RenderGraph::RGContext& ctx)
                {
                    ctx.Cmd->CopyBuffer(ctx.GetBuffer(src), ctx.GetBuffer(rbRg), kResBytes, 0u, 0u);
                });
            frame.MarkOutput(rbRg);
        }

        frame.Execute();
        device->WaitForIdle();
    }

    const auto* resPtr = static_cast<const RestirReservoir*>(device->MapBuffer(rbBuf));
    ASSERT_NE(resPtr, nullptr);
    const RestirReservoir center = resPtr[size_t(kSize / 2u) * kSize + (kSize / 2u)];
    device->UnmapBuffer(rbBuf);

    EXPECT_EQ(center.SampleCountM, 16u)
        << "Second frame via DeclarePassesWithViewHistory must accumulate previous frame's M (8 + 8 = 16)";
    EXPECT_GT(center.UnbiasedWeightW, 0.0f);

    feature.OnViewReleased(kViewId);
    feature.OnDeviceRebuilt(nullptr);
    device->DestroyBuffer(rbBuf);
    device->DestroyBuffer(lightGpuBuf);
    device->Shutdown();
}

TEST(NextGenRenderPassesGpuTests, RestirTemporalHistoryMatchesSourceDepthFormatIncludingD32AndR32ViaWorldPosInput)
{
    auto device = CreateVulkanDeviceFast();
    if (!device)
        GTEST_SKIP() << "No headless GPU device available";

    using Pipeline::Nodes::LightUploadNode;
    LightUploadNode::GPULightPacked light{};
    light.type = 1u;
    light.castsLight = 1u;
    light.position[0] = 0.0f;
    light.position[1] = 2.0f;
    light.position[2] = 0.0f;
    light.range = 15.0f;
    light.intensity = 12.0f;
    light.color[0] = 1.0f;
    light.color[1] = 1.0f;
    light.color[2] = 1.0f;

    const size_t lightBufBytes = LightUploadNode::kLightBufferHeaderBytes + sizeof(LightUploadNode::GPULightPacked);
    std::vector<uint8_t> packedLights(lightBufBytes, 0u);
    const std::array<uint32_t, 4> lightHeader = {1u, 0u, 0u, 0u};
    std::memcpy(packedLights.data(), lightHeader.data(), LightUploadNode::kLightBufferHeaderBytes);
    std::memcpy(packedLights.data() + LightUploadNode::kLightBufferHeaderBytes, &light, sizeof(light));

    BufferDesc lightBufDesc{};
    lightBufDesc.size = lightBufBytes;
    lightBufDesc.usage = static_cast<uint32_t>(BufferUsage::Storage | BufferUsage::TransferDst);
    lightBufDesc.memoryUsage = BufferMemoryUsage::Upload;
    const BufferHandle lightGpuBuf = device->CreateBuffer(lightBufDesc);
    ASSERT_TRUE(lightGpuBuf.IsValid());
    device->UpdateBuffer(lightGpuBuf, 0u, lightBufBytes, packedLights.data());

    constexpr uint32_t kSize = 16u;
    const std::vector<float> depth(size_t(kSize) * kSize, 0.5f);
    const std::vector<glm::vec4> normRough(size_t(kSize) * kSize, glm::vec4(0.0f, 1.0f, 0.0f, 0.5f));
    const std::vector<glm::vec4> albedoMet(size_t(kSize) * kSize, glm::vec4(0.8f, 0.8f, 0.8f, 0.0f));
    const Mathematics::Matrix4x4 view = Mathematics::MakeLookAtLH(
        Mathematics::Vector3(0.0f, 2.0f, -4.0f),
        Mathematics::Vector3(0.0f, 0.0f, 0.0f),
        Mathematics::Vector3(0.0f, 1.0f, 0.0f));
    const Mathematics::Matrix4x4 proj = Mathematics::MakePerspectiveLH_ZO_ReverseZ(1.04719755f, 1.0f, 0.1f, 100.0f);
    const glm::mat4 invViewProj = Mathematics::Inverse(proj * view).GetGLM();

    constexpr size_t kResBytes = size_t(kSize) * kSize * sizeof(RestirReservoir);
    BufferDesc rbDesc{};
    rbDesc.size = kResBytes;
    rbDesc.usage = static_cast<uint32_t>(BufferUsage::TransferDst);
    rbDesc.memoryUsage = BufferMemoryUsage::Readback;
    const BufferHandle rbBuf = device->CreateBuffer(rbDesc);
    ASSERT_TRUE(rbBuf.IsValid());

    RenderGraph::RGResourcePool persistent(device.get());
    RenderGraph::RGTransientPool transient(device.get());
    RenderGraph::RGUploadRing ring(device.get(), 2, 2 * 1024 * 1024);
    RestirDirectLightingFeature feature;
    constexpr Rendering::ViewId kViewId = 43u;

    // Frame 0..1: legacy WorldPosDepth binding carrying R32_FLOAT (View.DepthResolved) must not crash on CopyTexture.
    for (uint32_t frameIdx = 0u; frameIdx < 2u; ++frameIdx)
    {
        RenderGraph::RGFrame frame(device.get(), &persistent, &transient, &ring);
        frame.BeginFrame(frameIdx + 1u);

        RestirDiInputs in{};
        in.Width = kSize;
        in.Height = kSize;
        in.WorldPosDepth = UploadR32fTexture(frame, *device, "R32ViaWorldPos", kSize, kSize, depth);
        in.NormalRoughness = UploadRgba16fTexture(frame, *device, "HistNR", kSize, kSize, normRough);
        in.AlbedoMetallic = UploadRgba16fTexture(frame, *device, "HistAM", kSize, kSize, albedoMet);
        in.LightBuffer = frame.ImportExternalBuffer("HistLights", lightGpuBuf, lightBufBytes);
        in.LightBufferBytes = lightBufBytes;

        RestirDiSettings s{};
        s.Enabled = true;
        s.CandidateCount = 8u;
        s.EnableTemporalReuse = true;
        s.EnableSpatialReuse = false;
        s.EnableDenoise = false;
        s.EnablePbrSpecular = true;
        s.InvViewProj = invViewProj;
        s.PrevInvViewProj = invViewProj;
        s.CameraPosRel = glm::vec3(0.0f, 2.0f, -4.0f);
        s.PrevCameraPosRel = s.CameraPosRel;
        s.FrameIndex = frameIdx;

        const RestirDiOutputs out = feature.DeclarePassesWithViewHistory(frame, *device, kViewId, in, s);
        ASSERT_TRUE(out.DirectLighting.IsValid());
        frame.MarkOutput(out.DirectLighting);
        frame.Execute();
        device->WaitForIdle();
    }

    // Frame 2..3: transition same view to D32_FLOAT Depth input and verify copy + temporal reuse remain clean.
    for (uint32_t frameIdx = 2u; frameIdx < 4u; ++frameIdx)
    {
        RenderGraph::RGFrame frame(device.get(), &persistent, &transient, &ring);
        frame.BeginFrame(frameIdx + 1u);

        TextureDesc d32Desc{};
        d32Desc.width = kSize;
        d32Desc.height = kSize;
        d32Desc.depth = d32Desc.mipLevels = d32Desc.arrayLayers = d32Desc.sampleCount = 1u;
        d32Desc.format = static_cast<uint32_t>(TextureFormat::D32_FLOAT);
        d32Desc.usage = static_cast<uint32_t>(TextureUsage::DepthStencil | TextureUsage::ShaderResource |
                                                TextureUsage::TransferSrc);
        const RenderGraph::RGTexture d32Tex = frame.CreateTexture("HistD32", d32Desc);
        frame.AddPass(
            "HistD32Clear", PassPhase::kDefault,
            [&](RenderGraph::RGPassBuilder& p)
            {
                RenderGraph::RGAttachmentOps dOps{};
                dOps.Load = RenderGraph::RGLoadOp::Clear;
                dOps.Store = RenderGraph::RGStoreOp::Store;
                dOps.Clear.Depth = 0.5f;
                p.AttachDepth(d32Tex, dOps);
            },
            [](RenderGraph::RGContext&) {});

        RestirDiInputs in{};
        in.Width = kSize;
        in.Height = kSize;
        in.Depth = d32Tex;
        in.NormalRoughness = UploadRgba16fTexture(frame, *device, "HistNR", kSize, kSize, normRough);
        in.AlbedoMetallic = UploadRgba16fTexture(frame, *device, "HistAM", kSize, kSize, albedoMet);
        in.LightBuffer = frame.ImportExternalBuffer("HistLights", lightGpuBuf, lightBufBytes);
        in.LightBufferBytes = lightBufBytes;

        RestirDiSettings s{};
        s.Enabled = true;
        s.CandidateCount = 8u;
        s.EnableTemporalReuse = true;
        s.EnableSpatialReuse = false;
        s.EnableDenoise = false;
        s.EnablePbrSpecular = true;
        s.InvViewProj = invViewProj;
        s.PrevInvViewProj = invViewProj;
        s.CameraPosRel = glm::vec3(0.0f, 2.0f, -4.0f);
        s.PrevCameraPosRel = s.CameraPosRel;
        s.FrameIndex = frameIdx;

        const RestirDiOutputs out = feature.DeclarePassesWithViewHistory(frame, *device, kViewId, in, s);
        ASSERT_TRUE(out.DirectLighting.IsValid());
        ASSERT_TRUE(out.Reservoirs.IsValid());
        frame.MarkOutput(out.DirectLighting);

        if (frameIdx == 3u)
        {
            const auto rbRg = frame.ImportExternalBuffer("HistD32Readback", rbBuf, kResBytes);
            frame.AddPass(
                "HistD32ReadbackCopy", PassPhase::kDefault,
                [&](RenderGraph::RGPassBuilder& b)
                {
                    b.Read(out.Reservoirs, RenderGraph::RGBufferRead::CopySrc);
                    b.Write(rbRg, RenderGraph::RGBufferWrite::CopyDst);
                },
                [src = out.Reservoirs, rbRg](RenderGraph::RGContext& ctx)
                {
                    ctx.Cmd->CopyBuffer(ctx.GetBuffer(src), ctx.GetBuffer(rbRg), kResBytes, 0u, 0u);
                });
            frame.MarkOutput(rbRg);
        }

        frame.Execute();
        device->WaitForIdle();
    }

    const auto* resPtr = static_cast<const RestirReservoir*>(device->MapBuffer(rbBuf));
    ASSERT_NE(resPtr, nullptr);
    const RestirReservoir center = resPtr[size_t(kSize / 2u) * kSize + (kSize / 2u)];
    device->UnmapBuffer(rbBuf);

    EXPECT_EQ(center.SampleCountM, 16u)
        << "D32_FLOAT history copy via DeclarePassesWithViewHistory must accumulate M (8 + 8 = 16)";
    EXPECT_GT(center.UnbiasedWeightW, 0.0f);

    feature.OnViewReleased(kViewId);
    feature.OnDeviceRebuilt(nullptr);
    device->DestroyBuffer(rbBuf);
    device->DestroyBuffer(lightGpuBuf);
    device->Shutdown();
}

TEST(NextGenRenderPassesGpuTests, ClusterLodForwardPlusWiringAndVsmRuntimeOverride)
{
    std::string rgJson;
    for (const std::filesystem::path& candidate : {
             std::filesystem::path(ENGINE_TEST_BUILD_DIR) /
                 "bin/DebugFast/Apps/Editor/Editor.app/Contents/Resources/Assets/RenderPipelines/ForwardPlus.rendergraph",
             std::filesystem::path(ENGINE_TEST_BUILD_DIR).parent_path().parent_path() /
                 "Engine/Assets/RenderPipelines/ForwardPlus.rendergraph",
         })
    {
        std::ifstream in(candidate);
        if (in.is_open())
        {
            std::ostringstream ss;
            ss << in.rdbuf();
            rgJson = ss.str();
            break;
        }
    }
    ASSERT_FALSE(rgJson.empty()) << "Failed to locate ForwardPlus.rendergraph";

    const nlohmann::json root = nlohmann::json::parse(rgJson);
    ASSERT_TRUE(root.contains("passes") && root["passes"].is_array());
    bool foundSw = false;
    bool foundVis = false;
    for (const auto& pass : root["passes"])
    {
        if (pass.value("id", "") == "ClusterLODSoftwareRaster")
        {
            foundSw = true;
            EXPECT_EQ(pass.value("viewOut", ""), "ClusterLODView");
            EXPECT_EQ(pass.value("instancesOut", ""), "ClusterLODInstances");
            EXPECT_EQ(pass.value("clustersOut", ""), "ClusterLODClusters");
            EXPECT_EQ(pass.value("candidatesOut", ""), "ClusterLODCandidates");
            EXPECT_EQ(pass.value("verticesOut", ""), "ClusterLODVertices");
            EXPECT_EQ(pass.value("indicesOut", ""), "ClusterLODIndices");
            EXPECT_EQ(pass.value("materialsOut", ""), "ClusterLODMaterials");
            EXPECT_EQ(pass.value("cullStateOut", ""), "ClusterLODCullState");
        }
        else if (pass.value("id", "") == "ClusterLODVisPipeline")
        {
            foundVis = true;
            EXPECT_EQ(pass.value("cullState", ""), "ClusterLODCullState");
        }
    }
    EXPECT_TRUE(foundSw);
    EXPECT_TRUE(foundVis);

    const auto prevVsm = Passes::GetVirtualShadowsMode();
    Passes::SetVirtualShadowsMode(Passes::VirtualShadowsMode::On);
    EXPECT_EQ(Passes::GetVirtualShadowsMode(), Passes::VirtualShadowsMode::On);
    Passes::SetVirtualShadowsMode(Passes::VirtualShadowsMode::Off);
    EXPECT_EQ(Passes::GetVirtualShadowsMode(), Passes::VirtualShadowsMode::Off);
    Passes::SetVirtualShadowsMode(prevVsm);

    auto device = CreateVulkanDeviceFast();
    if (!device)
        GTEST_SKIP() << "No headless GPU device available";

    ClusterLODVisPipelineFeature visFeature;
    RenderGraph::RGResourcePool persistent(device.get());
    RenderGraph::RGTransientPool transient(device.get());
    RenderGraph::RGUploadRing ring(device.get(), 2, 1024 * 1024);
    RenderGraph::RGFrame frame(device.get(), &persistent, &transient, &ring);
    frame.BeginFrame(1u);

    constexpr uint32_t kSize = 16u;
    const std::vector<glm::vec4> color(size_t(kSize) * kSize, glm::vec4(0.25f, 0.25f, 0.25f, 1.0f));
    const std::vector<float> depth(size_t(kSize) * kSize, 0.5f);
    const auto sceneCol = UploadRgba16fTexture(frame, *device, "ClodSceneCol", kSize, kSize, color);
    const auto sceneDep = UploadR32fTexture(frame, *device, "ClodSceneDep", kSize, kSize, depth);
    const auto clodCol = UploadRgba16fTexture(frame, *device, "ClodShadedCol", kSize, kSize, color);
    const auto clodDep = UploadR32fTexture(frame, *device, "ClodShadedDep", kSize, kSize, depth);

    const ClusterLODVisCompositeOutputs comp =
        visFeature.DeclareCompositePass(frame, *device, sceneCol, sceneDep, clodCol, clodDep, kSize, kSize);
    ASSERT_TRUE(comp.CompositeColor.IsValid());
    const auto& compDesc = frame.Graph().ResourceDesc(comp.CompositeColor.Id);
    EXPECT_NE(compDesc.Usage & static_cast<uint32_t>(TextureUsage::RenderTarget), 0u);

    visFeature.OnDeviceRebuilt(nullptr);
    device->Shutdown();
}
