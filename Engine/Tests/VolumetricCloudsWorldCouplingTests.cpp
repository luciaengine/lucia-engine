// GPU compute and integration tests for VolumetricClouds world coupling:
// orthographic cloud shadow map (volumetric_clouds_shadow.shaderpkg),
// upper-hemisphere IBL cloud panorama (volumetric_clouds_panorama.shaderpkg),
// and SkyEnvironmentSource::SetCloudPanorama digest tracking.
#include <gtest/gtest.h>

#include "Components/Rendering/SkyEnvironment.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECSModules/Rendering/Systems/SkyEnvironmentSystem.h"
#include "Engine/Rendering/RenderOrigin.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/ShadowMapRenderFeature.h"
#include "Engine/Rendering/SkyRenderFeature.h"
#include "Engine/Rendering/SkyEnvironmentSource.h"
#include "Engine/Rendering/TailfinCloudNoise.h"
#include "Engine/Rendering/VolumetricCloudsParamsUBO.h"
#include "Mathematics/WorldPosition.h"
#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/Pipeline/PipelineTypes.h"
#include "Rendering/ShaderCache/ShaderPackageIO.h"
#include "Rendering/Utils/TextureUploadHelpers.h"
#include "TestDeviceHelper.h"

#include <glm/gtc/packing.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <bit>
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
        {0, 32, 1.35f, 0.55f, 0.0f},
        {1, 48, 1.0f, 1.0f, 4500.0f},
        {2, 72, 0.78f, 1.45f, 12000.0f},
        {3, 96, 0.62f, 1.82f, 24000.0f},
        {-2, 32, 1.35f, 0.55f, 0.0f},
        {99, 96, 0.62f, 1.82f, 24000.0f},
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

} // namespace
