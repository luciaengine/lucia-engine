#include "Engine/Rendering/TexturePaintService.h"

#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/PassPhase.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
#include "TestDeviceHelper.h"

#include <gtest/gtest.h>

#include <cstring>
#include <memory>
#include <vector>

using namespace GameEngine;
using namespace GameEngine::Engine::Renderer;
using namespace GameEngine::Rendering;
namespace RG = GameEngine::Rendering::RenderGraph;

namespace
{

std::unique_ptr<IDevice> CreateHeadlessDevice()
{
    return CreateVulkanDeviceFast();
}

} // namespace

TEST(TexturePaintPolicy, TileUndoStackCapturesDirtyTilesOnceAndRoundTripsUndoRedo)
{
    constexpr uint32 kW = 8u;
    constexpr uint32 kH = 8u;
    constexpr uint32 kTile = 4u;

    std::vector<Mathematics::Vector4> canvas(kW * kH, Mathematics::Vector4(0.25f, 0.25f, 0.25f, 1.0f));
    TexturePaintTileUndoStack stack;
    stack.Configure(kW, kH, kTile, 16u);

    stack.BeginStroke();
    stack.CaptureTileBeforeWrite(0u, 0u, canvas);
    stack.CaptureTileBeforeWrite(0u, 0u, canvas); // duplicate inside same stroke must not overwrite original before state

    canvas[1u * kW + 1u] = Mathematics::Vector4(1.0f, 0.0f, 0.0f, 1.0f);
    // Capture duplicate again after paint: before state must remain 0.25!
    stack.CaptureTileBeforeWrite(0u, 0u, canvas);

    EXPECT_TRUE(stack.CommitStroke(canvas));
    EXPECT_EQ(stack.UndoCount(), 1u);
    EXPECT_EQ(stack.RedoCount(), 0u);

    // Paint second stroke onto tile (1, 1)
    stack.BeginStroke();
    stack.CaptureTileBeforeWrite(1u, 1u, canvas);
    canvas[6u * kW + 6u] = Mathematics::Vector4(0.0f, 1.0f, 0.0f, 1.0f);
    EXPECT_TRUE(stack.CommitStroke(canvas));
    EXPECT_EQ(stack.UndoCount(), 2u);

    // Undo second stroke
    EXPECT_TRUE(stack.Undo(canvas));
    EXPECT_NEAR(canvas[6u * kW + 6u].y, 0.25f, 1e-5f);
    EXPECT_NEAR(canvas[1u * kW + 1u].x, 1.0f, 1e-5f);

    // Undo first stroke
    EXPECT_TRUE(stack.Undo(canvas));
    EXPECT_NEAR(canvas[1u * kW + 1u].x, 0.25f, 1e-5f);
    EXPECT_EQ(stack.RedoCount(), 2u);

    // Redo first stroke
    EXPECT_TRUE(stack.Redo(canvas));
    EXPECT_NEAR(canvas[1u * kW + 1u].x, 1.0f, 1e-5f);
    EXPECT_NEAR(canvas[6u * kW + 6u].y, 0.25f, 1e-5f);
}

TEST(TexturePaintGpuTest, GpuWorldSpace3DBrushProjectsAcrossUVSeamWithNormalFalloff)
{
    std::unique_ptr<IDevice> device = CreateHeadlessDevice();
    ASSERT_NE(device, nullptr);

    TexturePaintPass pass;
    ASSERT_TRUE(pass.Initialize(*device));

    constexpr uint32 kW = 16u;
    constexpr uint32 kH = 16u;
    const size_t bytes = kW * kH * sizeof(Mathematics::Vector4);

    BufferDesc desc{bytes, static_cast<uint32>(BufferUsage::Storage | BufferUsage::TransferSrc | BufferUsage::TransferDst),
                    BufferMemoryUsage::Readback};
    desc.flags = BufferCreateFlags::PersistentlyMapped;
    const BufferHandle posBuf = device->CreateBuffer(desc);
    const BufferHandle normBuf = device->CreateBuffer(desc);
    const BufferHandle srcBuf = device->CreateBuffer(desc);
    const BufferHandle dstBuf = device->CreateBuffer(desc);
    ASSERT_TRUE(posBuf.IsValid() && normBuf.IsValid() && srcBuf.IsValid() && dstBuf.IsValid());

    std::vector<Mathematics::Vector4> posMask(kW * kH, Mathematics::Vector4(0.0f, 0.0f, 0.0f, 0.0f));
    std::vector<Mathematics::Vector4> normals(kW * kH, Mathematics::Vector4(0.0f, 1.0f, 0.0f, 0.0f));
    const std::vector<Mathematics::Vector4> srcCanvas(kW * kH, Mathematics::Vector4(0.1f, 0.1f, 0.1f, 1.0f));

    // Island A (texel 2,2) and UV-distant Island B (texel 13,13) share the same 3D seam coordinate (1.0, 0.0, 0.0)!
    posMask[2u * kW + 2u] = Mathematics::Vector4(1.0f, 0.0f, 0.0f, 1.0f);
    posMask[13u * kW + 13u] = Mathematics::Vector4(1.0f, 0.0f, 0.0f, 1.0f);
    // Island C (texel 8,8) is at the exact same 3D position, but back-facing relative to stroke normal (+Y).
    posMask[8u * kW + 8u] = Mathematics::Vector4(1.0f, 0.0f, 0.0f, 1.0f);
    normals[8u * kW + 8u] = Mathematics::Vector4(0.0f, -1.0f, 0.0f, 0.0f);

    device->UpdateBuffer(posBuf, 0u, bytes, posMask.data());
    device->UpdateBuffer(normBuf, 0u, bytes, normals.data());
    device->UpdateBuffer(srcBuf, 0u, bytes, srcCanvas.data());

    TexturePaintBrushStroke stroke{};
    stroke.projection = TexturePaintProjectionMode::WorldSpace3D;
    stroke.blend = TexturePaintBlendMode::AlphaOver;
    stroke.strokeStart = Mathematics::Vector3(1.0f, 0.0f, 0.0f);
    stroke.strokeEnd = Mathematics::Vector3(1.0f, 0.0f, 0.0f);
    stroke.strokeNormal = Mathematics::Vector3(0.0f, 1.0f, 0.0f);
    stroke.radius = 0.5f;
    stroke.hardness = 1.0f;
    stroke.normalFalloffExponent = 1.0f;
    stroke.color = Mathematics::Vector4(0.9f, 0.2f, 0.1f, 1.0f);
    const TexturePaintBrushParamsGPU params = BuildTexturePaintBrushParams(stroke, kW, kH);

    RG::RGResourcePool persistent(device.get());
    RG::RGTransientPool transient(device.get());
    RG::RGUploadRing ring(device.get(), 2u, 64u * 1024u);
    RG::RGFrame frame(device.get(), &persistent, &transient, &ring);

    frame.BeginFrame(0u);
    const RG::RGBuffer posRG = frame.ImportExternalBuffer("TP.Pos", posBuf, bytes);
    const RG::RGBuffer normRG = frame.ImportExternalBuffer("TP.Norm", normBuf, bytes);
    const RG::RGBuffer srcRG = frame.ImportExternalBuffer("TP.Src", srcBuf, bytes);
    const RG::RGBuffer dstRG = frame.ImportExternalBuffer("TP.Dst", dstBuf, bytes);
    ASSERT_TRUE(pass.DeclareBrushStroke(frame, posRG, normRG, srcRG, dstRG, params));
    frame.MarkOutput(dstRG);
    frame.Execute();
    device->WaitForIdle();

    std::vector<Mathematics::Vector4> out(kW * kH);
    std::memcpy(out.data(), device->MapBuffer(dstBuf), bytes);
    device->UnmapBuffer(dstBuf);

    // Both UV seam sides received identical full brush paint:
    EXPECT_NEAR(out[2u * kW + 2u].x, 0.9f, 1e-3f);
    EXPECT_NEAR(out[13u * kW + 13u].x, 0.9f, 1e-3f);
    // Back-facing texel and empty gutter texel stayed unpainted:
    EXPECT_NEAR(out[8u * kW + 8u].x, 0.1f, 1e-3f);
    EXPECT_NEAR(out[0u].x, 0.1f, 1e-3f);

    pass.Shutdown();
    device->DestroyBuffer(dstBuf);
    device->DestroyBuffer(srcBuf);
    device->DestroyBuffer(normBuf);
    device->DestroyBuffer(posBuf);
    device->Shutdown();
}

TEST(TexturePaintGpuTest, GpuChannelMaskAndBlendModesPreserveUnmaskedChannels)
{
    std::unique_ptr<IDevice> device = CreateHeadlessDevice();
    ASSERT_NE(device, nullptr);

    TexturePaintPass pass;
    ASSERT_TRUE(pass.Initialize(*device));

    constexpr uint32 kW = 8u;
    constexpr uint32 kH = 8u;
    const size_t bytes = kW * kH * sizeof(Mathematics::Vector4);

    BufferDesc desc{bytes, static_cast<uint32>(BufferUsage::Storage | BufferUsage::TransferSrc | BufferUsage::TransferDst),
                    BufferMemoryUsage::Readback};
    desc.flags = BufferCreateFlags::PersistentlyMapped;
    const BufferHandle posBuf = device->CreateBuffer(desc);
    const BufferHandle normBuf = device->CreateBuffer(desc);
    const BufferHandle srcBuf = device->CreateBuffer(desc);
    const BufferHandle dstBuf = device->CreateBuffer(desc);
    ASSERT_TRUE(posBuf.IsValid() && normBuf.IsValid() && srcBuf.IsValid() && dstBuf.IsValid());

    const std::vector<Mathematics::Vector4> posMask(kW * kH, Mathematics::Vector4(0.0f, 0.0f, 0.0f, 1.0f));
    const std::vector<Mathematics::Vector4> normals(kW * kH, Mathematics::Vector4(0.0f, 1.0f, 0.0f, 0.0f));
    const std::vector<Mathematics::Vector4> srcCanvas(kW * kH, Mathematics::Vector4(0.2f, 0.6f, 0.8f, 1.0f));
    device->UpdateBuffer(posBuf, 0u, bytes, posMask.data());
    device->UpdateBuffer(normBuf, 0u, bytes, normals.data());
    device->UpdateBuffer(srcBuf, 0u, bytes, srcCanvas.data());

    TexturePaintBrushStroke stroke{};
    stroke.projection = TexturePaintProjectionMode::UVSpace2D;
    stroke.blend = TexturePaintBlendMode::Additive;
    stroke.strokeStart = Mathematics::Vector3(0.5f, 0.5f, 0.0f);
    stroke.strokeEnd = Mathematics::Vector3(0.5f, 0.5f, 0.0f);
    stroke.radius = 0.5f;
    stroke.hardness = 1.0f;
    stroke.color = Mathematics::Vector4(0.5f, 0.4f, 0.1f, 1.0f);
    stroke.channelMask = Mathematics::Vector4(1.0f, 0.0f, 0.0f, 0.0f); // only modify Red channel
    const TexturePaintBrushParamsGPU params = BuildTexturePaintBrushParams(stroke, kW, kH);

    RG::RGResourcePool persistent(device.get());
    RG::RGTransientPool transient(device.get());
    RG::RGUploadRing ring(device.get(), 2u, 64u * 1024u);
    RG::RGFrame frame(device.get(), &persistent, &transient, &ring);

    frame.BeginFrame(0u);
    const RG::RGBuffer posRG = frame.ImportExternalBuffer("TP.Pos", posBuf, bytes);
    const RG::RGBuffer normRG = frame.ImportExternalBuffer("TP.Norm", normBuf, bytes);
    const RG::RGBuffer srcRG = frame.ImportExternalBuffer("TP.Src", srcBuf, bytes);
    const RG::RGBuffer dstRG = frame.ImportExternalBuffer("TP.Dst", dstBuf, bytes);
    ASSERT_TRUE(pass.DeclareBrushStroke(frame, posRG, normRG, srcRG, dstRG, params));
    frame.MarkOutput(dstRG);
    frame.Execute();
    device->WaitForIdle();

    std::vector<Mathematics::Vector4> out(kW * kH);
    std::memcpy(out.data(), device->MapBuffer(dstBuf), bytes);
    device->UnmapBuffer(dstBuf);

    const Mathematics::Vector4 center = out[4u * kW + 4u];
    EXPECT_NEAR(center.x, 0.7f, 1e-3f); // 0.2 + 0.5
    EXPECT_NEAR(center.y, 0.6f, 1e-3f); // G masked out -> preserved
    EXPECT_NEAR(center.z, 0.8f, 1e-3f); // B masked out -> preserved

    pass.Shutdown();
    device->DestroyBuffer(dstBuf);
    device->DestroyBuffer(srcBuf);
    device->DestroyBuffer(normBuf);
    device->DestroyBuffer(posBuf);
    device->Shutdown();
}

TEST(TexturePaintGpuTest, GpuSeamDilationFillsEmptyGutterFromIslandEdge)
{
    std::unique_ptr<IDevice> device = CreateHeadlessDevice();
    ASSERT_NE(device, nullptr);

    TexturePaintPass pass;
    ASSERT_TRUE(pass.Initialize(*device));

    constexpr uint32 kW = 8u;
    constexpr uint32 kH = 8u;
    const size_t bytes = kW * kH * sizeof(Mathematics::Vector4);

    BufferDesc desc{bytes, static_cast<uint32>(BufferUsage::Storage | BufferUsage::TransferSrc | BufferUsage::TransferDst),
                    BufferMemoryUsage::Readback};
    desc.flags = BufferCreateFlags::PersistentlyMapped;
    const BufferHandle srcColBuf = device->CreateBuffer(desc);
    const BufferHandle srcMaskBuf = device->CreateBuffer(desc);
    const BufferHandle dstColBuf = device->CreateBuffer(desc);
    const BufferHandle dstMaskBuf = device->CreateBuffer(desc);
    ASSERT_TRUE(srcColBuf.IsValid() && srcMaskBuf.IsValid() && dstColBuf.IsValid() && dstMaskBuf.IsValid());

    std::vector<Mathematics::Vector4> srcColor(kW * kH, Mathematics::Vector4(0.0f, 0.0f, 0.0f, 0.0f));
    std::vector<Mathematics::Vector4> srcMask(kW * kH, Mathematics::Vector4(0.0f, 0.0f, 0.0f, 0.0f));

    // Seed single painted island texel at (3, 3) with yellow color and mask = 1
    srcColor[3u * kW + 3u] = Mathematics::Vector4(0.8f, 0.6f, 0.2f, 1.0f);
    srcMask[3u * kW + 3u] = Mathematics::Vector4(0.0f, 0.0f, 0.0f, 1.0f);

    device->UpdateBuffer(srcColBuf, 0u, bytes, srcColor.data());
    device->UpdateBuffer(srcMaskBuf, 0u, bytes, srcMask.data());

    const TexturePaintSeamParamsGPU params = BuildTexturePaintSeamParams(kW, kH);

    RG::RGResourcePool persistent(device.get());
    RG::RGTransientPool transient(device.get());
    RG::RGUploadRing ring(device.get(), 2u, 64u * 1024u);
    RG::RGFrame frame(device.get(), &persistent, &transient, &ring);

    frame.BeginFrame(0u);
    const RG::RGBuffer scRG = frame.ImportExternalBuffer("Dil.SrcC", srcColBuf, bytes);
    const RG::RGBuffer smRG = frame.ImportExternalBuffer("Dil.SrcM", srcMaskBuf, bytes);
    const RG::RGBuffer dcRG = frame.ImportExternalBuffer("Dil.DstC", dstColBuf, bytes);
    const RG::RGBuffer dmRG = frame.ImportExternalBuffer("Dil.DstM", dstMaskBuf, bytes);
    ASSERT_TRUE(pass.DeclareSeamDilate(frame, scRG, smRG, dcRG, dmRG, params));
    frame.MarkOutput(dcRG);
    frame.MarkOutput(dmRG);
    frame.Execute();
    device->WaitForIdle();

    std::vector<Mathematics::Vector4> outCol(kW * kH);
    std::vector<Mathematics::Vector4> outMask(kW * kH);
    std::memcpy(outCol.data(), device->MapBuffer(dstColBuf), bytes);
    device->UnmapBuffer(dstColBuf);
    std::memcpy(outMask.data(), device->MapBuffer(dstMaskBuf), bytes);
    device->UnmapBuffer(dstMaskBuf);

    // Adjacent 8-neighbor gutter texel (4, 3) was dilated from (3, 3) and marked valid:
    EXPECT_NEAR(outCol[3u * kW + 4u].x, 0.8f, 1e-3f);
    EXPECT_NEAR(outCol[3u * kW + 4u].y, 0.6f, 1e-3f);
    EXPECT_GT(outMask[3u * kW + 4u].w, 0.5f);
    // Distant empty texel (0, 0) remains unfilled:
    EXPECT_NEAR(outCol[0u].x, 0.0f, 1e-5f);
    EXPECT_LT(outMask[0u].w, 0.5f);

    pass.Shutdown();
    device->DestroyBuffer(dstMaskBuf);
    device->DestroyBuffer(dstColBuf);
    device->DestroyBuffer(srcMaskBuf);
    device->DestroyBuffer(srcColBuf);
    device->Shutdown();
}

TEST(TexturePaintGpuTest, TexturePaintFeatureAppliesGpuStrokeAndUndoesRedoesCleanly)
{
    std::unique_ptr<IDevice> device = CreateHeadlessDevice();
    ASSERT_NE(device, nullptr);

    constexpr uint32 kW = 16u;
    constexpr uint32 kH = 16u;
    const Mathematics::Vector4 baseColor(0.1f, 0.1f, 0.1f, 1.0f);

    TexturePaintFeature feature;
    ASSERT_TRUE(feature.BeginSession(*device, kW, kH, 8u, 16u, baseColor));

    std::vector<Mathematics::Vector4> posMask(kW * kH, Mathematics::Vector4(0.0f, 0.0f, 0.0f, 0.0f));
    std::vector<Mathematics::Vector4> normals(kW * kH, Mathematics::Vector4(0.0f, 1.0f, 0.0f, 0.0f));
    // Two UV-distant seam texels at the same 3D coordinate (1, 0, 0), plus a back-facing texel at (8, 8).
    posMask[2u * kW + 2u] = Mathematics::Vector4(1.0f, 0.0f, 0.0f, 1.0f);
    posMask[13u * kW + 13u] = Mathematics::Vector4(1.0f, 0.0f, 0.0f, 1.0f);
    posMask[8u * kW + 8u] = Mathematics::Vector4(1.0f, 0.0f, 0.0f, 1.0f);
    normals[8u * kW + 8u] = Mathematics::Vector4(0.0f, -1.0f, 0.0f, 0.0f);
    ASSERT_TRUE(feature.SetMeshProjectionBuffers(posMask, normals));

    TexturePaintBrushStroke stroke{};
    stroke.projection = TexturePaintProjectionMode::WorldSpace3D;
    stroke.blend = TexturePaintBlendMode::AlphaOver;
    stroke.strokeStart = Mathematics::Vector3(1.0f, 0.0f, 0.0f);
    stroke.strokeEnd = Mathematics::Vector3(1.0f, 0.0f, 0.0f);
    stroke.strokeNormal = Mathematics::Vector3(0.0f, 1.0f, 0.0f);
    stroke.radius = 0.5f;
    stroke.hardness = 1.0f;
    stroke.normalFalloffExponent = 1.0f;
    stroke.color = Mathematics::Vector4(0.9f, 0.2f, 0.1f, 1.0f);

    ASSERT_TRUE(feature.ApplyStroke(*device, stroke, {}, 1u));

    const TexturePaintSessionStatus afterStroke = feature.GetStatus();
    EXPECT_TRUE(afterStroke.active);
    EXPECT_EQ(afterStroke.undoCount, 1u);
    EXPECT_EQ(afterStroke.redoCount, 0u);
    EXPECT_EQ(afterStroke.strokesApplied, 1u);
    EXPECT_EQ(afterStroke.seamDilationPasses, 1u);

    // Painted seam texels, dilated adjacent gutter texel (3, 2), and protected back-facing (8, 8).
    EXPECT_NEAR(feature.SampleTexel(2u, 2u).x, 0.9f, 1e-3f);
    EXPECT_NEAR(feature.SampleTexel(13u, 13u).x, 0.9f, 1e-3f);
    EXPECT_GT(feature.SampleTexel(3u, 2u).x, 0.5f);
    EXPECT_NEAR(feature.SampleTexel(8u, 8u).x, 0.1f, 1e-3f);

    ASSERT_TRUE(feature.Undo());
    EXPECT_EQ(feature.GetStatus().undoCount, 0u);
    EXPECT_EQ(feature.GetStatus().redoCount, 1u);
    EXPECT_NEAR(feature.SampleTexel(2u, 2u).x, 0.1f, 1e-3f);
    EXPECT_NEAR(feature.SampleTexel(13u, 13u).x, 0.1f, 1e-3f);

    ASSERT_TRUE(feature.Redo());
    EXPECT_EQ(feature.GetStatus().undoCount, 1u);
    EXPECT_EQ(feature.GetStatus().redoCount, 0u);
    EXPECT_NEAR(feature.SampleTexel(2u, 2u).x, 0.9f, 1e-3f);
    EXPECT_NEAR(feature.SampleTexel(13u, 13u).x, 0.9f, 1e-3f);

    feature.EndSession();
    EXPECT_FALSE(feature.GetStatus().active);
    device->Shutdown();
}
