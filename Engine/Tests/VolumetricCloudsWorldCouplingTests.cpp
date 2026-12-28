// GPU compute and integration tests for VolumetricClouds world coupling:
// orthographic cloud shadow map (volumetric_clouds_shadow.shaderpkg),
// upper-hemisphere IBL cloud panorama (volumetric_clouds_panorama.shaderpkg),
// and SkyEnvironmentSource::SetCloudPanorama digest tracking.
#include <gtest/gtest.h>

#include "Components/Rendering/SkyEnvironment.h"
#include "Core/Time.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECSModules/Rendering/Systems/SkyEnvironmentSystem.h"
#include "Engine/Rendering/Pipeline/Nodes/EngineNodeTypes.h"
#include "Engine/Rendering/Pipeline/RenderPipeline.h"
#include "Engine/Rendering/Pipeline/RenderPipelineNodes.h"
#include "Engine/Rendering/RenderOrigin.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/ShadowMapRenderFeature.h"
#include "Engine/Rendering/SkyRenderFeature.h"
#include "Engine/Rendering/SkyEnvironmentSource.h"
#include "Engine/Rendering/TailfinCloudNoise.h"
#include "Engine/Rendering/VolumetricCloudsParamsUBO.h"
#include "Jobs/HeldWorkers.h"
#include "Mathematics/WorldPosition.h"
#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/Pipeline/PipelineTypes.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
#include "Rendering/Core/RenderGraph/RGResourcePool.h"
#include "Rendering/Core/RenderGraph/RGTransientPool.h"
#include "Rendering/Core/RenderGraph/RGUploadRing.h"
#include "Rendering/ShaderCache/ShaderPackageIO.h"
#include "Rendering/Utils/TextureUploadHelpers.h"
#include "TestDeviceHelper.h"

#include <glm/gtc/packing.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

using namespace GameEngine;
using namespace GameEngine::Rendering;
using namespace GameEngine::Engine::Renderer;

namespace
{

constexpr uint32_t kGridSize = 32u;

struct CloudDispatchParamsBlock
{
    float cameraPosRel[3] = {0.0f, 2.0f, 0.0f};
    float param3 = 5000.0f; // shadowExtentMeters (shadow) or renderOriginY (panorama)
    float param4 = 0.0f;    // renderOriginY (shadow) or shaderAnimationTime (panorama)
    float param5 = 0.0f;    // shaderAnimationTime (shadow)
    float pad[2] = {0.0f, 0.0f};
};
static_assert(sizeof(CloudDispatchParamsBlock) == 32);

class VolumetricCloudsWorldCouplingTest : public ::testing::Test
{
  protected:
    void SetUp() override
    {
        m_Device = CreateVulkanDeviceFast();
        if (!m_Device)
            GTEST_SKIP() << "No Vulkan device available";

        m_LinearSampler = m_Device->CreateSampler(SamplerDesc::MaterialLinearClamp("CloudCoupling.Linear"));
        ASSERT_TRUE(m_LinearSampler.IsValid());
    }

    void TearDown() override
    {
        if (!m_Device)
            return;
        m_Device->WaitForIdle();
        if (m_LinearSampler.IsValid())
            m_Device->DestroySampler(m_LinearSampler);
    }

    TextureHandle MakeNoiseVolume(uint8_t value)
    {
        TextureDesc td{};
        td.width = 4;
        td.height = 4;
        td.depth = 4;
        td.mipLevels = 1;
        td.arrayLayers = 1;
        td.format = static_cast<uint32_t>(TextureFormat::RGBA8_UNORM);
        td.usage = static_cast<uint32_t>(TextureUsage::ShaderResource | TextureUsage::TransferDst);
        td.debugName = "CloudCouplingNoise3D";
        const TextureHandle tex = m_Device->CreateTexture(td);
        EXPECT_TRUE(tex.IsValid());
        std::vector<uint8_t> voxels(4u * 4u * 4u * 4u, value);
        UploadTexture3D(m_Device.get(), tex, voxels.data(), td.width, td.height, td.depth, td.width * 4u);
        return tex;
    }

    std::vector<uint16_t> RunCloudCompute(const char* shaderPkgPath, TextureFormat outputFormat,
                                          uint32_t componentsPerPixel,
                                          const CloudDispatchParamsBlock& extraParams,
                                          const VolumetricCloudsParamsUBO& cloudUbo,
                                          TextureHandle fieldVolume, TextureHandle lightVolume)
    {
        ShaderPackage package{};
        std::string err;
        EXPECT_TRUE(LoadShaderPkg(shaderPkgPath, m_Device->PreferredShaderSource(), package, &err)) << err;
        const auto itCs = package.stageBytes.find("cs");
        EXPECT_NE(itCs, package.stageBytes.end());

        DescriptorSetLayoutDesc dsdLayout{};
        dsdLayout.bindings = {
            {0u, DescriptorType::StorageImage, 1u, kShaderStageCompute},
            {1u, DescriptorType::CombinedImageSampler, 1u, kShaderStageCompute},
            {2u, DescriptorType::CombinedImageSampler, 1u, kShaderStageCompute},
            {3u, DescriptorType::CombinedImageSampler, 1u, kShaderStageCompute},
            {4u, DescriptorType::CombinedImageSampler, 1u, kShaderStageCompute},
            {5u, DescriptorType::UniformBuffer, 1u, kShaderStageCompute},
            {6u, DescriptorType::UniformBuffer, 1u, kShaderStageCompute},
        };
        dsdLayout.bindings[0].storageTexelFormat = static_cast<uint32_t>(outputFormat);
        for (uint32_t b = 1u; b <= 4u; ++b)
        {
            dsdLayout.bindings[b].imageDim = 3; // 3D
            dsdLayout.bindings[b].imageFilterableFloat = true;
        }

        PipelineDesc pipeDesc{};
        pipeDesc.type = PipelineType::Compute;
        pipeDesc.computeShader = itCs->second;
        pipeDesc.descriptorSetLayouts.push_back(dsdLayout);
        pipeDesc.debugName = shaderPkgPath;
        const PipelineHandle pipe = m_Device->CreatePipeline(pipeDesc);
        EXPECT_TRUE(pipe.IsValid());

        TextureDesc td{};
        td.width = kGridSize;
        td.height = kGridSize;
        td.mipLevels = 1;
        td.arrayLayers = 1;
        td.format = static_cast<uint32_t>(outputFormat);
        td.usage = static_cast<uint32_t>(TextureUsage::UnorderedAccess | TextureUsage::ShaderResource |
                                          TextureUsage::TransferSrc);
        td.debugName = "CloudCouplingOut";
        const TextureHandle outTex = m_Device->CreateTexture(td);

        auto makeUbo = [&](const void* data, size_t bytes) -> BufferHandle
        {
            BufferDesc bd{};
            bd.size = bytes;
            bd.usage = static_cast<uint32_t>(BufferUsage::Uniform);
            bd.memoryUsage = BufferMemoryUsage::Upload;
            const BufferHandle b = m_Device->CreateBuffer(bd);
            void* p = m_Device->MapBuffer(b);
            std::memcpy(p, data, bytes);
            m_Device->UnmapBuffer(b);
            return b;
        };
        const BufferHandle extraBuf = makeUbo(&extraParams, sizeof(extraParams));
        const BufferHandle cloudBuf = makeUbo(&cloudUbo, sizeof(cloudUbo));

        const BufferHandle readback =
            m_Device->CreateReadbackBuffer(static_cast<uint64_t>(kGridSize) * kGridSize * componentsPerPixel * sizeof(uint16_t));

        DescriptorSetDesc dsd{};
        dsd.layout = dsdLayout;
        dsd.transient = true;
        const DescriptorSetHandle ds = m_Device->CreateDescriptorSet(dsd);
        m_Device->UpdateStorageImageBinding(ds, 0u, outTex);
        m_Device->UpdateCombinedImageSamplerBinding(ds, 1u, fieldVolume, m_LinearSampler);
        m_Device->UpdateCombinedImageSamplerBinding(ds, 2u, lightVolume, m_LinearSampler);
        m_Device->UpdateCombinedImageSamplerBinding(ds, 3u, fieldVolume, m_LinearSampler);
        m_Device->UpdateCombinedImageSamplerBinding(ds, 4u, lightVolume, m_LinearSampler);
        m_Device->UpdateBufferBinding(ds, 5u, extraBuf, 0u, sizeof(extraParams));
        m_Device->UpdateBufferBinding(ds, 6u, cloudBuf, 0u, sizeof(cloudUbo));

        auto cl = m_Device->CreateCommandList(IDevice::QueueType::Graphics);
        cl->Begin();
        cl->Barrier(ResourceBarrier::CreateTextureBarrier(outTex, ResourceState::Undefined, ResourceState::UnorderedAccess));
        cl->SetPipeline(pipe);
        cl->BindDescriptorSet(0u, ds, pipe);
        cl->Dispatch((kGridSize + 7u) / 8u, (kGridSize + 7u) / 8u, 1u);
        cl->Barrier(ResourceBarrier::CreateTextureBarrier(outTex, ResourceState::UnorderedAccess, ResourceState::CopySource));
        cl->CopyTextureSubresourceToBuffer(outTex, 0u, 0u, readback, kGridSize, kGridSize);
        cl->End();
        m_Device->ExecuteCommandLists({cl.get()});
        m_Device->WaitForIdle();

        const auto* halves = static_cast<const uint16_t*>(m_Device->MapBuffer(readback));
        std::vector<uint16_t> result(halves, halves + static_cast<size_t>(kGridSize) * kGridSize * componentsPerPixel);
        m_Device->UnmapBuffer(readback);

        m_Device->DestroyBuffer(readback);
        m_Device->DestroyBuffer(cloudBuf);
        m_Device->DestroyBuffer(extraBuf);
        m_Device->DestroyTexture(outTex);
        m_Device->DestroyPipeline(pipe);
        return result;
    }

    std::unique_ptr<IDevice> m_Device;
    SamplerHandle m_LinearSampler;
};

TEST_F(VolumetricCloudsWorldCouplingTest, ZeroDensityProducesIdentityShadowAndPanorama)
{
    const TextureHandle shapeNoise = MakeNoiseVolume(255u);
    const TextureHandle detailNoise = MakeNoiseVolume(200u);

    VolumetricCloudsParamsUBO clouds{};
    clouds.radius = 9000.0f;
    clouds.altitude = 900.0f;
    clouds.thickness = 1400.0f;
    clouds.densityMultiplier = 0.0f;
    clouds.densityOffset = 0.0f;

    const CloudDispatchParamsBlock shadowParams{{0.0f, 2.0f, 0.0f}, 5000.0f, 0.0f, 0.0f};
    const std::vector<uint16_t> shadow = RunCloudCompute(
        "Shaders/volumetric_clouds_shadow.shaderpkg", TextureFormat::R16_FLOAT, 1u,
        shadowParams, clouds, shapeNoise, detailNoise);
    for (uint16_t h : shadow)
        EXPECT_FLOAT_EQ(glm::unpackHalf1x16(h), 1.0f);

    const CloudDispatchParamsBlock panoParams{{0.0f, 2.0f, 0.0f}, 0.0f, 0.0f, 0.0f};
    const std::vector<uint16_t> pano = RunCloudCompute(
        "Shaders/volumetric_clouds_panorama.shaderpkg", TextureFormat::R16G16B16A16_FLOAT, 4u,
        panoParams, clouds, shapeNoise, detailNoise);
    for (size_t i = 0; i < kGridSize * kGridSize; ++i)
    {
        EXPECT_FLOAT_EQ(glm::unpackHalf1x16(pano[i * 4 + 0]), 0.0f);
        EXPECT_FLOAT_EQ(glm::unpackHalf1x16(pano[i * 4 + 1]), 0.0f);
        EXPECT_FLOAT_EQ(glm::unpackHalf1x16(pano[i * 4 + 2]), 0.0f);
        EXPECT_FLOAT_EQ(glm::unpackHalf1x16(pano[i * 4 + 3]), 1.0f);
    }

    m_Device->DestroyTexture(detailNoise);
    m_Device->DestroyTexture(shapeNoise);
}

TEST_F(VolumetricCloudsWorldCouplingTest, DenseCloudAttenuatesShadowAndScattersPanorama)
{
    const TextureHandle shapeNoise = MakeNoiseVolume(255u);
    const TextureHandle detailNoise = MakeNoiseVolume(220u);

    VolumetricCloudsParamsUBO lightClouds{};
    lightClouds.radius = 9000.0f;
    lightClouds.altitude = 900.0f;
    lightClouds.thickness = 1400.0f;
    lightClouds.densityMultiplier = 0.04f;
    lightClouds.densityOffset = 0.0f;
    lightClouds.sunDirX = 0.0f;
    lightClouds.sunDirY = 0.8f;
    lightClouds.sunDirZ = 0.6f;
    lightClouds.sunIntensity = 5.0f;

    VolumetricCloudsParamsUBO heavyClouds = lightClouds;
    heavyClouds.densityMultiplier = 0.12f;

    const CloudDispatchParamsBlock shadowParams{{0.0f, 2.0f, 0.0f}, 4000.0f, 0.0f, 0.0f};
    const std::vector<uint16_t> shadowLight = RunCloudCompute(
        "Shaders/volumetric_clouds_shadow.shaderpkg", TextureFormat::R16_FLOAT, 1u,
        shadowParams, lightClouds, shapeNoise, detailNoise);
    const std::vector<uint16_t> shadowHeavy = RunCloudCompute(
        "Shaders/volumetric_clouds_shadow.shaderpkg", TextureFormat::R16_FLOAT, 1u,
        shadowParams, heavyClouds, shapeNoise, detailNoise);

    const size_t centre = (kGridSize / 2u) * kGridSize + (kGridSize / 2u);
    const float trLight = glm::unpackHalf1x16(shadowLight[centre]);
    const float trHeavy = glm::unpackHalf1x16(shadowHeavy[centre]);
    EXPECT_GT(trLight, 0.0f);
    EXPECT_LT(trLight, 1.0f);
    EXPECT_GT(trHeavy, 0.0f);
    EXPECT_LT(trHeavy, trLight);

    const CloudDispatchParamsBlock panoParams{{0.0f, 2.0f, 0.0f}, 0.0f, 0.0f, 0.0f};
    const std::vector<uint16_t> pano = RunCloudCompute(
        "Shaders/volumetric_clouds_panorama.shaderpkg", TextureFormat::R16G16B16A16_FLOAT, 4u,
        panoParams, heavyClouds, shapeNoise, detailNoise);
    const size_t zenith = 2u * kGridSize + (kGridSize / 2u);
    const float inR = glm::unpackHalf1x16(pano[zenith * 4 + 0]);
    const float inG = glm::unpackHalf1x16(pano[zenith * 4 + 1]);
    const float inB = glm::unpackHalf1x16(pano[zenith * 4 + 2]);
    const float trPano = glm::unpackHalf1x16(pano[zenith * 4 + 3]);
    EXPECT_TRUE(std::isfinite(inR) && std::isfinite(inG) && std::isfinite(inB));
    EXPECT_GT(inR + inG + inB, 0.0f);
    EXPECT_GT(trPano, 0.0f);
    EXPECT_LT(trPano, 1.0f);

    m_Device->DestroyTexture(detailNoise);
    m_Device->DestroyTexture(shapeNoise);
}

TEST_F(VolumetricCloudsWorldCouplingTest, SkyEnvironmentSourceFoldsCloudPanoramaIntoInputDigest)
{
    ECS::World world;
    RenderServices services;
    ASSERT_TRUE(services.EnsureFeature<SkyRenderFeature>().Initialize(m_Device.get()));
    SkyEnvironmentSystem skySystem(&services);
    const ECS::EntityHandle skyEntity = world.CreateEntity();
    world.AddComponentImmediate(skyEntity, Components::SkyEnvironment{});
    skySystem.Update(world, 0.0f);

    SkyEnvironmentSource source(services);
    const uint64_t digestWithoutClouds = source.InputDigest();
    ASSERT_NE(digestWithoutClouds, 0u);

    const TextureHandle pano = MakeNoiseVolume(128u);
    source.SetCloudPanorama(pano, 0xCAFEBABE12345678ull);
    const uint64_t digestWithClouds = source.InputDigest();
    EXPECT_NE(digestWithClouds, digestWithoutClouds);

    source.ClearCloudPanorama();
    EXPECT_EQ(source.InputDigest(), digestWithoutClouds);

    m_Device->DestroyTexture(pano);
}

TEST(VolumetricCloudsWorldCouplingUnitTest, ShadowMapFeaturePublishesAndRebasesCloudShadowData)
{
    RenderServices rs;
    ShadowMapRenderFeature feature;

    ShadowMapRenderFeature::CloudShadowMapInfo info{};
    info.CenterXRel = 120.0f;
    info.CenterZRel = -80.0f;
    info.ExtentMeters = 4000.0f;
    info.Strength = 0.85f;
    info.CloudFloorRel = 950.0f;
    info.BindlessIndex = 42u;

    ShadowDataGPU data{};
    feature.AttachShadowDataUpload(7u, 11u, &data, rs);
    feature.PublishCloudShadowMap(7u, 11u, info, rs);

    EXPECT_NEAR(data.cloudShadowRect[0], 120.0f, 1e-4f);
    EXPECT_NEAR(data.cloudShadowRect[1], -80.0f, 1e-4f);
    EXPECT_NEAR(data.cloudShadowRect[2], 1.0f / 8000.0f, 1e-7f);
    EXPECT_NEAR(data.cloudShadowRect[3], 0.85f, 1e-4f);
    EXPECT_EQ(data.cloudShadowSource[0], 42u);
    EXPECT_NEAR(std::bit_cast<float>(data.cloudShadowSource[1]), 950.0f, 1e-4f);
    EXPECT_EQ(data.cloudShadowSource[2], 1u);

    CameraData srcCam{};
    srcCam.view = Mathematics::Matrix4x4::Identity();
    srcCam.proj = Mathematics::Matrix4x4::Identity();
    SetCameraEye(srcCam, Mathematics::WorldPosition(0.0, 0.0, 0.0));
    CameraData dstCam{};
    dstCam.view = Mathematics::Matrix4x4::Identity();
    dstCam.proj = Mathematics::Matrix4x4::Identity();
    const double sector = Mathematics::kWorldSectorSize;
    SetCameraEye(dstCam, Mathematics::WorldPosition(sector, 0.0, -sector));
    RebaseDirectionalShadowData(data, srcCam, dstCam);

    const float sectorF = static_cast<float>(sector);
    EXPECT_NEAR(data.cloudShadowRect[0], 120.0f - sectorF, 1e-2f);
    EXPECT_NEAR(data.cloudShadowRect[1], -80.0f + sectorF, 1e-2f);
}

TEST(VolumetricCloudsWorldCouplingUnitTest, ForwardPlusWiresCloudCouplingLightningBoltAndRainStreaks)
{
    const std::filesystem::path graphPath =
        std::filesystem::path(GE_RENDERER_REPO_ROOT) / "Engine/Assets/RenderPipelines/ForwardPlus.rendergraph";
    std::ifstream in(graphPath);
    ASSERT_TRUE(in.is_open()) << graphPath;
    const nlohmann::json root = nlohmann::json::parse(in);

    ASSERT_TRUE(root.contains("resources") && root["resources"].is_object());
    EXPECT_TRUE(root["resources"].contains("HDRRainStreaks"));

    std::unordered_map<std::string, size_t> indexById;
    bool heatReadsRainStreaks = false;
    const auto& passes = root["passes"];
    for (size_t i = 0; i < passes.size(); ++i)
    {
        const std::string id = passes[i].value("id", "");
        indexById[id] = i;
        if (id == "HeatDistortion" && passes[i].contains("inputs"))
            heatReadsRainStreaks = passes[i]["inputs"].value("uSceneColor", "") == "HDRRainStreaks";
    }

    EXPECT_TRUE(heatReadsRainStreaks);
    const char* expectedOrder[] = {
        "VolumetricCloudsParamsUpload",
        "VolumetricCloudsVolume",
        "VolumetricCloudsWorldCoupling",
        "CascadedShadowMap",
        "IBLGen",
        "World",
        "VolumetricCloudsMarch",
        "VolumetricCloudsResolve",
        "VolumetricCloudsFrontMask",
        "VolumetricCloudsComposite",
        "LateTransparent",
        "LightningBolt",
        "FogGlowFast",
        "SunGlare",
        "RainStreaks",
        "HeatDistortion",
    };
    for (size_t i = 0; i + 1 < std::size(expectedOrder); ++i)
    {
        ASSERT_TRUE(indexById.contains(expectedOrder[i])) << expectedOrder[i];
        ASSERT_TRUE(indexById.contains(expectedOrder[i + 1])) << expectedOrder[i + 1];
        EXPECT_LT(indexById[expectedOrder[i]], indexById[expectedOrder[i + 1]])
            << expectedOrder[i] << " must precede " << expectedOrder[i + 1];
    }
}

TEST(TailfinCloudNoiseTests, EditorRequestsOneBackgroundBuildAndPollsWithoutWaiting)
{
    JobSystem::WorkStealingThreadPool pool(1);
    GameEngine::Tests::HeldWorkers held(pool);
    ASSERT_FALSE(HasFailure());
    TailfinCloudNoisePreparation noise;
    EXPECT_FALSE(noise.IsReadyOrRequest(pool));
    EXPECT_FALSE(noise.IsReadyOrRequest(pool));
    ASSERT_EQ(pool.GetBackgroundQueuedForTests(), 1u);

    held.Release();
    ASSERT_TRUE(GameEngine::Tests::WaitUntil([&] { return noise.IsReadyOrRequest(pool); }, std::chrono::seconds(15)));
    EXPECT_TRUE(noise.IsReadyOrRequest(pool));
    EXPECT_EQ(pool.GetBackgroundQueuedForTests(), 0u);
}

TEST(TailfinCloudNoiseTests, ProceduralVolumesAndBlueNoiseHaveExpectedDimensionsAndRange)
{
    const auto& shape = GetTailfinShapeNoise3D();
    ASSERT_EQ(shape.size(), static_cast<size_t>(kTailfinShapeNoiseSize) * kTailfinShapeNoiseSize *
                                kTailfinShapeNoiseSize * 4u);

    const auto& detail = GetTailfinDetailNoise3D();
    ASSERT_EQ(detail.size(), static_cast<size_t>(kTailfinDetailNoiseSize) * kTailfinDetailNoiseSize *
                                 kTailfinDetailNoiseSize * 4u);

    const auto& weather = GetTailfinWeatherMap2D();
    ASSERT_EQ(weather.size(), static_cast<size_t>(kTailfinWeatherMapSize) * kTailfinWeatherMapSize * 4u);

    const auto& blue = GetTailfinBlueNoise2D();
    ASSERT_EQ(blue.size(), static_cast<size_t>(kTailfinBlueNoiseSize) * kTailfinBlueNoiseSize * 4u);

    auto checkNonDegenerate = [](const std::vector<uint8_t>& buf) {
        auto [mn, mx] = std::minmax_element(buf.begin(), buf.end());
        EXPECT_LT(*mn, 40u);
        EXPECT_GT(*mx, 200u);
    };
    checkNonDegenerate(shape);
    checkNonDegenerate(detail);
    checkNonDegenerate(weather);
    checkNonDegenerate(blue);
}

TEST(TailfinCloudNoiseTests, SubpixelSequenceAndSkyPaletteRespondToSunAndWeather)
{
    for (uint32_t frame = 0; frame < 16u; ++frame)
    {
        float sx = -1.0f;
        float sy = -1.0f;
        GetTailfinCloudSubpixel(frame, sx, sy);
        EXPECT_GE(sx, -0.5f);
        EXPECT_LE(sx, 0.5f);
        EXPECT_GE(sy, -0.5f);
        EXPECT_LE(sy, 0.5f);
    }

    TailfinSkyPalette noon{};
    UpdateTailfinSkyPalette(noon, 65.0f, 10.0f, 0.0f, 0.0f);
    TailfinSkyPalette sunset{};
    UpdateTailfinSkyPalette(sunset, 4.0f, 10.0f, 0.0f, 0.0f);
    TailfinSkyPalette storm{};
    UpdateTailfinSkyPalette(storm, 45.0f, 10.0f, 0.9f, 0.9f);
    TailfinSkyPalette night{};
    UpdateTailfinSkyPalette(night, -15.0f, 10.0f, 0.0f, 0.0f);

    EXPECT_GT(noon.SunLightIntensity, sunset.SunLightIntensity);
    EXPECT_GT(sunset.SunColor.r, sunset.SunColor.b);
    EXPECT_LT(storm.SunLightIntensity, noon.SunLightIntensity);
    EXPECT_LT(night.SunLightIntensity, sunset.SunLightIntensity);
    EXPECT_LT(night.CloudTopAmbient.b, noon.CloudTopAmbient.b);
}

TEST(TailfinCloudNoiseTests, LensRainIntensityDoesNotInjectCloudRainColumnStreams)
{
    PostProcessSettings settings{};
    settings.CloudsDensityMultiplier = 1.0f;
    settings.CloudsThickness = 1800.0f;
    settings.CloudsAltitude = 750.0f;
    settings.LensRainIntensity = 0.65f;

    VolumetricCloudsParamsUBO ubo{};
    FillVolumetricCloudsParamsUBO(settings, ubo);
    EXPECT_FLOAT_EQ(ubo.rainColumn, 0.0f);
}

TEST_F(VolumetricCloudsWorldCouplingTest, VolumeNodeRebakesWhenWorldWindSnapsNearCascade)
{
    struct ScopedDetStepReset
    {
        ~ScopedDetStepReset() { Time::SetDeterministicStep(std::nullopt); }
    } resetStep;
    Time::SetDeterministicStep(std::nullopt);

    RenderServices rs;
    ASSERT_TRUE(rs.Initialize(m_Device.get()));

    const uint64_t worldId = 0u;
    const uint32_t camId = rs.Views().AllocateCamera("CloudSnapCam");
    const ViewId viewId = rs.Views().AllocateView("CloudSnapTest", camId);
    rs.Views().SetViewRenderLayerMask(viewId, RenderLayerMask::Default());
    rs.Views().SetViewTargets(viewId, 0, 0, 0, ViewClearConfig{});
    rs.Views().SetViewWorldPaused(viewId, false);

    constexpr float kBaseSpeed = 50.0f;
    constexpr float kDt = 0.05f;
    constexpr float kWindX = 1.1f;
    constexpr double kNearSnap = static_cast<double>(kTailfinNearCascadeSpacing) * 16.0;
    const double windSpeed = static_cast<double>(kWindX);
    const double advectScale = 48.0 + std::min(windSpeed, 25.0) * 2.2;
    const double driftDirX = -advectScale;
    const double oldDriftDirX = 80.0;
    const double oldDriftDirZ = -56.0;

    // Advance the clock until the old hardcoded +80 X drift and the true wind drift do not
    // cross a 2560 m snap boundary on the same step.
    double t0 = 0.0;
    double camWorldX = 0.0;
    for (int attempt = 0; attempt < 100; ++attempt)
    {
        Time::Detail::SetFrameDeltaTime(kDt);
        t0 = static_cast<double>(rs.GetShaderAnimationTimeSeconds());
        camWorldX = -1200.0 - t0 * static_cast<double>(kBaseSpeed) * driftDirX;
        const double oldX0 = camWorldX + t0 * static_cast<double>(kBaseSpeed) * oldDriftDirX;
        const double oldX1 = oldX0 + static_cast<double>(kDt) * static_cast<double>(kBaseSpeed) * oldDriftDirX;
        if (std::round(oldX0 / kNearSnap) == std::round(oldX1 / kNearSnap))
            break;
    }
    const double camWorldZ = -t0 * static_cast<double>(kBaseSpeed) * oldDriftDirZ;
    CameraData cam{};
    cam.view = Mathematics::Matrix4x4::Identity();
    cam.proj = Mathematics::Matrix4x4::PerspectiveReverseZ(1.0471976f, 1.0f, 0.5f, 600.0f);
    cam.viewProj = cam.proj;
    SetCameraEye(cam, Mathematics::WorldPosition{camWorldX, 10.0, camWorldZ});
    rs.Views().SetCameraData(camId, cam, CameraRanges{0.5f, 600.0f});

    PostProcessSettings pp{};
    pp.CloudsDensityMultiplier = 1.0f;
    pp.CloudsAltitude = 1500.0f;
    pp.CloudsThickness = 1500.0f;
    pp.CloudsRadius = 12000.0f;
    pp.CloudsTimeScale = 1.0f;
    pp.CloudsBaseSpeed = kBaseSpeed;
    ASSERT_TRUE(pp.IsVolumetricCloudsActive());
    rs.Views().SetViewPostProcessOverride(viewId, pp);

    WeatherWindGPU wind{};
    wind.Count[0] = 1.0f;
    wind.Volumes[0].VelocityWeight[0] = kWindX;
    wind.Volumes[0].VelocityWeight[1] = 0.0f;
    wind.Volumes[0].VelocityWeight[2] = 0.0f;
    wind.Volumes[0].VelocityWeight[3] = 1.0f;
    rs.SetWorldWeatherWind(worldId, wind);

    Pipeline::RenderPipelineNodeRegistry registry;
    Pipeline::Nodes::RegisterEngineNodeTypes(registry);
    Pipeline::RenderPipelineBlueprint bp{};
    bp.schemaVersion = 1;
    bp.pipelineName = "CloudSnapTest";
    bp.resources.push_back(
        {"CloudParams",
         R"({"kind":"buffer","scope":"perView","memoryUsage":"deviceLocal","usage":["uniform"],"size":{"bytes":528}})"});
    {
        Pipeline::RenderPipelineBlueprint::Pass p{};
        p.id = "VolumetricCloudsParamsUpload";
        p.type = "VolumetricCloudsParamsUpload";
        p.perView = true;
        p.passJson = R"({"id":"VolumetricCloudsParamsUpload","type":"VolumetricCloudsParamsUpload","buffer":"CloudParams"})";
        bp.passes.push_back(p);
    }
    {
        Pipeline::RenderPipelineBlueprint::Pass p{};
        p.id = "VolumetricCloudsVolume";
        p.type = "VolumetricCloudsVolume";
        p.perView = true;
        p.passJson = R"({"id":"VolumetricCloudsVolume","type":"VolumetricCloudsVolume","cloudParams":"CloudParams"})";
        bp.passes.push_back(p);
    }
    bp.outputs.push_back({"FinalColor", "View.Resolve"});

    Pipeline::RenderPipelineInstance instance(rs, registry);
    instance.SetBlueprint(bp);

    TextureDesc colorDesc{};
    colorDesc.width = 64;
    colorDesc.height = 64;
    colorDesc.format = static_cast<uint32_t>(TextureFormat::RGBA8_UNORM);
    colorDesc.usage = static_cast<uint32_t>(TextureUsage::RenderTarget | TextureUsage::ShaderResource);
    TextureDesc depthDesc{};
    depthDesc.width = 64;
    depthDesc.height = 64;
    depthDesc.format = static_cast<uint32_t>(TextureFormat::D32_FLOAT);
    depthDesc.usage = static_cast<uint32_t>(TextureUsage::DepthStencil | TextureUsage::ShaderResource);

    RenderGraph::RGResourcePool persistent(m_Device.get());
    RenderGraph::RGTransientPool transient(m_Device.get());
    RenderGraph::RGUploadRing ring(m_Device.get(), 2, 262144);
    RenderGraph::RGFrame frame(m_Device.get(), &persistent, &transient, &ring);

    auto runDeclare = [&](uint64_t frameIndex, VolumetricCloudsParamsUBO& outUbo,
                          bool& outBakeNearField, bool& outBakeNearLight)
    {
        frame.BeginFrame(frameIndex);
        const RenderGraph::RGTexture color = frame.ImportPersistentTexture("CST.Color", colorDesc);
        const RenderGraph::RGTexture depth = frame.ImportPersistentTexture("CST.Depth", depthDesc);
        rs.BeginWorldDrawFrame();
        rs.SetWorldWeatherWind(worldId, wind);
        const std::vector<Pipeline::ViewTargetsRG> targets = {Pipeline::ViewTargetsRG{viewId, color, depth, {}}};
        const std::vector<ViewDesc> views(rs.Views().GetViews().begin(), rs.Views().GetViews().end());
        instance.Declare(frame, targets, views);

        outBakeNearField = false;
        outBakeNearLight = false;
        const auto& graph = frame.Graph();
        for (uint32_t p = 0; p < graph.PassCount(); ++p)
        {
            const std::string_view name = graph.PassName(p);
            if (name.find("BakeNearField") != std::string_view::npos)
                outBakeNearField = true;
            if (name.find("BakeNearLight") != std::string_view::npos)
                outBakeNearLight = true;
        }

        const auto* resources = instance.FrameResourcesFor(&frame);
        ASSERT_NE(resources, nullptr);
        const auto it = resources->Buffers.find({viewId, "CloudParams"});
        ASSERT_NE(it, resources->Buffers.end());
        const auto& binding = it->second;
        ASSERT_TRUE(binding.Buffer.IsValid());
        const uint8_t* mapped = static_cast<const uint8_t*>(m_Device->MapBuffer(binding.Buffer));
        ASSERT_NE(mapped, nullptr);
        std::memcpy(&outUbo, mapped + binding.Offset, sizeof(outUbo));
        m_Device->UnmapBuffer(binding.Buffer);

        frame.MarkOutput(color);
        frame.Execute();
        m_Device->WaitForIdle();
    };

    VolumetricCloudsParamsUBO ubo0{};
    bool bakeField0 = false;
    bool bakeLight0 = false;
    runDeclare(0u, ubo0, bakeField0, bakeLight0);
    EXPECT_TRUE(bakeField0);
    EXPECT_TRUE(bakeLight0);

    Time::Detail::SetFrameDeltaTime(kDt);

    VolumetricCloudsParamsUBO ubo1{};
    bool bakeField1 = false;
    bool bakeLight1 = false;
    runDeclare(1u, ubo1, bakeField1, bakeLight1);

    EXPECT_NE(ubo1.nearCenterRelX, ubo0.nearCenterRelX)
        << "test setup must cross a near-cascade snap boundary under world wind";
    EXPECT_TRUE(bakeField1) << "VolumetricCloudsVolumeNode must rebake CloudNearField when world wind snaps nearCenterRelX";
    EXPECT_TRUE(bakeLight1) << "VolumetricCloudsVolumeNode must rebake CloudNearLight when world wind snaps nearCenterRelX";

    rs.Shutdown();
}

TEST_F(VolumetricCloudsWorldCouplingTest, ChangingBaseSpeedIntegratesWithoutSkyTeleport)
{
    struct ScopedDetStepReset
    {
        ~ScopedDetStepReset() { Time::SetDeterministicStep(std::nullopt); }
    } resetStep;
    Time::SetDeterministicStep(std::nullopt);

    // Ensure session uptime is large enough that non-incremental multiplication would teleport hundreds of meters.
    for (int i = 0; i < 24; ++i)
        Time::Detail::SetFrameDeltaTime(0.5f);

    RenderServices rs;
    ASSERT_TRUE(rs.Initialize(m_Device.get()));

    const uint64_t worldId = 0u;
    const uint32_t camId = rs.Views().AllocateCamera("CloudSpeedCam");
    const ViewId viewId = rs.Views().AllocateView("CloudSpeedTest", camId);
    rs.Views().SetViewRenderLayerMask(viewId, RenderLayerMask::Default());
    rs.Views().SetViewTargets(viewId, 0, 0, 0, ViewClearConfig{});
    rs.Views().SetViewWorldPaused(viewId, false);

    CameraData cam{};
    cam.view = Mathematics::Matrix4x4::Identity();
    cam.proj = Mathematics::Matrix4x4::PerspectiveReverseZ(1.0471976f, 1.0f, 0.5f, 600.0f);
    cam.viewProj = cam.proj;
    SetCameraEye(cam, Mathematics::WorldPosition{0.0, 10.0, 0.0});
    rs.Views().SetCameraData(camId, cam, CameraRanges{0.5f, 600.0f});

    PostProcessSettings pp{};
    pp.CloudsDensityMultiplier = 1.0f;
    pp.CloudsAltitude = 1500.0f;
    pp.CloudsThickness = 1500.0f;
    pp.CloudsRadius = 12000.0f;
    pp.CloudsTimeScale = 1.0f;
    pp.CloudsBaseSpeed = 0.25f;
    rs.Views().SetViewPostProcessOverride(viewId, pp);

    WeatherWindGPU wind{};
    wind.Count[0] = 1.0f;
    wind.Volumes[0].VelocityWeight[2] = 1.1f;
    wind.Volumes[0].VelocityWeight[3] = 1.0f;

    Pipeline::RenderPipelineNodeRegistry registry;
    Pipeline::Nodes::RegisterEngineNodeTypes(registry);
    Pipeline::RenderPipelineBlueprint bp{};
    bp.schemaVersion = 1;
    bp.pipelineName = "CloudSpeedTest";
    bp.resources.push_back(
        {"CloudParams",
         R"({"kind":"buffer","scope":"perView","memoryUsage":"deviceLocal","usage":["uniform"],"size":{"bytes":528}})"});
    {
        Pipeline::RenderPipelineBlueprint::Pass p{};
        p.id = "VolumetricCloudsParamsUpload";
        p.type = "VolumetricCloudsParamsUpload";
        p.perView = true;
        p.passJson = R"({"id":"VolumetricCloudsParamsUpload","type":"VolumetricCloudsParamsUpload","buffer":"CloudParams"})";
        bp.passes.push_back(p);
    }
    bp.outputs.push_back({"FinalColor", "View.Resolve"});

    Pipeline::RenderPipelineInstance instance(rs, registry);
    instance.SetBlueprint(bp);

    TextureDesc colorDesc{};
    colorDesc.width = 64;
    colorDesc.height = 64;
    colorDesc.format = static_cast<uint32_t>(TextureFormat::RGBA8_UNORM);
    colorDesc.usage = static_cast<uint32_t>(TextureUsage::RenderTarget | TextureUsage::ShaderResource);
    TextureDesc depthDesc{};
    depthDesc.width = 64;
    depthDesc.height = 64;
    depthDesc.format = static_cast<uint32_t>(TextureFormat::D32_FLOAT);
    depthDesc.usage = static_cast<uint32_t>(TextureUsage::DepthStencil | TextureUsage::ShaderResource);

    RenderGraph::RGResourcePool persistent(m_Device.get());
    RenderGraph::RGTransientPool transient(m_Device.get());
    RenderGraph::RGUploadRing ring(m_Device.get(), 2, 262144);
    RenderGraph::RGFrame frame(m_Device.get(), &persistent, &transient, &ring);

    auto runFrame = [&](uint64_t frameIndex, VolumetricCloudsParamsUBO& outUbo)
    {
        frame.BeginFrame(frameIndex);
        const RenderGraph::RGTexture color = frame.ImportPersistentTexture("CSP.Color", colorDesc);
        const RenderGraph::RGTexture depth = frame.ImportPersistentTexture("CSP.Depth", depthDesc);
        rs.BeginWorldDrawFrame();
        rs.SetWorldWeatherWind(worldId, wind);
        rs.Views().SetViewPostProcessOverride(viewId, pp);
        const std::vector<Pipeline::ViewTargetsRG> targets = {Pipeline::ViewTargetsRG{viewId, color, depth, {}}};
        const std::vector<ViewDesc> views(rs.Views().GetViews().begin(), rs.Views().GetViews().end());
        instance.Declare(frame, targets, views);

        const auto* resources = instance.FrameResourcesFor(&frame);
        ASSERT_NE(resources, nullptr);
        const auto it = resources->Buffers.find({viewId, "CloudParams"});
        ASSERT_NE(it, resources->Buffers.end());
        const uint8_t* mapped = static_cast<const uint8_t*>(m_Device->MapBuffer(it->second.Buffer));
        ASSERT_NE(mapped, nullptr);
        std::memcpy(&outUbo, mapped + it->second.Offset, sizeof(outUbo));
        m_Device->UnmapBuffer(it->second.Buffer);

        frame.MarkOutput(color);
        frame.Execute();
        m_Device->WaitForIdle();
    };

    VolumetricCloudsParamsUBO ubo0{};
    runFrame(0u, ubo0);

    constexpr float kDt = 0.05f;
    Time::Detail::SetFrameDeltaTime(kDt);
    pp.CloudsBaseSpeed = 1.0f;
    VolumetricCloudsParamsUBO ubo1{};
    runFrame(1u, ubo1);

    const float expectedStepZ = static_cast<float>(kDt * 1.0 * -(48.0 + 1.1 * 2.2));
    EXPECT_NEAR(ubo1.windAdvectStepZ, expectedStepZ, 1e-2f);
    EXPECT_NEAR(ubo1.windOffsetRelZ - ubo0.windOffsetRelZ, expectedStepZ, 1e-2f);

    rs.Shutdown();
}

TEST_F(VolumetricCloudsWorldCouplingTest, VolumeNodeRebakesLightAfterProgressiveRefineConvergesAndOnLightStepsEdit)
{
    RenderServices rs;
    ASSERT_TRUE(rs.Initialize(m_Device.get()));

    const uint64_t worldId = 0u;
    const uint32_t camId = rs.Views().AllocateCamera("CloudLightBakeCam");
    const ViewId viewId = rs.Views().AllocateView("CloudLightBakeTest", camId);
    rs.Views().SetViewRenderLayerMask(viewId, RenderLayerMask::Default());
    rs.Views().SetViewTargets(viewId, 0, 0, 0, ViewClearConfig{});
    rs.Views().SetViewWorldPaused(viewId, false);

    CameraData cam{};
    cam.view = Mathematics::Matrix4x4::Identity();
    cam.proj = Mathematics::Matrix4x4::PerspectiveReverseZ(1.0471976f, 1.0f, 0.5f, 600.0f);
    cam.viewProj = cam.proj;
    SetCameraEye(cam, Mathematics::WorldPosition{0.0, 10.0, 0.0});
    rs.Views().SetCameraData(camId, cam, CameraRanges{0.5f, 600.0f});

    PostProcessSettings pp{};
    pp.CloudsDensityMultiplier = 1.0f;
    pp.CloudsAltitude = 1500.0f;
    pp.CloudsThickness = 1500.0f;
    pp.CloudsRadius = 12000.0f;
    pp.CloudsNumStepsLight = 8;
    pp.CloudsTimeScale = 0.0f;
    rs.Views().SetViewPostProcessOverride(viewId, pp);

    Pipeline::RenderPipelineNodeRegistry registry;
    Pipeline::Nodes::RegisterEngineNodeTypes(registry);
    Pipeline::RenderPipelineBlueprint bp{};
    bp.schemaVersion = 1;
    bp.pipelineName = "CloudLightBakeTest";
    bp.resources.push_back(
        {"CloudParams",
         R"({"kind":"buffer","scope":"perView","memoryUsage":"deviceLocal","usage":["uniform"],"size":{"bytes":528}})"});
    {
        Pipeline::RenderPipelineBlueprint::Pass p{};
        p.id = "VolumetricCloudsParamsUpload";
        p.type = "VolumetricCloudsParamsUpload";
        p.perView = true;
        p.passJson = R"({"id":"VolumetricCloudsParamsUpload","type":"VolumetricCloudsParamsUpload","buffer":"CloudParams"})";
        bp.passes.push_back(p);
    }
    {
        Pipeline::RenderPipelineBlueprint::Pass p{};
        p.id = "VolumetricCloudsVolume";
        p.type = "VolumetricCloudsVolume";
        p.perView = true;
        p.passJson = R"({"id":"VolumetricCloudsVolume","type":"VolumetricCloudsVolume","cloudParams":"CloudParams"})";
        bp.passes.push_back(p);
    }
    bp.outputs.push_back({"FinalColor", "View.Resolve"});

    Pipeline::RenderPipelineInstance instance(rs, registry);
    instance.SetBlueprint(bp);

    TextureDesc colorDesc{};
    colorDesc.width = 64;
    colorDesc.height = 64;
    colorDesc.format = static_cast<uint32_t>(TextureFormat::RGBA8_UNORM);
    colorDesc.usage = static_cast<uint32_t>(TextureUsage::RenderTarget | TextureUsage::ShaderResource);
    TextureDesc depthDesc{};
    depthDesc.width = 64;
    depthDesc.height = 64;
    depthDesc.format = static_cast<uint32_t>(TextureFormat::D32_FLOAT);
    depthDesc.usage = static_cast<uint32_t>(TextureUsage::DepthStencil | TextureUsage::ShaderResource);

    RenderGraph::RGResourcePool persistent(m_Device.get());
    RenderGraph::RGTransientPool transient(m_Device.get());
    RenderGraph::RGUploadRing ring(m_Device.get(), 2, 262144);
    RenderGraph::RGFrame frame(m_Device.get(), &persistent, &transient, &ring);

    struct FrameResult
    {
        VolumetricCloudsParamsUBO Ubo{};
        bool BakeNearField = false;
        bool BakeFarField = false;
        bool BakeNearLight = false;
        bool BakeFarLight = false;
        bool BakeNearDiffuse = false;
        bool BakeFarDiffuse = false;
    };

    auto runFrame = [&](uint64_t frameIndex) -> FrameResult
    {
        FrameResult out{};
        frame.BeginFrame(frameIndex);
        const RenderGraph::RGTexture color = frame.ImportPersistentTexture("CLB.Color", colorDesc);
        const RenderGraph::RGTexture depth = frame.ImportPersistentTexture("CLB.Depth", depthDesc);
        rs.BeginWorldDrawFrame();
        rs.Views().SetViewPostProcessOverride(viewId, pp);
        const std::vector<Pipeline::ViewTargetsRG> targets = {Pipeline::ViewTargetsRG{viewId, color, depth, {}}};
        const std::vector<ViewDesc> views(rs.Views().GetViews().begin(), rs.Views().GetViews().end());
        instance.Declare(frame, targets, views);

        const auto& graph = frame.Graph();
        for (uint32_t p = 0; p < graph.PassCount(); ++p)
        {
            const std::string_view name = graph.PassName(p);
            if (name.find("BakeNearField") != std::string_view::npos) out.BakeNearField = true;
            if (name.find("BakeFarField") != std::string_view::npos) out.BakeFarField = true;
            if (name.find("BakeNearLight") != std::string_view::npos) out.BakeNearLight = true;
            if (name.find("BakeFarLight") != std::string_view::npos) out.BakeFarLight = true;
            if (name.find("BakeNearDiffuse") != std::string_view::npos) out.BakeNearDiffuse = true;
            if (name.find("BakeFarDiffuse") != std::string_view::npos) out.BakeFarDiffuse = true;
        }
        const auto* resources = instance.FrameResourcesFor(&frame);
        const auto it = resources->Buffers.find({viewId, "CloudParams"});
        const uint8_t* mapped = static_cast<const uint8_t*>(m_Device->MapBuffer(it->second.Buffer));
        std::memcpy(&out.Ubo, mapped + it->second.Offset, sizeof(out.Ubo));
        m_Device->UnmapBuffer(it->second.Buffer);

        frame.MarkOutput(color);
        frame.Execute();
        m_Device->WaitForIdle();
        return out;
    };

    // Frame 0: initial bake at full quality.
    const FrameResult f0 = runFrame(0u);
    EXPECT_EQ(f0.Ubo.numStepsLight, 8);
    EXPECT_TRUE(f0.BakeNearLight);
    EXPECT_TRUE(f0.BakeNearDiffuse);
    EXPECT_TRUE(f0.BakeFarDiffuse);

    // Frame 1: density edit enters Preview (halves numStepsLight to 4).
    pp.CloudsDensityMultiplier = 1.2f;
    const FrameResult f1 = runFrame(1u);
    EXPECT_EQ(f1.Ubo.numStepsLight, 4);
    EXPECT_TRUE(f1.BakeNearLight);
    EXPECT_TRUE(f1.BakeNearDiffuse);

    // Frame 2: first Refining frame restores numStepsLight back to 8 and must rebake light volumes.
    const FrameResult f2 = runFrame(2u);
    EXPECT_EQ(f2.Ubo.numStepsLight, 8);
    EXPECT_TRUE(f2.BakeNearLight) << "Light volume must rebake once ProgressiveSkyRefine exits Preview";
    EXPECT_TRUE(f2.BakeFarLight) << "Far light volume must rebake once ProgressiveSkyRefine exits Preview";
    EXPECT_TRUE(f2.BakeNearDiffuse);
    EXPECT_TRUE(f2.BakeFarDiffuse);

    // Frame 3: editing Light Steps alone must rebake light volumes.
    pp.CloudsNumStepsLight = 12;
    const FrameResult f3 = runFrame(3u);
    EXPECT_EQ(f3.Ubo.numStepsLight, 12);
    EXPECT_TRUE(f3.BakeNearLight);
    EXPECT_TRUE(f3.BakeFarLight);

    // Frame 4: small Thickness change (+50 m, previously ignored by > 105 m threshold) enters Preview and rebakes fields.
    pp.CloudsThickness = 1550.0f;
    const FrameResult f4 = runFrame(4u);
    EXPECT_TRUE(f4.BakeNearField);
    EXPECT_TRUE(f4.BakeFarField);

    // Frame 5: first Refining frame after Thickness edit restores numStepsLight and rebakes light + diffuse.
    const FrameResult f5 = runFrame(5u);
    EXPECT_FALSE(f5.BakeNearField);
    EXPECT_FALSE(f5.BakeFarField);
    EXPECT_TRUE(f5.BakeNearLight);
    EXPECT_TRUE(f5.BakeFarLight);
    EXPECT_TRUE(f5.BakeNearDiffuse);
    EXPECT_TRUE(f5.BakeFarDiffuse);

    // Frame 6: stationary frame with unchanged settings skips all bakes.
    const FrameResult f6 = runFrame(6u);
    EXPECT_FALSE(f6.BakeNearField);
    EXPECT_FALSE(f6.BakeFarField);
    EXPECT_FALSE(f6.BakeNearLight);
    EXPECT_FALSE(f6.BakeFarLight);
    EXPECT_FALSE(f6.BakeNearDiffuse);
    EXPECT_FALSE(f6.BakeFarDiffuse);

    rs.Shutdown();
}

TEST_F(VolumetricCloudsWorldCouplingTest, ShadowSpanUsesLayerThicknessAndPanoramaScalesWithThickness)
{
    const TextureHandle shapeNoise = MakeNoiseVolume(255u);
    const TextureHandle detailNoise = MakeNoiseVolume(255u);

    // Shadow span test: low sun (sin elevation = 0.1) through a 50 m deck => true path ~= 500 m,
    // not entry+exit ~= 600 m.
    VolumetricCloudsParamsUBO shadowUbo{};
    shadowUbo.cloudBase = 900.0f;
    shadowUbo.thickness = 50.0f;
    shadowUbo.densityMultiplier = 1.0f;
    shadowUbo.cloudDensityMult = 0.002f;
    shadowUbo.cloudSigma = 1.0f;
    shadowUbo.cascadeBaseY = 800.0f;
    shadowUbo.cascadeHeightY = 200.0f;
    shadowUbo.sunDirX = 0.0f;
    shadowUbo.sunDirY = 0.1f;
    shadowUbo.sunDirZ = std::sqrt(0.99f);
    shadowUbo.sunIntensity = 5.0f;

    const CloudDispatchParamsBlock shadowParams{{0.0f, 2.0f, 0.0f}, 100.0f, 0.0f, 0.0f};
    const std::vector<uint16_t> shadow = RunCloudCompute(
        "Shaders/volumetric_clouds_shadow.shaderpkg", TextureFormat::R16_FLOAT, 1u,
        shadowParams, shadowUbo, shapeNoise, detailNoise);
    const size_t centre = (kGridSize / 2u) * kGridSize + (kGridSize / 2u);
    const float trShadow = glm::unpackHalf1x16(shadow[centre]);
    const float solar = std::exp(-0.104f);
    const float expectedShadow =
        0.55f * std::pow(solar, 6.0f) + 0.34f * solar + 0.11f * std::sqrt(solar);
    EXPECT_NEAR(trShadow, expectedShadow, 0.015f);

    // Panorama slice-length test: thicker deck must produce lower transmittance than thin deck.
    VolumetricCloudsParamsUBO thinPano{};
    thinPano.cloudBase = 900.0f;
    thinPano.thickness = 400.0f;
    thinPano.densityMultiplier = 1.0f;
    thinPano.cloudDensityMult = 0.001f;
    thinPano.cloudSigma = 1.0f;
    thinPano.cascadeBaseY = 800.0f;
    thinPano.cascadeHeightY = 2000.0f;
    thinPano.sunDirX = 0.0f;
    thinPano.sunDirY = 0.8f;
    thinPano.sunDirZ = 0.6f;
    thinPano.sunIntensity = 5.0f;

    VolumetricCloudsParamsUBO thickPano = thinPano;
    thickPano.thickness = 1600.0f;

    const CloudDispatchParamsBlock panoParams{{0.0f, 2.0f, 0.0f}, 0.0f, 0.0f, 0.0f};
    const std::vector<uint16_t> panoThin = RunCloudCompute(
        "Shaders/volumetric_clouds_panorama.shaderpkg", TextureFormat::R16G16B16A16_FLOAT, 4u,
        panoParams, thinPano, shapeNoise, detailNoise);
    const std::vector<uint16_t> panoThick = RunCloudCompute(
        "Shaders/volumetric_clouds_panorama.shaderpkg", TextureFormat::R16G16B16A16_FLOAT, 4u,
        panoParams, thickPano, shapeNoise, detailNoise);
    const size_t zenith = 2u * kGridSize + (kGridSize / 2u);
    const float trThin = glm::unpackHalf1x16(panoThin[zenith * 4 + 3]);
    const float trThick = glm::unpackHalf1x16(panoThick[zenith * 4 + 3]);
    EXPECT_LT(trThick, trThin - 0.15f);

    m_Device->DestroyTexture(detailNoise);
    m_Device->DestroyTexture(shapeNoise);
}

TEST(TailfinCloudNoiseTests, CloudAdvectionCouplesToWorldWindAndSnapsCascadeCenters)
{
    const TailfinCloudAdvection noWind =
        ComputeTailfinCloudAdvection(0.0, 0.0, 10.0f, 1.0f, false, 0.0f, 1.1f);
    EXPECT_DOUBLE_EQ(noWind.WindMetersX, 800.0);
    EXPECT_DOUBLE_EQ(noWind.WindMetersZ, -560.0);

    const TailfinCloudAdvection nearZeroWind =
        ComputeTailfinCloudAdvection(0.0, 0.0, 10.0f, 1.0f, true, 0.0f, 1e-6f);
    EXPECT_DOUBLE_EQ(nearZeroWind.WindMetersX, 800.0);
    EXPECT_DOUBLE_EQ(nearZeroWind.WindMetersZ, -560.0);

    // Hemlock global WindVolume: direction=(0, 0, 1), speed=1.1 -> driftDir=(0, -(48 + 1.1 * 2.2)).
    const TailfinCloudAdvection hemlock =
        ComputeTailfinCloudAdvection(0.0, 0.0, 100.0f, 0.25f, true, 0.0f, 1.1f);
    EXPECT_NEAR(hemlock.WindMetersX, 0.0, 1e-6);
    EXPECT_NEAR(hemlock.WindMetersZ, 100.0 * 0.25 * -(48.0 + 1.1 * 2.2), 1e-3);
    EXPECT_FLOAT_EQ(hemlock.NearCenterRelX, 0.0f);
    EXPECT_FLOAT_EQ(hemlock.NearCenterRelZ, 0.0f);

    const TailfinCloudAdvection hemlockSnapped =
        ComputeTailfinCloudAdvection(0.0, 0.0, 110.0f, 0.25f, true, 0.0f, 1.1f);
    EXPECT_NEAR(hemlockSnapped.WindMetersZ, -1386.55, 1e-2);
    EXPECT_FLOAT_EQ(hemlockSnapped.NearCenterRelZ, -2560.0f);
}

TEST(TailfinCloudNoiseTests, QualityTiersScaleMarchDetailAndLocalLightParams)
{
    struct ExpectedTier
    {
        int32 quality;
        int32 maxSteps;
        float stepScale;
        float detailLodScale;
        float localLightDist;
    };
    const ExpectedTier cases[] = {
        {0, 40, 1.35f, 0.55f, 0.0f},
        {1, 64, 1.0f, 1.0f, 4500.0f},
        {2, 96, 0.78f, 1.45f, 12000.0f},
        {3, 132, 0.62f, 1.82f, 24000.0f},
        {-2, 40, 1.35f, 0.55f, 0.0f},
        {99, 132, 0.62f, 1.82f, 24000.0f},
    };
    for (const ExpectedTier& c : cases)
    {
        PostProcessSettings settings{};
        settings.CloudsQuality = c.quality;
        VolumetricCloudsParamsUBO ubo{};
        FillVolumetricCloudsParamsUBO(settings, ubo);
        EXPECT_EQ(ubo.marchMaxSteps, c.maxSteps);
        EXPECT_FLOAT_EQ(ubo.marchStepScale, c.stepScale);
        EXPECT_FLOAT_EQ(ubo.detailLodScale, c.detailLodScale);
        EXPECT_FLOAT_EQ(ubo.localLightDist, c.localLightDist);
    }
}

TEST(TailfinCloudNoiseTests, ToroidalCloudWindowReusesInteriorAndInsetsLightAlongSun)
{
    constexpr float kSpan = static_cast<float>(kTailfinNearCascadeSide) * kTailfinNearCascadeSpacing;
    constexpr float kSnap = kTailfinNearCascadeSpacing * 16.0f;

    TailfinCloudWindow win{};
    // Initial move: full bake (empty keep boxes).
    EXPECT_TRUE(win.Move(0.0f, 0.0f, false, false, 0.5f, 0.5f, 0.0f, 2000.0f));
    EXPECT_FLOAT_EQ(win.CenterX, 0.0f);
    EXPECT_FLOAT_EQ(win.OriginX, 0.0f);
    EXPECT_FLOAT_EQ(win.WrapX, 0.0f);
    EXPECT_FLOAT_EQ(win.KeepField[2], 0.0f);
    EXPECT_FLOAT_EQ(win.KeepLight[2], 0.0f);

    // Sub-snap move: no rebuild.
    EXPECT_FALSE(win.Move(kSnap * 0.2f, 0.0f, false, false, 0.5f, 0.5f, 0.0f, 2000.0f));

    // One-snap shift in +X: reuses interior [0, 1 - dx] for field, and insets light on +X along sun.
    EXPECT_TRUE(win.Move(kSnap, 0.0f, false, false, 0.5f, 0.5f, 0.0f, 2000.0f));
    const float dx = kSnap / kSpan;
    EXPECT_FLOAT_EQ(win.CenterX, kSnap);
    EXPECT_FLOAT_EQ(win.OriginX, 0.0f);
    EXPECT_NEAR(win.WrapX, dx, 1e-6f);
    EXPECT_FLOAT_EQ(win.KeepField[0], 0.0f);
    EXPECT_FLOAT_EQ(win.KeepField[1], 0.0f);
    EXPECT_NEAR(win.KeepField[2], 1.0f - dx, 1e-6f);
    EXPECT_FLOAT_EQ(win.KeepField[3], 1.0f);
    EXPECT_GT(win.KeepLight[0], win.KeepField[0]);
    EXPECT_LT(win.KeepLight[2], win.KeepField[2]);

    // Full invalidation when jumping >= 1 span.
    EXPECT_TRUE(win.Move(kSnap + kSpan, 0.0f, false, false, 0.5f, 0.5f, 0.0f, 2000.0f));
    EXPECT_FLOAT_EQ(win.KeepField[0], 0.0f);
    EXPECT_FLOAT_EQ(win.KeepField[2], 0.0f);
    EXPECT_FLOAT_EQ(win.KeepLight[2], 0.0f);

    // resetField zeroes keep boxes even without movement.
    EXPECT_TRUE(win.Move(kSnap + kSpan, 0.0f, true, false, 0.5f, 0.5f, 0.0f, 2000.0f));
    EXPECT_FLOAT_EQ(win.KeepField[2], 0.0f);
    EXPECT_FLOAT_EQ(win.KeepLight[2], 0.0f);
}

TEST(TailfinCloudNoiseTests, CloudMotionProducesShearLiftAndEddyAndFreezesAtZeroTime)
{
    const TailfinCloudMotion m0 = ComputeTailfinCloudMotion(0.2f, 0.1f, 12.0f, -8.0f, 0.0);
    const TailfinCloudMotion m1 = ComputeTailfinCloudMotion(0.2f, 0.1f, 12.0f, -8.0f, 120.0);
    const TailfinCloudMotion m1Repeat = ComputeTailfinCloudMotion(0.2f, 0.1f, 12.0f, -8.0f, 120.0);

    for (int i = 0; i < 4; ++i)
    {
        EXPECT_TRUE(std::isfinite(m0.Flow[i]));
        EXPECT_TRUE(std::isfinite(m1.Flow[i]));
        EXPECT_TRUE(std::isfinite(m1.Eddy[i]));
        EXPECT_FLOAT_EQ(m1.Flow[i], m1Repeat.Flow[i]);
        EXPECT_FLOAT_EQ(m1.Eddy[i], m1Repeat.Eddy[i]);
    }
    EXPECT_NE(m0.Flow[0], m1.Flow[0]);
    EXPECT_NE(m0.Flow[1], m1.Flow[1]);
    EXPECT_NE(m0.Eddy[0], m1.Eddy[0]);
    EXPECT_NE(m0.Eddy[1], m1.Eddy[1]);
}

} // namespace
