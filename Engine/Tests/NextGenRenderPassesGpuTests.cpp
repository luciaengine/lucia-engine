#include "Engine/Rendering/AdaptiveVoxelOitFeature.h"
#include "Engine/Rendering/SubsurfaceScatteringFeature.h"
#include "Engine/Rendering/TemporalSuperResolutionFeature.h"
#include "Engine/Rendering/ViewReadbackUtils.h"
#include "Engine/Rendering/WorldRadianceCacheFeature.h"
#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
#include "Rendering/Core/RenderGraph/RGResourcePool.h"
#include "Rendering/Core/RenderGraph/RGTransientPool.h"
#include "Rendering/Core/RenderGraph/RGUploadRing.h"
#include "TestDeviceHelper.h"

#include <glm/gtc/packing.hpp>
#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstring>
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
