#include "Components/Rendering/LocalBounds.h"
#include "Components/Rendering/MeshGPUData.h"
#include "Components/Rendering/MeshRenderer.h"
#include "Components/Rendering/PostProcessEffects/SurfaceBlendEffect.h"
#include "Components/Rendering/SkinnedMeshRenderer.h"
#include "Components/Rendering/SurfaceBlend.h"
#include "Components/Rendering/SurfaceBlendBridge.h"
#include "Components/Terrain/Terrain.h"
#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECSModules/Rendering/Systems/SurfaceBlendBridgeSystem.h"
#include "ECSModules/Rendering/Systems/SurfaceBlendSystem.h"
#include "Engine/Build/GameConfig.h"
#include "Engine/Rendering/Pipeline/Nodes/SurfaceBlendNode.h"
#include "Engine/Rendering/Pipeline/Nodes/WorldRenderNode.h"
#include "Engine/Rendering/Pipeline/RenderPipeline.h"
#include "Engine/Rendering/PostProcessSettings.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/SurfaceBlend.h"
#include "Engine/Rendering/SurfaceBlendBridgeGeometry.h"
#include "Engine/Rendering/SurfaceBlendFeature.h"
#include "Rendering/SurfaceBlendingScriptApi.h"
#include "Engine/Rendering/ViewReadbackUtils.h"
#include "Mathematics/MatrixOps.h"
#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
#include "Rendering/Core/RenderGraph/RGResourcePool.h"
#include "Rendering/Core/RenderGraph/RGTransientPool.h"
#include "Rendering/Core/RenderGraph/RGUploadRing.h"
#include "Rendering/Materials/MaterialKeywordDerivation.h"
#include "TestCameraEye.h"
#include "TestDeviceHelper.h"

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/packing.hpp>
#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <fstream>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

using namespace GameEngine;
using namespace GameEngine::Rendering;
using namespace GameEngine::Engine::Renderer;
namespace P = GameEngine::Engine::Renderer::Pipeline;

namespace
{

// Reversed-Z left-handed orthographic projection mapping z in [nearZ, farZ] to depth in [1, 0].
glm::mat4 MakeOrthoReverseZLH(float halfExtent, float nearZ, float farZ)
{
    glm::mat4 m(0.0f);
    m[0][0] = 1.0f / halfExtent;
    m[1][1] = 1.0f / halfExtent;
    m[2][2] = 1.0f / (nearZ - farZ);
    m[3][2] = farZ / (farZ - nearZ);
    m[3][3] = 1.0f;
    return m;
}

float RawOrthoDepthForViewZ(float viewZ, float nearZ, float farZ)
{
    return (farZ - viewZ) / (farZ - nearZ);
}

RenderGraph::RGTexture UploadRgba16f(RenderGraph::RGFrame& frame, IDevice& device, const char* name, uint32_t w,
                                     uint32_t h, const std::vector<glm::vec4>& pixels)
{
    TextureDesc desc{};
    desc.width = w;
    desc.height = h;
    desc.depth = desc.mipLevels = desc.arrayLayers = desc.sampleCount = 1u;
    desc.format = static_cast<uint32_t>(TextureFormat::R16G16B16A16_FLOAT);
    desc.usage = static_cast<uint32_t>(TextureUsage::TransferDst | TextureUsage::ShaderResource);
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
            auto* row = reinterpret_cast<uint16_t*>(base + size_t(y) * rowPitch);
            for (uint32_t x = 0; x < w; ++x)
            {
                const glm::vec4& p = pixels[size_t(y) * w + x];
                row[x * 4u + 0u] = glm::packHalf1x16(p.r);
                row[x * 4u + 1u] = glm::packHalf1x16(p.g);
                row[x * 4u + 2u] = glm::packHalf1x16(p.b);
                row[x * 4u + 3u] = glm::packHalf1x16(p.a);
            }
        }
        frame.AddPass(
            (std::string("Upload.") + name).c_str(), PassPhase::kDefault,
            [rgTex](RenderGraph::RGPassBuilder& p) { p.Write(rgTex, RenderGraph::RGTextureWrite::CopyDst); },
            [staging, rgTex, w, h, rowPitch](RenderGraph::RGContext& ctx) {
                ctx.Cmd->CopyBufferToTextureSubresource(staging.Buffer, ctx.GetTexture(rgTex), 0u, 0u, w, h,
                                                        staging.Offset, rowPitch, 1u, 0u, 0u, 0u,
                                                        ResourceState::CopyDest);
            });
    }
    return rgTex;
}

RenderGraph::RGTexture UploadR32f(RenderGraph::RGFrame& frame, IDevice& device, const char* name, uint32_t w,
                                  uint32_t h, const std::vector<float>& values)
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
        frame.AddPass(
            (std::string("Upload.") + name).c_str(), PassPhase::kDefault,
            [rgTex](RenderGraph::RGPassBuilder& p) { p.Write(rgTex, RenderGraph::RGTextureWrite::CopyDst); },
            [staging, rgTex, w, h, rowPitch](RenderGraph::RGContext& ctx) {
                ctx.Cmd->CopyBufferToTextureSubresource(staging.Buffer, ctx.GetTexture(rgTex), 0u, 0u, w, h,
                                                        staging.Offset, rowPitch, 1u, 0u, 0u, 0u,
                                                        ResourceState::CopyDest);
            });
    }
    return rgTex;
}

RenderGraph::RGTexture UploadR32u(RenderGraph::RGFrame& frame, IDevice& device, const char* name, uint32_t w,
                                  uint32_t h, const std::vector<uint32_t>& values)
{
    TextureDesc desc{};
    desc.width = w;
    desc.height = h;
    desc.depth = desc.mipLevels = desc.arrayLayers = desc.sampleCount = 1u;
    desc.format = static_cast<uint32_t>(TextureFormat::R32_UINT);
    desc.usage = static_cast<uint32_t>(TextureUsage::TransferDst | TextureUsage::ShaderResource);
    const auto rgTex = frame.CreateTexture(name, desc);

    const size_t rowAlign = std::max<size_t>(4u, device.GetCapabilities().textureCopyRowPitchAlignment);
    const size_t srcRowBytes = size_t(w) * sizeof(uint32_t);
    const size_t rowPitch = ((srcRowBytes + rowAlign - 1u) / rowAlign) * rowAlign;
    const auto staging = frame.AllocUpload(rowPitch * h, std::max<uint64_t>(rowAlign, 16u));
    if (staging.Valid())
    {
        auto* base = static_cast<uint8_t*>(staging.Ptr);
        for (uint32_t y = 0; y < h; ++y)
            std::memcpy(base + size_t(y) * rowPitch, values.data() + size_t(y) * w, srcRowBytes);
        frame.AddPass(
            (std::string("Upload.") + name).c_str(), PassPhase::kDefault,
            [rgTex](RenderGraph::RGPassBuilder& p) { p.Write(rgTex, RenderGraph::RGTextureWrite::CopyDst); },
            [staging, rgTex, w, h, rowPitch](RenderGraph::RGContext& ctx) {
                ctx.Cmd->CopyBufferToTextureSubresource(staging.Buffer, ctx.GetTexture(rgTex), 0u, 0u, w, h,
                                                        staging.Offset, rowPitch, 1u, 0u, 0u, 0u,
                                                        ResourceState::CopyDest);
            });
    }
    return rgTex;
}

std::vector<glm::vec4> UnpackRgba16f(const ViewReadbackResult& rb)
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

std::vector<glm::vec4> RunSurfaceBlendGpu(IDevice& device, uint32_t size, float halfExtentMeters,
                                          const std::vector<glm::vec4>& color,
                                          const std::vector<float>& depth,
                                          const std::vector<uint32_t>& ids,
                                          const SurfaceBlendSettings& settings,
                                          float cameraZ = -5.0f,
                                          Mathematics::Vector3 renderOriginWorld = Mathematics::Vector3(0.0f, 0.0f, 0.0f))
{
    const glm::mat4 viewMat = glm::lookAtLH(glm::vec3(0.0f, 0.0f, cameraZ), glm::vec3(0.0f, 0.0f, 0.0f),
                                            glm::vec3(0.0f, 1.0f, 0.0f));
    const glm::mat4 projMat = MakeOrthoReverseZLH(halfExtentMeters, 0.5f, 50.0f);
    const Mathematics::Matrix4x4 invViewProj = Mathematics::Inverse(Mathematics::Matrix4x4(projMat * viewMat));

    RenderGraph::RGResourcePool persistent(&device);
    RenderGraph::RGTransientPool transient(&device);
    RenderGraph::RGUploadRing ring(&device, 2, 2 * 1024 * 1024);
    RenderGraph::RGFrame frame(&device, &persistent, &transient, &ring);

    SurfaceBlendFeature feature;
    frame.BeginFrame(1u);
    const auto colorRg = UploadRgba16f(frame, device, "SbColor", size, size, color);
    const auto depthRg = UploadR32f(frame, device, "SbDepth", size, size, depth);
    const auto idRg = UploadR32u(frame, device, "SbId", size, size, ids);

    const auto outRg = feature.DeclareResolvePass(
        frame, device, colorRg, depthRg, idRg, size, size, invViewProj,
        renderOriginWorld, 1.0f, 0.0f, settings);
    EXPECT_TRUE(feature.IsReady()) << "surface_blend_resolve.shaderpkg failed to load";
    EXPECT_TRUE(outRg.IsValid());

    auto ticket = RequestTextureReadbackRG(&device, frame, outRg, "SbReadback");
    EXPECT_NE(ticket, nullptr);

    frame.Execute();
    OnFrameSubmittedReadbacksRG(frame, frame.SubmissionToken());
    device.WaitForIdle();

    ViewReadbackResult rb{};
    EXPECT_TRUE(ticket->TryGet(rb));
    return UnpackRgba16f(rb);
}

} // namespace

TEST(SurfaceBlendTests, PackUnpackAndSymmetricSmallerPresetPrecedence)
{
    SurfaceBlendSettings settings{};
    settings.PresetRadiusMeters = {0.0f, 0.12f, 0.28f, 0.55f, 1.00f};

    const uint32_t smallA = PackSurfaceBlendId(101u, Components::SurfaceBlendPreset::Small, 0x01u, 0.0f);
    const uint32_t xlB = PackSurfaceBlendId(202u, Components::SurfaceBlendPreset::ExtraLarge, 0x01u, 0.0f);
    const uint32_t noneC = PackSurfaceBlendId(303u, Components::SurfaceBlendPreset::None, 0x01u, 0.0f);
    const uint32_t customD = PackSurfaceBlendId(404u, Components::SurfaceBlendPreset::Medium, 0x01u, 0.40f);
    const uint32_t exclE = PackSurfaceBlendId(505u, Components::SurfaceBlendPreset::Large, 0x02u, 0.0f);

    EXPECT_EQ(UnpackSurfaceBlendId(smallA), 101u);
    EXPECT_EQ(UnpackSurfaceBlendPreset(smallA), Components::SurfaceBlendPreset::Small);
    EXPECT_EQ(UnpackSurfaceBlendGroupMask(smallA), 0x01u);
    EXPECT_FLOAT_EQ(UnpackSurfaceBlendCustomRadius(smallA), 0.0f);
    EXPECT_NEAR(UnpackSurfaceBlendCustomRadius(customD), 0.40f, 0.05f);

    // Smaller preset wins symmetrically on both sides of the seam.
    EXPECT_FLOAT_EQ(ResolvePairBlendRadiusMeters(smallA, xlB, settings), 0.12f);
    EXPECT_FLOAT_EQ(ResolvePairBlendRadiusMeters(xlB, smallA, settings), 0.12f);

    // None suppresses blending symmetrically on both sides.
    EXPECT_FLOAT_EQ(ResolvePairBlendRadiusMeters(noneC, xlB, settings), 0.0f);
    EXPECT_FLOAT_EQ(ResolvePairBlendRadiusMeters(xlB, noneC, settings), 0.0f);

    // Identical SurfaceId never self-blends.
    EXPECT_FALSE(CanSurfaceBlendPairInteract(smallA, smallA));

    // Disjoint blend group masks never interact.
    EXPECT_FALSE(CanSurfaceBlendPairInteract(smallA, exclE));
    EXPECT_FLOAT_EQ(ResolvePairBlendRadiusMeters(smallA, exclE, settings), 0.0f);
}

TEST(SurfaceBlendTests, AutoBlendPlacedAssetsOnTerrainDefaultsAndCategories)
{
    const SurfaceBlendSettings defaults{};
    EXPECT_TRUE(defaults.Enabled);
    EXPECT_TRUE(defaults.AutoBlendPlacedAssetsOnTerrain);
    EXPECT_EQ(defaults.AutoTerrainPreset, Components::SurfaceBlendPreset::Large);
    EXPECT_EQ(defaults.AutoLargeAssetPreset, Components::SurfaceBlendPreset::Medium);
    EXPECT_EQ(defaults.AutoSmallPropPreset, Components::SurfaceBlendPreset::Small);
    EXPECT_TRUE(defaults.ExcludeCharactersAndDynamicActors);

    // Terrain gets Large; rock/boulder/tree gets Medium; small prop gets Small; skinned character excluded.
    AutoBlendEntityHints terrainHints{.IsTerrain = true};
    const auto rTerrain = ResolveEntitySurfaceBlend(nullptr, terrainHints, defaults, true);
    EXPECT_EQ(rTerrain.Preset, Components::SurfaceBlendPreset::Large);
    EXPECT_EQ(rTerrain.EffectiveGroupMask, Components::SurfaceBlend::kTerrainGroupMask);

    AutoBlendEntityHints rockHints{.WorldBoundingRadiusMeters = 1.5f};
    const auto rRock = ResolveEntitySurfaceBlend(nullptr, rockHints, defaults, true);
    EXPECT_EQ(rRock.Preset, Components::SurfaceBlendPreset::Medium);

    AutoBlendEntityHints treeHints{.IsTreeOrFoliage = true, .WorldBoundingRadiusMeters = 0.4f};
    const auto rTree = ResolveEntitySurfaceBlend(nullptr, treeHints, defaults, true);
    EXPECT_EQ(rTree.Preset, Components::SurfaceBlendPreset::Medium);

    AutoBlendEntityHints propHints{.WorldBoundingRadiusMeters = 0.25f};
    const auto rProp = ResolveEntitySurfaceBlend(nullptr, propHints, defaults, true);
    EXPECT_EQ(rProp.Preset, Components::SurfaceBlendPreset::Small);

    AutoBlendEntityHints charHints{.IsSkinnedOrCharacter = true, .WorldBoundingRadiusMeters = 1.2f};
    const auto rChar = ResolveEntitySurfaceBlend(nullptr, charHints, defaults, true);
    EXPECT_EQ(rChar.Preset, Components::SurfaceBlendPreset::None);
    EXPECT_EQ(rChar.EffectiveGroupMask, 0u);

    // Explicit SurfaceBlend component overrides Auto-Blend (including explicit opt-out).
    Components::SurfaceBlend optOut{};
    optOut.Enabled = false;
    const auto rOptOut = ResolveEntitySurfaceBlend(&optOut, rockHints, defaults, true);
    EXPECT_EQ(rOptOut.Preset, Components::SurfaceBlendPreset::None);

    // Turning Auto-Blend off disables automatic terrain defaults while leaving explicit components active.
    SurfaceBlendSettings manual = defaults;
    manual.AutoBlendPlacedAssetsOnTerrain = false;
    const auto rManualRock = ResolveEntitySurfaceBlend(nullptr, rockHints, manual, true);
    EXPECT_EQ(rManualRock.Preset, Components::SurfaceBlendPreset::None);
}

TEST(SurfaceBlendTests, SystemExtractsMultipleOverlappingTerrainsAndAutoBlendEntities)
{
    ECS::World world;
    const auto t1 = world.Create(Components::Terrain{}, Components::WorldTransform{}).GetHandle();
    const auto t2 = world.Create(Components::Terrain{}, Components::WorldTransform{}).GetHandle();

    Components::MeshGPUData rockGpu{};
    rockGpu.instanceIndex = 2u;
    Components::LocalBounds rockBounds{};
    rockBounds.Box.halfExtents = Mathematics::Vector3(1.2f, 1.2f, 1.2f);
    world.Create(Components::MeshRenderer{}, rockGpu, rockBounds, Components::WorldTransform{});

    Components::MeshGPUData pebbleGpu{};
    pebbleGpu.instanceIndex = 4u;
    Components::LocalBounds pebbleBounds{};
    pebbleBounds.Box.halfExtents = Mathematics::Vector3(0.12f, 0.12f, 0.12f);
    world.Create(Components::MeshRenderer{}, pebbleGpu, pebbleBounds, Components::WorldTransform{});

    Components::MeshGPUData heroGpu{};
    heroGpu.instanceIndex = 6u;
    world.Create(Components::MeshRenderer{}, heroGpu, Components::SkinnedMeshRenderer{}, Components::WorldTransform{});

    const SurfaceBlendSettings settings{};
    const SurfaceBlendWorldState state = SurfaceBlendSystem::ResolveWorld(world, settings);

    EXPECT_TRUE(state.HasTerrain);
    EXPECT_EQ(state.TerrainEntityCount, 2u);
    ASSERT_NE(state.TerrainPackedIds.Find(t1.Bits()), nullptr);
    ASSERT_NE(state.TerrainPackedIds.Find(t2.Bits()), nullptr);
    EXPECT_NE(UnpackSurfaceBlendId(*state.TerrainPackedIds.Find(t1.Bits())),
              UnpackSurfaceBlendId(*state.TerrainPackedIds.Find(t2.Bits())));

    ASSERT_GT(state.InstancePackedIds.size(), 6u);
    EXPECT_EQ(UnpackSurfaceBlendPreset(state.InstancePackedIds[2u]), Components::SurfaceBlendPreset::Medium);
    EXPECT_EQ(UnpackSurfaceBlendPreset(state.InstancePackedIds[4u]), Components::SurfaceBlendPreset::Small);
    EXPECT_EQ(UnpackSurfaceBlendPreset(state.InstancePackedIds[6u]), Components::SurfaceBlendPreset::None);
}

TEST(SurfaceBlendTests, ProjectSettingsJsonRoundTripPreservesAllFields)
{
    SurfaceBlendProjectSettings src{};
    src.Settings.Enabled = true;
    src.Settings.BlendStrength = 0.85f;
    src.Settings.BlendAllMeshesByDefault = true;
    src.Settings.AutoBlendPlacedAssetsOnTerrain = false;
    src.Settings.AutoTerrainPreset = Components::SurfaceBlendPreset::ExtraLarge;
    src.Settings.AutoLargeAssetPreset = Components::SurfaceBlendPreset::Large;
    src.Settings.AutoSmallPropPreset = Components::SurfaceBlendPreset::Small;
    src.Settings.PresetRadiusMeters = {0.0f, 0.10f, 0.30f, 0.65f, 1.25f};
    src.Settings.NoiseAmplitude = 0.55f;
    src.Settings.NoiseScale = 6.5f;
    src.Settings.UseWorldSpaceNoise = false;
    src.Settings.DitheredBlend = true;
    src.Settings.Quality = Components::SurfaceBlendQuality::High;
    src.Settings.DebugMode = Components::SurfaceBlendDebugMode::SplitCompare;
    src.Settings.SplitPosition = 0.35f;

    nlohmann::json rendering = nlohmann::json::object();
    src.WriteTo(rendering);
    const SurfaceBlendProjectSettings dst = SurfaceBlendProjectSettings::ReadFrom(rendering);

    EXPECT_EQ(dst.Settings.Enabled, src.Settings.Enabled);
    EXPECT_NEAR(dst.Settings.BlendStrength, src.Settings.BlendStrength, 1e-4f);
    EXPECT_EQ(dst.Settings.BlendAllMeshesByDefault, src.Settings.BlendAllMeshesByDefault);
    EXPECT_EQ(dst.Settings.AutoBlendPlacedAssetsOnTerrain, src.Settings.AutoBlendPlacedAssetsOnTerrain);
    EXPECT_EQ(dst.Settings.AutoTerrainPreset, src.Settings.AutoTerrainPreset);
    EXPECT_EQ(dst.Settings.AutoLargeAssetPreset, src.Settings.AutoLargeAssetPreset);
    EXPECT_NEAR(dst.Settings.PresetRadiusMeters[4], 1.25f, 1e-4f);
    EXPECT_NEAR(dst.Settings.NoiseAmplitude, 0.55f, 1e-4f);
    EXPECT_NEAR(dst.Settings.NoiseScale, 6.5f, 1e-4f);
    EXPECT_EQ(dst.Settings.UseWorldSpaceNoise, false);
    EXPECT_EQ(dst.Settings.DitheredBlend, true);
    EXPECT_EQ(dst.Settings.Quality, Components::SurfaceBlendQuality::High);
    EXPECT_EQ(dst.Settings.DebugMode, Components::SurfaceBlendDebugMode::SplitCompare);
    EXPECT_NEAR(dst.Settings.SplitPosition, 0.35f, 1e-4f);
}

TEST(SurfaceBlendGpuTests, MeshToTerrainSeamBlendsSymmetricallyAcrossIntersection)
{
    auto device = CreateVulkanDeviceFast();
    if (!device)
        GTEST_SKIP() << "No headless GPU device available";

    constexpr uint32_t kSize = 64u;
    constexpr float kHalfExtent = 1.0f; // 2m across 64px => ~0.03125 m/px
    const float planeDepth = RawOrthoDepthForViewZ(5.0f, 0.5f, 50.0f);

    std::vector<glm::vec4> color(size_t(kSize) * kSize);
    std::vector<float> depth(size_t(kSize) * kSize, planeDepth);
    std::vector<uint32_t> ids(size_t(kSize) * kSize);

    const uint32_t rockId = PackSurfaceBlendId(11u, Components::SurfaceBlendPreset::Medium, 0x01u);
    const uint32_t terrainId = PackSurfaceBlendId(22u, Components::SurfaceBlendPreset::Medium, 0x01u);

    for (uint32_t y = 0; y < kSize; ++y)
    {
        for (uint32_t x = 0; x < kSize; ++x)
        {
            const bool isRock = x < (kSize / 2u);
            color[size_t(y) * kSize + x] = isRock ? glm::vec4(1.0f, 0.0f, 0.0f, 1.0f)
                                                  : glm::vec4(0.0f, 1.0f, 0.0f, 1.0f);
            ids[size_t(y) * kSize + x] = isRock ? rockId : terrainId;
        }
    }

    SurfaceBlendSettings settings{};
    settings.Enabled = true;
    settings.BlendStrength = 1.0f;
    settings.NoiseAmplitude = 0.0f; // Deterministic check of symmetric falloff
    settings.Quality = Components::SurfaceBlendQuality::High;

    const auto out = RunSurfaceBlendGpu(*device, kSize, kHalfExtent, color, depth, ids, settings);

    // Right across the seam (x = 31 on rock, x = 32 on terrain): both blend significantly toward each other.
    const glm::vec4 rockEdge = out[32u * kSize + 31u];
    const glm::vec4 terrainEdge = out[32u * kSize + 32u];
    EXPECT_GT(rockEdge.g, 0.25f) << "Rock edge must blend terrain green across the seam";
    EXPECT_GT(terrainEdge.r, 0.25f) << "Terrain edge must blend rock red across the seam";
    EXPECT_NEAR(rockEdge.g, terrainEdge.r, 0.12f) << "Blending must be symmetric across the seam";

    // Far from the seam (x = 4 and x = 60, ~0.87m away > 0.28m Medium radius): untouched pure colors.
    const glm::vec4 rockInterior = out[32u * kSize + 4u];
    const glm::vec4 terrainInterior = out[32u * kSize + 60u];
    EXPECT_NEAR(rockInterior.r, 1.0f, 1e-3f);
    EXPECT_NEAR(rockInterior.g, 0.0f, 1e-3f);
    EXPECT_NEAR(terrainInterior.r, 0.0f, 1e-3f);
    EXPECT_NEAR(terrainInterior.g, 1.0f, 1e-3f);

    device->Shutdown();
}

TEST(SurfaceBlendGpuTests, AntiHaloDepthRejectionPreventsForegroundSilhouetteBleed)
{
    auto device = CreateVulkanDeviceFast();
    if (!device)
        GTEST_SKIP() << "No headless GPU device available";

    constexpr uint32_t kSize = 64u;
    constexpr float kHalfExtent = 1.0f;
    const float nearDepth = RawOrthoDepthForViewZ(2.0f, 0.5f, 50.0f);  // foreground rock at 2m
    const float farDepth = RawOrthoDepthForViewZ(12.0f, 0.5f, 50.0f);  // background wall at 12m (10m behind!)

    std::vector<glm::vec4> color(size_t(kSize) * kSize);
    std::vector<float> depth(size_t(kSize) * kSize);
    std::vector<uint32_t> ids(size_t(kSize) * kSize);

    const uint32_t fgId = PackSurfaceBlendId(31u, Components::SurfaceBlendPreset::ExtraLarge, 0x01u);
    const uint32_t bgId = PackSurfaceBlendId(42u, Components::SurfaceBlendPreset::ExtraLarge, 0x01u);

    for (uint32_t y = 0; y < kSize; ++y)
    {
        for (uint32_t x = 0; x < kSize; ++x)
        {
            const bool isFg = x < (kSize / 2u);
            color[size_t(y) * kSize + x] = isFg ? glm::vec4(1.0f, 0.0f, 0.0f, 1.0f)
                                                : glm::vec4(0.0f, 0.0f, 1.0f, 1.0f);
            depth[size_t(y) * kSize + x] = isFg ? nearDepth : farDepth;
            ids[size_t(y) * kSize + x] = isFg ? fgId : bgId;
        }
    }

    SurfaceBlendSettings settings{};
    settings.Enabled = true;
    settings.BlendStrength = 1.0f;
    settings.NoiseAmplitude = 0.0f;
    settings.Quality = Components::SurfaceBlendQuality::High;

    const auto out = RunSurfaceBlendGpu(*device, kSize, kHalfExtent, color, depth, ids, settings);

    // Zero silhouette haloing on either side of the 10m depth jump.
    const glm::vec4 fgEdge = out[32u * kSize + 31u];
    const glm::vec4 bgEdge = out[32u * kSize + 32u];
    EXPECT_NEAR(fgEdge.r, 1.0f, 1e-3f);
    EXPECT_NEAR(fgEdge.b, 0.0f, 1e-3f) << "Foreground silhouette must not bleed distant background";
    EXPECT_NEAR(bgEdge.r, 0.0f, 1e-3f) << "Distant background must not receive foreground halo";
    EXPECT_NEAR(bgEdge.b, 1.0f, 1e-3f);

    device->Shutdown();
}

TEST(SurfaceBlendGpuTests, SmallerPresetOverlapPrecedenceAndGroupExclusion)
{
    auto device = CreateVulkanDeviceFast();
    if (!device)
        GTEST_SKIP() << "No headless GPU device available";

    constexpr uint32_t kSize = 64u;
    constexpr float kHalfExtent = 1.0f; // 0.03125 m/px
    const float planeDepth = RawOrthoDepthForViewZ(5.0f, 0.5f, 50.0f);

    std::vector<glm::vec4> color(size_t(kSize) * kSize);
    std::vector<float> depth(size_t(kSize) * kSize, planeDepth);
    std::vector<uint32_t> ids(size_t(kSize) * kSize);

    // Left: Small (0.12m => ~3.8 px); Right: ExtraLarge (1.00m => ~32 px).
    const uint32_t smallId = PackSurfaceBlendId(51u, Components::SurfaceBlendPreset::Small, 0x01u);
    const uint32_t xlId = PackSurfaceBlendId(52u, Components::SurfaceBlendPreset::ExtraLarge, 0x01u);

    for (uint32_t y = 0; y < kSize; ++y)
    {
        for (uint32_t x = 0; x < kSize; ++x)
        {
            const bool isLeft = x < 32u;
            color[size_t(y) * kSize + x] = isLeft ? glm::vec4(1.0f, 0.0f, 0.0f, 1.0f)
                                                  : glm::vec4(0.0f, 1.0f, 0.0f, 1.0f);
            ids[size_t(y) * kSize + x] = isLeft ? smallId : xlId;
        }
    }

    SurfaceBlendSettings settings{};
    settings.Enabled = true;
    settings.BlendStrength = 1.0f;
    settings.NoiseAmplitude = 0.0f;
    settings.Quality = Components::SurfaceBlendQuality::High;

    const auto out = RunSurfaceBlendGpu(*device, kSize, kHalfExtent, color, depth, ids, settings);

    // At x = 32 (on XL right beside Small, ~0.03m from seam < 0.12m): blends symmetrically.
    EXPECT_GT(out[32u * kSize + 32u].r, 0.15f);
    // At x = 44 (12 px = 0.375m into XL: well inside XL's 1.00m radius, outside Small's 0.12m radius!):
    // Smaller preset MUST win on the XL side too => zero red bleed!
    EXPECT_NEAR(out[32u * kSize + 44u].r, 0.0f, 1e-3f)
        << "ExtraLarge surface must be clamped to Small partner's radius across the seam";

    // Disjoint group masks (e.g. character 0x02 vs floor 0x01) produce zero blend right at the seam.
    const uint32_t charId = PackSurfaceBlendId(61u, Components::SurfaceBlendPreset::Large, 0x02u);
    for (uint32_t y = 0; y < kSize; ++y)
        for (uint32_t x = 0; x < 32u; ++x)
            ids[size_t(y) * kSize + x] = charId;

    const auto outExcluded = RunSurfaceBlendGpu(*device, kSize, kHalfExtent, color, depth, ids, settings);
    EXPECT_NEAR(outExcluded[32u * kSize + 31u].g, 0.0f, 1e-3f);
    EXPECT_NEAR(outExcluded[32u * kSize + 32u].r, 0.0f, 1e-3f);

    device->Shutdown();
}

TEST(SurfaceBlendGpuTests, DebugVisualizationModesRenderExpectedPaletteAndSplitCompare)
{
    auto device = CreateVulkanDeviceFast();
    if (!device)
        GTEST_SKIP() << "No headless GPU device available";

    constexpr uint32_t kSize = 64u;
    constexpr float kHalfExtent = 1.0f;
    const float planeDepth = RawOrthoDepthForViewZ(5.0f, 0.5f, 50.0f);

    std::vector<glm::vec4> color(size_t(kSize) * kSize);
    std::vector<float> depth(size_t(kSize) * kSize, planeDepth);
    std::vector<uint32_t> ids(size_t(kSize) * kSize);

    const uint32_t smallId = PackSurfaceBlendId(71u, Components::SurfaceBlendPreset::Small, 0x01u);
    const uint32_t largeId = PackSurfaceBlendId(72u, Components::SurfaceBlendPreset::Large, 0x01u);

    for (uint32_t y = 0; y < kSize; ++y)
    {
        for (uint32_t x = 0; x < kSize; ++x)
        {
            const bool isLeft = x < 32u;
            color[size_t(y) * kSize + x] = isLeft ? glm::vec4(1.0f, 0.0f, 0.0f, 1.0f)
                                                  : glm::vec4(0.0f, 1.0f, 0.0f, 1.0f);
            ids[size_t(y) * kSize + x] = isLeft ? smallId : largeId;
        }
    }

    // 1. Preset + Seam Map: Small=green on left interior, Large=blue on right interior, bright white at seam.
    SurfaceBlendSettings settings{};
    settings.Enabled = true;
    settings.NoiseAmplitude = 0.0f;
    settings.Quality = Components::SurfaceBlendQuality::High;
    settings.DebugMode = Components::SurfaceBlendDebugMode::PresetAndSeamMap;

    const auto presetMap = RunSurfaceBlendGpu(*device, kSize, kHalfExtent, color, depth, ids, settings);
    const glm::vec4 smallInterior = presetMap[32u * kSize + 4u];
    const glm::vec4 largeInterior = presetMap[32u * kSize + 60u];
    const glm::vec4 activeSeam = presetMap[32u * kSize + 31u];
    EXPECT_GT(smallInterior.g, 0.7f);
    EXPECT_LT(smallInterior.r, 0.25f);
    EXPECT_GT(largeInterior.b, 0.7f);
    EXPECT_LT(largeInterior.r, 0.25f);
    EXPECT_GT(activeSeam.r, 0.55f);
    EXPECT_GT(activeSeam.g, 0.75f);
    EXPECT_GT(activeSeam.b, 0.55f);

    // 2. Seam Weight Heatmap: bright hot signal at seam, dark far from seam.
    settings.DebugMode = Components::SurfaceBlendDebugMode::SeamWeightHeatmap;
    const auto heatmap = RunSurfaceBlendGpu(*device, kSize, kHalfExtent, color, depth, ids, settings);
    const float seamLuma = heatmap[32u * kSize + 31u].r + heatmap[32u * kSize + 31u].g + heatmap[32u * kSize + 31u].b;
    const float farLuma = heatmap[32u * kSize + 4u].r + heatmap[32u * kSize + 4u].g + heatmap[32u * kSize + 4u].b;
    EXPECT_GT(seamLuma, farLuma + 0.5f);

    // 3. Split Compare: vertical seam shifted to x=20 (left of split x=32 -> blended) and x=44 (right -> unblended).
    for (uint32_t y = 0; y < kSize; ++y)
    {
        for (uint32_t x = 0; x < kSize; ++x)
        {
            const bool band = (x < 20u) || (x >= 44u);
            color[size_t(y) * kSize + x] = band ? glm::vec4(1.0f, 0.0f, 0.0f, 1.0f)
                                                : glm::vec4(0.0f, 1.0f, 0.0f, 1.0f);
            ids[size_t(y) * kSize + x] = band ? smallId : largeId;
        }
    }
    settings.DebugMode = Components::SurfaceBlendDebugMode::SplitCompare;
    settings.SplitPosition = 0.5f;
    const auto split = RunSurfaceBlendGpu(*device, kSize, kHalfExtent, color, depth, ids, settings);
    EXPECT_GT(split[32u * kSize + 19u].g, 0.15f) << "Left of split divider must show blended ON result";
    EXPECT_NEAR(split[32u * kSize + 44u].g, 0.0f, 1e-3f) << "Right of split divider must show unblended OFF result";
    EXPECT_GT(split[32u * kSize + 32u].r, 0.9f) << "Split divider line must be visible";

    device->Shutdown();
}

TEST(SurfaceBlendGpuTests, RenderPipelineReadWorldPassViewStateMirrorsSurfaceBlendGate)
{
    RenderServices services;
    const auto camId = services.Views().AllocateCamera("SbGateCam");
    const auto viewId = services.Views().AllocateView("SbGateView", camId);
    services.Views().SetViewWorldId(viewId, 99u);

    auto& feature = services.EnsureFeature<SurfaceBlendFeature>();
    const auto views = services.Views().GetViews();
    ASSERT_FALSE(views.empty());

    // Without terrain or explicit SurfaceBlend entities (and BlendAllMeshesByDefault == false),
    // SurfaceBlend stays inactive so non-terrain worlds pay zero MRT overhead.
    const auto idle = P::Nodes::ReadWorldPassViewState(services, views.front(), MaterialKeyword::None, false);
    EXPECT_FALSE(idle.SurfaceBlend);

    // Syncing a world with Terrain automatically engages Auto-Blend Placed Assets on Terrain!
    SurfaceBlendWorldState terrainWorld{};
    terrainWorld.HasTerrain = true;
    terrainWorld.HasActiveBlendEntities = true;
    feature.SyncWorldState(99u, terrainWorld);

    const auto active = P::Nodes::ReadWorldPassViewState(services, views.front(), MaterialKeyword::None, false);
    EXPECT_TRUE(active.SurfaceBlend);
}

TEST(SurfaceBlendGpuTests, SmoothModeHasZeroStippleVarianceAlongStraightSeam)
{
    auto device = CreateVulkanDeviceFast();
    if (!device)
        GTEST_SKIP() << "No headless GPU device available";

    constexpr uint32_t kSize = 128u;
    constexpr float kHalfExtent = 1.6f; // 0.025 m/px -> Large 0.65 m radius = 26 px
    const float planeDepth = RawOrthoDepthForViewZ(5.0f, 0.5f, 50.0f);

    const uint32_t terrainId = PackSurfaceBlendId(10u, Components::SurfaceBlendPreset::Large, 0x01u, 0.0f);
    const uint32_t rockId = PackSurfaceBlendId(20u, Components::SurfaceBlendPreset::Large, 0x01u, 0.0f);

    std::vector<glm::vec4> color(kSize * kSize);
    std::vector<float> depth(kSize * kSize, planeDepth);
    std::vector<uint32_t> ids(kSize * kSize);
    for (uint32_t y = 0; y < kSize; ++y)
    {
        for (uint32_t x = 0; x < kSize; ++x)
        {
            const bool left = (x < kSize / 2u);
            color[size_t(y) * kSize + x] =
                left ? glm::vec4(0.15f, 0.45f, 0.12f, 1.0f) : glm::vec4(0.60f, 0.60f, 0.60f, 1.0f);
            ids[size_t(y) * kSize + x] = left ? terrainId : rockId;
        }
    }

    SurfaceBlendSettings settings{};
    settings.Enabled = true;
    settings.BlendStrength = 1.0f;
    settings.NoiseAmplitude = 0.0f;
    settings.DitheredBlend = false;
    settings.Quality = Components::SurfaceBlendQuality::Medium;
    settings.PresetRadiusMeters = {0.0f, 0.12f, 0.30f, 0.65f, 1.00f};

    const auto out = RunSurfaceBlendGpu(*device, kSize, kHalfExtent, color, depth, ids, settings);

    // Column x = 52 sits 12 px (0.30 m) from the straight vertical seam inside the 0.65 m Large blend halo.
    // With DitheredBlend == false and zero noise, every pixel along this parallel line has identical 3D
    // distance to the seam and MUST NOT exhibit cross-hatched IGN stippling.
    const uint32_t colX = 52u;
    float maxAdjDiff = 0.0f;
    float sumRed = 0.0f;
    int count = 0;
    for (uint32_t y = 24u; y <= 104u; ++y)
    {
        const float r = out[size_t(y) * kSize + colX].r;
        sumRed += r;
        ++count;
        if (y > 24u)
        {
            const float prevR = out[size_t(y - 1u) * kSize + colX].r;
            maxAdjDiff = std::max(maxAdjDiff, std::abs(r - prevR));
        }
    }
    const float avgRed = sumRed / static_cast<float>(count);
    EXPECT_GT(avgRed, 0.18f) << "Column inside blend radius must actively blend toward rock";
    EXPECT_LT(maxAdjDiff, 0.01f)
        << "Smooth mode (DitheredBlend=false) must not produce cross-hatched IGN stipple along a uniform seam";

    device->Shutdown();
}

TEST(SurfaceBlendGpuTests, WorldSpaceNoiseIsInvariantAcrossCameraMotion)
{
    auto device = CreateVulkanDeviceFast();
    if (!device)
        GTEST_SKIP() << "No headless GPU device available";

    constexpr uint32_t kSize = 64u;
    constexpr float kHalfExtent = 1.0f;
    // Plane sits at world z = 0.0. Move camera from z = -5.0 to z = -11.0 (both in sector (0,0,0),
    // so renderOriginWorld stays (0,0,0) and reconstructed worldPosAbs must stay identical).
    const float depthCamA = RawOrthoDepthForViewZ(5.0f, 0.5f, 50.0f);
    const float depthCamB = RawOrthoDepthForViewZ(11.0f, 0.5f, 50.0f);

    const uint32_t terrainId = PackSurfaceBlendId(11u, Components::SurfaceBlendPreset::Large, 0x01u, 0.0f);
    const uint32_t rockId = PackSurfaceBlendId(22u, Components::SurfaceBlendPreset::Large, 0x01u, 0.0f);

    std::vector<glm::vec4> color(kSize * kSize);
    std::vector<float> depthA(kSize * kSize, depthCamA);
    std::vector<float> depthB(kSize * kSize, depthCamB);
    std::vector<uint32_t> ids(kSize * kSize);
    for (uint32_t y = 0; y < kSize; ++y)
    {
        for (uint32_t x = 0; x < kSize; ++x)
        {
            const bool left = (x < kSize / 2u);
            color[size_t(y) * kSize + x] =
                left ? glm::vec4(0.10f, 0.45f, 0.10f, 1.0f) : glm::vec4(0.70f, 0.65f, 0.60f, 1.0f);
            ids[size_t(y) * kSize + x] = left ? terrainId : rockId;
        }
    }

    SurfaceBlendSettings settings{};
    settings.Enabled = true;
    settings.BlendStrength = 1.0f;
    settings.UseWorldSpaceNoise = true;
    settings.NoiseAmplitude = 0.65f;
    settings.NoiseScale = 4.0f;
    settings.DitheredBlend = false;
    settings.Quality = Components::SurfaceBlendQuality::High;

    const auto outA = RunSurfaceBlendGpu(*device, kSize, kHalfExtent, color, depthA, ids, settings, -5.0f);
    const auto outB = RunSurfaceBlendGpu(*device, kSize, kHalfExtent, color, depthB, ids, settings, -11.0f);

    float maxDiff = 0.0f;
    for (uint32_t y = 8u; y < kSize - 8u; ++y)
    {
        for (uint32_t x = 20u; x < 44u; ++x)
        {
            const glm::vec4& a = outA[size_t(y) * kSize + x];
            const glm::vec4& b = outB[size_t(y) * kSize + x];
            maxDiff = std::max(maxDiff, std::abs(a.r - b.r));
            maxDiff = std::max(maxDiff, std::abs(a.g - b.g));
            maxDiff = std::max(maxDiff, std::abs(a.b - b.b));
        }
    }
    EXPECT_LT(maxDiff, 0.015f)
        << "World-space organic noise on seams must stay world-locked as the camera moves";

    device->Shutdown();
}

TEST(SurfaceBlendGpuTests, CloseUpSeamPreservesWorldSpaceBlendWidthWithoutRadiusClamp)
{
    auto device = CreateVulkanDeviceFast();
    if (!device)
        GTEST_SKIP() << "No headless GPU device available";

    // Large preset radius = 0.55 m. At kHalfExtent = 0.5 m across 256 px (0.00390625 m/px),
    // 0.55 m subtends ~141 px — far beyond the legacy 32 px Medium screen-radius cap.
    constexpr uint32_t kSize = 256u;
    constexpr float kHalfExtentClose = 0.5f;
    constexpr float kHalfExtentFar = 2.0f; // 0.015625 m/px -> 0.55 m subtends ~35 px
    const float planeDepth = RawOrthoDepthForViewZ(5.0f, 0.5f, 50.0f);

    const uint32_t terrainId = PackSurfaceBlendId(10u, Components::SurfaceBlendPreset::Large, 0x01u, 0.0f);
    const uint32_t rockId = PackSurfaceBlendId(20u, Components::SurfaceBlendPreset::Large, 0x01u, 0.0f);

    std::vector<glm::vec4> color(size_t(kSize) * kSize);
    std::vector<float> depth(size_t(kSize) * kSize, planeDepth);
    std::vector<uint32_t> ids(size_t(kSize) * kSize);
    for (uint32_t y = 0; y < kSize; ++y)
    {
        for (uint32_t x = 0; x < kSize; ++x)
        {
            const bool left = (x < kSize / 2u);
            color[size_t(y) * kSize + x] =
                left ? glm::vec4(0.10f, 0.45f, 0.10f, 1.0f) : glm::vec4(0.90f, 0.90f, 0.90f, 1.0f);
            ids[size_t(y) * kSize + x] = left ? terrainId : rockId;
        }
    }

    SurfaceBlendSettings settings{};
    settings.Enabled = true;
    settings.BlendStrength = 1.0f;
    settings.NoiseAmplitude = 0.0f;
    settings.DitheredBlend = false;
    settings.Quality = Components::SurfaceBlendQuality::Medium;
    settings.PresetRadiusMeters = {0.0f, 0.12f, 0.28f, 0.55f, 1.00f};

    const auto outClose = RunSurfaceBlendGpu(*device, kSize, kHalfExtentClose, color, depth, ids, settings);
    const auto outFar = RunSurfaceBlendGpu(*device, kSize, kHalfExtentFar, color, depth, ids, settings);

    // At 0.25 m left of the seam: x = 64 close-up (64 px from x = 128), x = 112 far (16 px from x = 128).
    // Both sit at the same physical distance (0.25 m < 0.55 m) and must show comparable blend weight.
    const float closeRed = outClose[128u * kSize + 64u].r;
    const float farRed = outFar[128u * kSize + 112u].r;
    EXPECT_GT(closeRed, 0.18f)
        << "Close-up pixel 0.25 m (64 px) from a 0.55 m seam must not shrink to unblended color";
    EXPECT_NEAR(closeRed, farRed, 0.05f)
        << "Close-up and far views must agree on blend weight at the same physical distance from the seam";

    // At 0.35 m left of the seam close-up (x = 38, ~90 px from seam): still inside 0.55 m radius.
    EXPECT_GT(outClose[128u * kSize + 38u].r, 0.13f);

    device->Shutdown();
}

TEST(SurfaceBlendTests, GameConfigRoundTripsSurfaceBlendAndRuntimeApplyStripsDebugMode)
{
    const std::filesystem::path tmpDir = std::filesystem::temp_directory_path() / "lucia_sb_gameconfig_test";
    std::error_code ec;
    std::filesystem::create_directories(tmpDir, ec);
    const std::filesystem::path cfgPath = tmpDir / "game.config";

    GameConfig written{};
    written.gameName = "SurfaceBlend Export Probe";
    written.surfaceBlend.Settings.Enabled = false;
    written.surfaceBlend.Settings.BlendStrength = 0.72f;
    written.surfaceBlend.Settings.AutoBlendPlacedAssetsOnTerrain = false;
    written.surfaceBlend.Settings.BlendAllMeshesByDefault = true;
    written.surfaceBlend.Settings.Quality = Components::SurfaceBlendQuality::Ultra;
    written.surfaceBlend.Settings.PresetRadiusMeters[2] = 0.48f;
    written.surfaceBlend.Settings.PresetSoftness[2] = 0.77f;
    written.surfaceBlend.Settings.NoiseAmplitude = 0.55f;
    written.surfaceBlend.Settings.NoiseScale = 6.25f;
    written.surfaceBlend.Settings.UseWorldSpaceNoise = false;
    written.surfaceBlend.Settings.DitheredBlend = true;
    written.surfaceBlend.Settings.DebugMode = Components::SurfaceBlendDebugMode::SeamWeightHeatmap;
    written.surfaceBlend.Settings.SplitPosition = 0.25f;

    ASSERT_TRUE(SaveGameConfig(cfgPath, written));
    const GameConfig loaded = LoadGameConfig(cfgPath);
    const auto& ls = loaded.surfaceBlend.Settings;
    EXPECT_FALSE(ls.Enabled);
    EXPECT_NEAR(ls.BlendStrength, 0.72f, 1e-4f);
    EXPECT_FALSE(ls.AutoBlendPlacedAssetsOnTerrain);
    EXPECT_TRUE(ls.BlendAllMeshesByDefault);
    EXPECT_EQ(ls.Quality, Components::SurfaceBlendQuality::Ultra);
    EXPECT_NEAR(ls.PresetRadiusMeters[2], 0.48f, 1e-4f);
    EXPECT_NEAR(ls.PresetSoftness[2], 0.77f, 1e-4f);
    EXPECT_NEAR(ls.NoiseAmplitude, 0.55f, 1e-4f);
    EXPECT_NEAR(ls.NoiseScale, 6.25f, 1e-4f);
    EXPECT_FALSE(ls.UseWorldSpaceNoise);
    EXPECT_TRUE(ls.DitheredBlend);

    // Player runtime apply must force DebugMode=Off and SplitPosition=0.5 even if a config carried a debug view.
    RenderServices rs;
    loaded.surfaceBlend.ApplyToRuntime(rs);
    const auto applied = rs.EnsureFeature<SurfaceBlendFeature>().GetProjectSettings();
    EXPECT_FALSE(applied.Enabled);
    EXPECT_EQ(applied.Quality, Components::SurfaceBlendQuality::Ultra);
    EXPECT_NEAR(applied.PresetRadiusMeters[2], 0.48f, 1e-4f);
    EXPECT_EQ(applied.DebugMode, Components::SurfaceBlendDebugMode::Off);
    EXPECT_FLOAT_EQ(applied.SplitPosition, 0.5f);

    std::filesystem::remove_all(tmpDir, ec);
}

namespace
{

Mesh MakeTrunkCylinderMesh(float radius, float yMin, float yMax, int segs = 24, int rings = 12)
{
    Mesh mesh{};
    mesh.Name = "TestTrunkCylinder";
    for (int r = 0; r <= rings; ++r)
    {
        const float t = static_cast<float>(r) / static_cast<float>(rings);
        const float y = yMin + (yMax - yMin) * t;
        for (int s = 0; s < segs; ++s)
        {
            const float a = static_cast<float>(s) / static_cast<float>(segs) * 6.283185307f;
            Vertex v{};
            v.Position[0] = std::cos(a) * radius;
            v.Position[1] = y;
            v.Position[2] = std::sin(a) * radius;
            v.Normal[0] = std::cos(a);
            v.Normal[1] = 0.0f;
            v.Normal[2] = std::sin(a);
            v.TexCoords[0] = static_cast<float>(s) / static_cast<float>(segs);
            v.TexCoords[1] = t;
            mesh.Vertices.push_back(v);
        }
    }
    for (int r = 0; r < rings; ++r)
    {
        for (int s = 0; s < segs; ++s)
        {
            const uint32_t nextS = static_cast<uint32_t>((s + 1) % segs);
            const uint32_t a = static_cast<uint32_t>(r * segs + s);
            const uint32_t b = static_cast<uint32_t>(r * segs + nextS);
            const uint32_t c = static_cast<uint32_t>((r + 1) * segs + s);
            const uint32_t d = static_cast<uint32_t>((r + 1) * segs + nextS);
            mesh.Indices.push_back(a);
            mesh.Indices.push_back(c);
            mesh.Indices.push_back(b);
            mesh.Indices.push_back(b);
            mesh.Indices.push_back(c);
            mesh.Indices.push_back(d);
        }
    }
    return mesh;
}

SurfaceBlendBridgeHeightSampler MakeCurvedHillSampler()
{
    return [](float x, float z) -> SurfaceBlendBridgeHeightSample {
        const float h = 10.0f + 1.8f * std::sin(0.35f * x) + 1.2f * std::cos(0.40f * z);
        const float dhdx = 1.8f * 0.35f * std::cos(0.35f * x);
        const float dhdz = -1.2f * 0.40f * std::sin(0.40f * z);
        const float len = std::sqrt(dhdx * dhdx + 1.0f + dhdz * dhdz);
        return {h, Mathematics::Vector3(-dhdx / len, 1.0f / len, -dhdz / len), true};
    };
}

} // namespace

TEST(SurfaceBlendTests, BridgeTracesCurvedTerrainContourAndConformsInnerAndOuterRings)
{
    const auto sampler = MakeCurvedHillSampler();
    const Mesh trunk = MakeTrunkCylinderMesh(0.45f, -1.5f, 6.0f);
    const float trunkX = 2.0f;
    const float trunkZ = -1.5f;
    const float groundY = sampler(trunkX, trunkZ).Height;

    SurfaceBlendBridgeInput input{};
    input.Settings.Profile = Components::SurfaceBlendBridgeProfile::ConcaveFillet;
    input.Settings.Width = 0.80f;
    input.Settings.RiseHeight = 0.45f;
    input.Settings.FilletCurve = 0.50f;
    input.Settings.RadialSegments = 36;
    input.Settings.ProfileRings = 6;
    input.Settings.NoiseAmplitude = 0.0f;
    input.Settings.TerrainSink = 0.02f;
    input.Settings.MeshInset = 0.01f;
    input.SourceMesh = &trunk;
    input.HostWorldMatrix =
        Mathematics::Matrix4x4::FromBasis(Mathematics::Matrix3x3::Identity(),
                                          Mathematics::Vector3(trunkX, groundY, trunkZ));
    input.ContourSeedWorld = Mathematics::Vector3(trunkX, groundY, trunkZ);
    input.SampleSurface = sampler;

    const SurfaceBlendBridgeResult res = GenerateSurfaceBlendBridgeMesh(input);
    ASSERT_TRUE(res.Valid);
    EXPECT_GT(res.MeshTracedSampleCount, 20u);
    EXPECT_NEAR(res.AverageInnerRadiusMeters, 0.44f, 0.06f);
    EXPECT_NEAR(res.AverageOuterRadiusMeters, 1.25f, 0.08f);

    const int rows = input.Settings.ProfileRings + 1;
    const int cols = input.Settings.RadialSegments + 1;
    ASSERT_EQ(res.GeneratedMesh.Vertices.size(), static_cast<size_t>(rows * cols));
    ASSERT_EQ(res.GeneratedMesh.Indices.size(),
              static_cast<size_t>(input.Settings.RadialSegments * input.Settings.ProfileRings * 6));

    for (int i = 0; i < cols; ++i)
    {
        // Outer ring conforms tightly to curved terrain height & normal.
        const Vertex& outerV = res.GeneratedMesh.Vertices[static_cast<size_t>(i * rows + input.Settings.ProfileRings)];
        const float wx = res.OriginWorld.x + outerV.Position[0];
        const float wy = res.OriginWorld.y + outerV.Position[1];
        const float wz = res.OriginWorld.z + outerV.Position[2];
        const auto s = sampler(wx, wz);
        EXPECT_NEAR(wy, s.Height - input.Settings.TerrainSink, 1e-3f);
        const float nDot = outerV.Normal[0] * s.Normal.x + outerV.Normal[1] * s.Normal.y + outerV.Normal[2] * s.Normal.z;
        EXPECT_GT(nDot, 0.90f) << "Outer ring normal must align closely with curved terrain normal";

        // Inner ring climbs by RiseHeight above local curved terrain.
        const Vertex& innerV = res.GeneratedMesh.Vertices[static_cast<size_t>(i * rows + 0)];
        const float iwx = res.OriginWorld.x + innerV.Position[0];
        const float iwy = res.OriginWorld.y + innerV.Position[1];
        const float iwz = res.OriginWorld.z + innerV.Position[2];
        const auto is = sampler(iwx, iwz);
        EXPECT_NEAR(iwy, is.Height + input.Settings.RiseHeight, 1e-3f);
    }

    for (const Vertex& v : res.GeneratedMesh.Vertices)
    {
        const float nLen = std::sqrt(v.Normal[0] * v.Normal[0] + v.Normal[1] * v.Normal[1] + v.Normal[2] * v.Normal[2]);
        const float tLen =
            std::sqrt(v.Tangent[0] * v.Tangent[0] + v.Tangent[1] * v.Tangent[1] + v.Tangent[2] * v.Tangent[2]);
        EXPECT_NEAR(nLen, 1.0f, 1e-3f);
        EXPECT_NEAR(tLen, 1.0f, 1e-3f);
    }
}

TEST(SurfaceBlendTests, BridgeProfilesProduceDistinctValidSilhouettesAndOrganicNoise)
{
    const auto sampler = MakeCurvedHillSampler();
    const Mesh trunk = MakeTrunkCylinderMesh(0.5f, -1.0f, 4.0f);
    const float groundY = sampler(0.0f, 0.0f).Height;

    auto runProfile = [&](Components::SurfaceBlendBridgeProfile profile) {
        SurfaceBlendBridgeInput input{};
        input.Settings.Profile = profile;
        input.Settings.Width = 0.85f;
        input.Settings.RiseHeight = 0.50f;
        input.Settings.FilletCurve = 0.65f;
        input.Settings.RadialSegments = 48;
        input.Settings.ProfileRings = 8;
        input.Settings.NoiseAmplitude = 0.12f;
        input.Settings.ClumpLobes = 5;
        input.SourceMesh = &trunk;
        input.HostWorldMatrix =
            Mathematics::Matrix4x4::FromBasis(Mathematics::Matrix3x3::Identity(),
                                              Mathematics::Vector3(0.0f, groundY, 0.0f));
        input.ContourSeedWorld = Mathematics::Vector3(0.0f, groundY, 0.0f);
        input.SampleSurface = sampler;
        return GenerateSurfaceBlendBridgeMesh(input);
    };

    const auto fillet = runProfile(Components::SurfaceBlendBridgeProfile::ConcaveFillet);
    const auto mound = runProfile(Components::SurfaceBlendBridgeProfile::SoilMound);
    const auto rootCollar = runProfile(Components::SurfaceBlendBridgeProfile::RootCollar);
    const auto rubble = runProfile(Components::SurfaceBlendBridgeProfile::RubbleSkirt);

    ASSERT_TRUE(fillet.Valid && mound.Valid && rootCollar.Valid && rubble.Valid);

    // SoilMound mid-ring must lift higher above terrain than ConcaveFillet.
    const int rows = 9;
    const int midRing = 4;
    double filletMidSum = 0.0;
    double moundMidSum = 0.0;
    float rootMinR = 1e9f;
    float rootMaxR = 0.0f;
    for (int i = 0; i < 48; ++i)
    {
        filletMidSum += fillet.GeneratedMesh.Vertices[static_cast<size_t>(i * rows + midRing)].Position[1];
        moundMidSum += mound.GeneratedMesh.Vertices[static_cast<size_t>(i * rows + midRing)].Position[1];
        const Vertex& rv = rootCollar.GeneratedMesh.Vertices[static_cast<size_t>(i * rows + 8)];
        const float r = std::sqrt(rv.Position[0] * rv.Position[0] + rv.Position[2] * rv.Position[2]);
        rootMinR = std::min(rootMinR, r);
        rootMaxR = std::max(rootMaxR, r);
    }
    EXPECT_GT(moundMidSum / 48.0, filletMidSum / 48.0 + 0.05);
    EXPECT_GT(rootMaxR - rootMinR, 0.25f) << "RootCollar lobes must flare outward organically around the circumference";
}

TEST(SurfaceBlendTests, BridgeExportGlbAndObjProducesValidSelfContainedFiles)
{
    const auto sampler = MakeCurvedHillSampler();
    SurfaceBlendBridgeInput input{};
    input.Settings.Profile = Components::SurfaceBlendBridgeProfile::RootCollar;
    input.Settings.RadialSegments = 24;
    input.Settings.ProfileRings = 4;
    input.SampleSurface = sampler;

    const SurfaceBlendBridgeResult res = GenerateSurfaceBlendBridgeMesh(input);
    ASSERT_TRUE(res.Valid);

    const std::filesystem::path tmpDir = std::filesystem::temp_directory_path() / "lucia_sb_bridge_export_test";
    const std::filesystem::path glbPath = tmpDir / "bridge.glb";
    const std::filesystem::path objPath = tmpDir / "bridge.obj";

    std::string err;
    ASSERT_TRUE(ExportSurfaceBlendBridgeToGlb(res.GeneratedMesh, glbPath, &err)) << err;
    ASSERT_TRUE(ExportSurfaceBlendBridgeToObj(res.GeneratedMesh, objPath, &err)) << err;

    std::ifstream glbIn(glbPath, std::ios::binary);
    ASSERT_TRUE(glbIn.is_open());
    uint32_t header[3]{};
    glbIn.read(reinterpret_cast<char*>(header), sizeof(header));
    EXPECT_EQ(header[0], 0x46546C67u) << "GLB magic must be 'glTF'";
    EXPECT_EQ(header[1], 2u) << "GLB version must be 2";
    EXPECT_EQ(header[2], static_cast<uint32_t>(std::filesystem::file_size(glbPath)));

    std::ifstream objIn(objPath);
    ASSERT_TRUE(objIn.is_open());
    std::string line;
    int vLines = 0;
    int fLines = 0;
    while (std::getline(objIn, line))
    {
        if (line.rfind("v ", 0) == 0)
            ++vLines;
        else if (line.rfind("f ", 0) == 0)
            ++fLines;
    }
    EXPECT_EQ(vLines, static_cast<int>(res.GeneratedMesh.Vertices.size()));
    EXPECT_EQ(fLines, static_cast<int>(res.GeneratedMesh.Indices.size() / 3u));

    std::error_code ec;
    std::filesystem::remove_all(tmpDir, ec);
}

TEST(SurfaceBlendTests, BridgeScriptApiAndRelocationReconformOnCurvedSlope)
{
    ECS::World world;
    const auto sampler = MakeCurvedHillSampler();
    const auto entity = world.Create(Components::Transform{}, Components::WorldTransform{}, Components::LocalBounds{})
                            .GetHandle();

    Rendering::Script::EnableEntityBlendBridge(world, entity, 2, 0.90f, 0.45f, 0.60f);
    Rendering::Script::SetEntityBlendBridgeSubdivision(world, entity, 32, 6);
    Rendering::Script::SetEntityBlendBridgeNoise(world, entity, 0.15f, 3.0f, 6);
    EXPECT_TRUE(Rendering::Script::HasEntityBlendBridge(world, entity));

    // Pose 1 on curved hillside
    auto& wt = *world.GetComponentForWrite<Components::WorldTransform>(entity);
    wt.Position = Mathematics::WorldPosition(1.0, sampler(1.0f, 0.0f).Height, 0.0);
    wt.Basis = Mathematics::Matrix3x3::Identity();
    const auto gen1 = SurfaceBlendBridgeSystem::GenerateBridgeForEntity(world, entity, &sampler);
    ASSERT_TRUE(gen1.Valid);
    EXPECT_NEAR(gen1.OriginWorld.y, sampler(1.0f, 0.0f).Height, 1e-3f);

    // Move entity to a higher ridge point — bridge must re-conform to the new curved terrain elevation!
    wt.Position = Mathematics::WorldPosition(4.5, sampler(4.5f, 0.0f).Height, 0.0);
    const auto gen2 = SurfaceBlendBridgeSystem::GenerateBridgeForEntity(world, entity, &sampler);
    ASSERT_TRUE(gen2.Valid);
    EXPECT_NEAR(gen2.OriginWorld.y, sampler(4.5f, 0.0f).Height, 1e-3f);
    EXPECT_GT(std::abs(gen2.OriginWorld.y - gen1.OriginWorld.y), 0.5f);

    Rendering::Script::DisableEntityBlendBridge(world, entity);
    EXPECT_FALSE(Rendering::Script::HasEntityBlendBridge(world, entity));
}

TEST(SurfaceBlendTests, BridgeConcaveRockClusterNeverCreatesHollowArchOverGap)
{
    // Two separate low boulders offset along +X and -X with a wide open grass gap along +Z / -Z
    // on a steep curved hillside. Ensures the bridge never lifts a hollow rim over the empty +Z/-Z gap
    // and never lifts higher than a low sloping boulder's real wall height.
    const auto sampler = MakeCurvedHillSampler();
    const float groundY = sampler(0.0f, 0.0f).Height;

    Mesh cluster{};
    cluster.Name = "TwoRockCluster";
    auto appendLowRock = [&](float cx, float cz, float radius, float topAboveGround) {
        const uint32_t baseV = static_cast<uint32_t>(cluster.Vertices.size());
        const float localGround = sampler(cx, cz).Height - groundY;
        const int segs = 16;
        const int rings = 6;
        for (int r = 0; r <= rings; ++r)
        {
            const float t = static_cast<float>(r) / static_cast<float>(rings);
            const float ringR = radius * (1.0f - 0.85f * t);
            const float y = (localGround - 0.35f) + (topAboveGround + 0.35f) * t;
            for (int s = 0; s < segs; ++s)
            {
                const float a = static_cast<float>(s) / static_cast<float>(segs) * 6.283185307f;
                Vertex v{};
                v.Position[0] = cx + std::cos(a) * ringR;
                v.Position[1] = y;
                v.Position[2] = cz + std::sin(a) * ringR;
                v.Normal[0] = std::cos(a) * 0.7f;
                v.Normal[1] = 0.71f;
                v.Normal[2] = std::sin(a) * 0.7f;
                cluster.Vertices.push_back(v);
            }
        }
        for (int r = 0; r < rings; ++r)
        {
            for (int s = 0; s < segs; ++s)
            {
                const uint32_t ns = static_cast<uint32_t>((s + 1) % segs);
                const uint32_t a = baseV + static_cast<uint32_t>(r * segs + s);
                const uint32_t b = baseV + static_cast<uint32_t>(r * segs + ns);
                const uint32_t c = baseV + static_cast<uint32_t>((r + 1) * segs + s);
                const uint32_t d = baseV + static_cast<uint32_t>((r + 1) * segs + ns);
                cluster.Indices.insert(cluster.Indices.end(), {a, c, b, b, c, d});
            }
        }
    };
    appendLowRock(-1.6f, 0.0f, 0.55f, 0.22f);
    appendLowRock(1.6f, 0.0f, 0.55f, 0.22f);

    SurfaceBlendBridgeInput input{};
    input.Settings.Profile = Components::SurfaceBlendBridgeProfile::SoilMound;
    input.Settings.Width = 0.75f;
    input.Settings.RiseHeight = 0.60f; // deliberately larger than the 0.22 m low boulder height!
    input.Settings.RadialSegments = 36;
    input.Settings.ProfileRings = 8;
    input.Settings.NoiseAmplitude = 0.08f;
    input.Settings.TerrainSink = 0.04f;
    input.SourceMesh = &cluster;
    input.HostWorldMatrix =
        Mathematics::Matrix4x4::FromBasis(Mathematics::Matrix3x3::Identity(),
                                          Mathematics::Vector3(0.0f, groundY, 0.0f));
    input.ContourSeedWorld = Mathematics::Vector3(0.0f, groundY, 0.0f);
    input.SampleSurface = sampler;

    const SurfaceBlendBridgeResult res = GenerateSurfaceBlendBridgeMesh(input);
    ASSERT_TRUE(res.Valid);

    const int rows = input.Settings.ProfileRings + 1;
    // Check angle ~90 deg (+Z empty grass gap between the two rocks): MUST stay tucked underground (<= terrainY)!
    const int gapBin = input.Settings.RadialSegments / 4; // +Z direction
    for (int j = 0; j < rows; ++j)
    {
        const Vertex& v = res.GeneratedMesh.Vertices[static_cast<size_t>(gapBin * rows + j)];
        const float wx = res.OriginWorld.x + v.Position[0];
        const float wy = res.OriginWorld.y + v.Position[1];
        const float wz = res.OriginWorld.z + v.Position[2];
        const float terrH = sampler(wx, wz).Height;
        EXPECT_LE(wy, terrH + 0.01f) << "Empty concave gap between rocks must never lift into a hollow floating arch";
    }

    // Check EVERY outer-ring vertex conforms tightly at or below terrainY (-TerrainSink) on steep curved slopes.
    for (int i = 0; i <= input.Settings.RadialSegments; ++i)
    {
        const Vertex& outerV = res.GeneratedMesh.Vertices[static_cast<size_t>(i * rows + input.Settings.ProfileRings)];
        const float wx = res.OriginWorld.x + outerV.Position[0];
        const float wy = res.OriginWorld.y + outerV.Position[1];
        const float wz = res.OriginWorld.z + outerV.Position[2];
        const float terrH = sampler(wx, wz).Height;
        EXPECT_NEAR(wy, terrH - input.Settings.TerrainSink, 1e-3f);
    }

    // Check rock-contact bins (+X, bin 0) clamp strictly below the low rock's real height (never sticking up to 0.60 m!).
    const Vertex& rockInner = res.GeneratedMesh.Vertices[0];
    const float rwx = res.OriginWorld.x + rockInner.Position[0];
    const float rwy = res.OriginWorld.y + rockInner.Position[1];
    const float rwz = res.OriginWorld.z + rockInner.Position[2];
    const float rockTerrH = sampler(rwx, rwz).Height;
    EXPECT_LE(rwy - rockTerrH, 0.30f) << "Inner collar on a 0.22 m low boulder must clamp to actual boulder height";
}

TEST(SurfaceBlendTests, BridgeHollowTreeTrunkWithOverheadBranchesStillFlares360Degrees)
{
    const auto sampler = MakeCurvedHillSampler();
    const float groundY = sampler(0.0f, 0.0f).Height;

    // Open-bottom hollow tree trunk plus horizontal canopy branches 10 m overhead (like real forest tree GLBs).
    Mesh tree = MakeTrunkCylinderMesh(0.42f, -1.0f, 12.0f, 32);
    const uint32_t b0 = static_cast<uint32_t>(tree.Vertices.size());
    for (int k = 0; k < 4; ++k)
    {
        Vertex v{};
        v.Position[0] = (k == 0 || k == 3) ? -3.0f : 3.0f;
        v.Position[1] = 10.0f;
        v.Position[2] = (k < 2) ? -3.0f : 3.0f;
        v.Normal[1] = 1.0f;
        tree.Vertices.push_back(v);
    }
    tree.Indices.insert(tree.Indices.end(), {b0, b0 + 1, b0 + 2, b0, b0 + 2, b0 + 3});

    SurfaceBlendBridgeInput input{};
    input.Settings.Profile = Components::SurfaceBlendBridgeProfile::RootCollar;
    input.Settings.Width = 1.0f;
    input.Settings.RiseHeight = 0.55f;
    input.Settings.RadialSegments = 48;
    input.Settings.ProfileRings = 8;
    input.Settings.TerrainSink = 0.04f;
    input.Settings.MeshInset = 0.04f;
    input.SourceMesh = &tree;
    input.HostWorldMatrix =
        Mathematics::Matrix4x4::FromBasis(Mathematics::Matrix3x3::Identity(),
                                          Mathematics::Vector3(0.0f, groundY, 0.0f));
    input.ContourSeedWorld = Mathematics::Vector3(0.0f, groundY, 0.0f);
    input.SampleSurface = sampler;

    const SurfaceBlendBridgeResult res = GenerateSurfaceBlendBridgeMesh(input);
    ASSERT_TRUE(res.Valid);

    const int rows = input.Settings.ProfileRings + 1;
    // EVERY radial bin around 360 degrees must flare up cleanly (never killed by overhead branches or hollow interior).
    for (int i = 0; i <= input.Settings.RadialSegments; ++i)
    {
        const Vertex& innerV = res.GeneratedMesh.Vertices[static_cast<size_t>(i * rows + 0)];
        const float iwx = res.OriginWorld.x + innerV.Position[0];
        const float iwy = res.OriginWorld.y + innerV.Position[1];
        const float iwz = res.OriginWorld.z + innerV.Position[2];
        const float terrH = sampler(iwx, iwz).Height;
        EXPECT_GT(iwy - terrH, 0.35f) << "Hollow tree trunk root collar must flare 360 degrees at bin " << i;
    }
}
