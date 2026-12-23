#include "Components/Rendering/RuntimeVirtualTextureVolume.h"
#include "Components/SceneEntityTag.h"
#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "ECS/Entity.h"
#include "Engine/Rendering/RenderServices.h"
#include "EngineTestShaderSetup.h"
#include "Engine/Rendering/RuntimeVirtualTexture/RuntimeVirtualTextureFeature.h"
#include "Engine/Rendering/RuntimeVirtualTexture/RuntimeVirtualTextureVolumeResolver.h"
#include "Engine/Rendering/TextureService.h"
#include "Mathematics/MatrixOps.h"
#include "Mathematics/WorldPosition.h"
#include "Rendering/Camera/CameraTypes.h"
#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
#include "Rendering/Core/RenderGraph/RGResourcePool.h"
#include "Rendering/Core/RenderGraph/RGTransientPool.h"
#include "Rendering/Core/RenderGraph/RGUploadRing.h"
#include "Rendering/Common/Utils.h"
#include "Scene/SceneIO.h"
#include "Scene/SceneSchemaRegistry.h"
#include "Scene/SceneValue.h"
#include "TestCameraEye.h"
#include "TestDeviceHelper.h"
#include "TemporaryWorkspaceEngineFixture.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

using namespace GameEngine;

namespace
{

std::string Lowercase(std::string text)
{
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c)
    { return static_cast<char>(std::tolower(c)); });
    return text;
}

TEST(RuntimeVirtualTextureFeatureTest, AuthoredVolumeSchemaRoundTripsHandlesAndSettings)
{
    Scene::EnsureBuiltInSchemasRegistered();
    const Scene::ISceneComponentSchema* schema = Scene::SceneSchemaRegistry::Find("RuntimeVirtualTextureVolume");
    ASSERT_NE(schema, nullptr);
    EXPECT_EQ(schema->GetOwnedComponentType(), ECS::GetComponentTypeId<Components::RuntimeVirtualTextureVolume>());

    ECS::World world;
    ECS::EntityHandle source = world.Create(Components::SceneEntityTag{"rvt-source"}).GetHandle();
    Components::RuntimeVirtualTextureVolume authored{};
    authored.Enabled = true;
    authored.Projection = Components::RuntimeVirtualTextureProjection::YZ;
    authored.PageCountX = 2u;
    authored.PageCountY = 3u;
    authored.MaxMipLevels = 5u;
    authored.PhysicalPages = 12u;
    const GUID weightGuid(std::string("11111111-1111-1111-1111-111111111111"));
    const GUID layerGuid(std::string("22222222-2222-2222-2222-222222222222"));
    authored.WeightMap.Set(weightGuid);
    authored.Layers[1].Set(layerGuid);
    authored.LayerTiling[1] = 2.5f;
    authored.LayerWeight[1] = 0.75f;
    authored.LayerWeightChannel[1] = 2;
    world.AddComponentImmediate(source, authored);

    std::vector<std::string> lines{};
    schema->Serialize(world, source, Scene::SceneWriteContext::WithoutWorld(), lines);
    ASSERT_FALSE(lines.empty());

    ECS::EntityHandle destination = world.Create(Components::SceneEntityTag{"rvt-destination"}).GetHandle();
    const Scene::SceneReadContext readContext{};
    const std::string prefix = "RuntimeVirtualTextureVolume.";
    for (const std::string& line : lines)
    {
        const size_t equals = line.find('=');
        ASSERT_NE(equals, std::string::npos) << line;
        const size_t keyStart = line.rfind(prefix, equals);
        ASSERT_NE(keyStart, std::string::npos) << line;
        const std::string property = Lowercase(std::string(Scene::TrimSceneWhitespace(
            std::string_view(line).substr(keyStart + prefix.size(), equals - keyStart - prefix.size()))));
        const std::string value(Scene::TrimSceneWhitespace(std::string_view(line).substr(equals + 1)));
        std::string error;
        ASSERT_TRUE(schema->ApplyProperty(world, destination, readContext, property, value, &error))
            << line << ": " << error;
    }

    const auto* loaded = world.GetComponent<Components::RuntimeVirtualTextureVolume>(destination);
    ASSERT_NE(loaded, nullptr);
    EXPECT_EQ(loaded->Enabled, authored.Enabled);
    EXPECT_EQ(loaded->Projection, authored.Projection);
    EXPECT_EQ(loaded->PageCountX, authored.PageCountX);
    EXPECT_EQ(loaded->PageCountY, authored.PageCountY);
    EXPECT_EQ(loaded->MaxMipLevels, authored.MaxMipLevels);
    EXPECT_EQ(loaded->PhysicalPages, authored.PhysicalPages);
    EXPECT_EQ(loaded->WeightMap.ToGuid(), weightGuid);
    EXPECT_EQ(loaded->Layers[1].ToGuid(), layerGuid);
    EXPECT_TRUE(loaded->Layers[0].IsNull());
    EXPECT_FLOAT_EQ(loaded->LayerTiling[1], 2.5f);
    EXPECT_FLOAT_EQ(loaded->LayerWeight[1], 0.75f);
    EXPECT_EQ(loaded->LayerWeightChannel[1], 2);

    std::vector<std::pair<GUID, std::string>> references{};
    schema->EnumerateAssetReferences(world, destination, [&](const GUID& guid, AssetType type,
                                                             std::string_view, std::string_view property)
    {
        EXPECT_EQ(type, AssetType::Texture);
        references.emplace_back(guid, std::string(property));
    });
    ASSERT_EQ(references.size(), 2u);
    EXPECT_EQ(references[0].first, weightGuid);
    EXPECT_EQ(references[0].second, "weightmap");
    EXPECT_EQ(references[1].first, layerGuid);
    EXPECT_EQ(references[1].second, "layer1");
}

TEST(RuntimeVirtualTextureFeatureTest, AuthoredVolumeSchemaRejectsInvalidValuesAndUnknownFields)
{
    Scene::EnsureBuiltInSchemasRegistered();
    const Scene::ISceneComponentSchema* schema = Scene::SceneSchemaRegistry::Find("RuntimeVirtualTextureVolume");
    ASSERT_NE(schema, nullptr);
    ECS::World world;
    ECS::EntityHandle entity = world.Create(Components::SceneEntityTag{"rvt-invalid"}).GetHandle();
    const Scene::SceneReadContext context{};
    std::string error;
    EXPECT_FALSE(schema->ApplyProperty(world, entity, context, "projection", "sideways", &error));
    EXPECT_FALSE(error.empty());
    EXPECT_FALSE(schema->ApplyProperty(world, entity, context, "pagecountx", "0", &error));
    EXPECT_FALSE(schema->ApplyProperty(world, entity, context, "physicalpages", "257", &error));
    EXPECT_FALSE(schema->ApplyProperty(world, entity, context, "layer0tiling", "0", &error));
    EXPECT_FALSE(schema->ApplyProperty(world, entity, context, "layer0weight", "-1", &error));
    EXPECT_FALSE(schema->ApplyProperty(world, entity, context, "layer0weightchannel", "4", &error));
    EXPECT_FALSE(schema->ApplyProperty(world, entity, context, "unknown", "1", &error));
    EXPECT_EQ(world.GetComponent<Components::RuntimeVirtualTextureVolume>(entity), nullptr);
    EXPECT_TRUE(schema->AddDefault(world, entity, &error));
    EXPECT_NE(world.GetComponent<Components::RuntimeVirtualTextureVolume>(entity), nullptr);
    EXPECT_TRUE(schema->Remove(world, entity));
    EXPECT_EQ(world.GetComponent<Components::RuntimeVirtualTextureVolume>(entity), nullptr);
}

} // namespace

namespace
{

Rendering::TextureHandle CreateSolidRgba8(Rendering::IDevice& device, uint8_t r, uint8_t g, uint8_t b, uint8_t a)
{
    Rendering::TextureDesc textureDesc{};
    textureDesc.width = 8u;
    textureDesc.height = 8u;
    textureDesc.depth = 1u;
    textureDesc.mipLevels = 1u;
    textureDesc.arrayLayers = 1u;
    textureDesc.sampleCount = 1u;
    textureDesc.format = static_cast<uint32_t>(Rendering::TextureFormat::RGBA8_UNORM);
    textureDesc.usage = static_cast<uint32_t>(Rendering::TextureUsage::ShaderResource | Rendering::TextureUsage::TransferDst);
    textureDesc.debugName = "RvtFeatureTest.Source";
    const Rendering::TextureHandle texture = device.CreateTexture(textureDesc);
    if (!texture.IsValid())
        return texture;
    std::array<uint8_t, 8u * 8u * 4u> pixels{};
    for (size_t i = 0u; i < pixels.size(); i += 4u)
    {
        pixels[i + 0u] = r;
        pixels[i + 1u] = g;
        pixels[i + 2u] = b;
        pixels[i + 3u] = a;
    }
    Rendering::BufferDesc stagingDesc{};
    stagingDesc.size = pixels.size();
    stagingDesc.usage = static_cast<uint32_t>(Rendering::BufferUsage::TransferSrc);
    stagingDesc.memoryUsage = Rendering::BufferMemoryUsage::Upload;
    const Rendering::BufferHandle staging = device.CreateBuffer(stagingDesc);
    if (!staging.IsValid())
    {
        device.DestroyTexture(texture);
        return {};
    }
    device.UpdateBuffer(staging, 0u, pixels.size(), pixels.data());
    std::unique_ptr<Rendering::CommandList> commands = device.CreateCommandList(Rendering::IDevice::QueueType::Graphics);
    if (!commands)
    {
        device.DestroyBuffer(staging);
        device.DestroyTexture(texture);
        return {};
    }
    commands->Begin();
    commands->CopyBufferToTextureSubresource(staging, texture, 0u, 0u, 8u, 8u, 0u, 8u * 4u);
    commands->Barrier(Rendering::ResourceBarrier::CreateTextureBarrier(
        texture, Rendering::ResourceState::CopyDest, Rendering::ResourceState::ShaderResource, 0u, 1u, 0u, 1u));
    commands->End();
    device.ExecuteCommandLists({commands.get()});
    device.WaitForIdle();
    device.DestroyBuffer(staging);
    return texture;
}

std::array<uint8_t, 4> ReadCacheTexel(Rendering::IDevice& device, Rendering::TextureHandle cache, uint32_t layer,
                                     uint32_t x, uint32_t y, uint32_t width, uint32_t height)
{
    const size_t byteCount = static_cast<size_t>(width) * height * 4u;
    const Rendering::BufferHandle readback = device.CreateReadbackBuffer(byteCount, "RvtFeatureTest.Readback");
    std::array<uint8_t, 4> result{};
    if (!readback.IsValid())
        return result;
    std::unique_ptr<Rendering::CommandList> commands = device.CreateCommandList(Rendering::IDevice::QueueType::Graphics);
    if (!commands)
    {
        device.DestroyBuffer(readback);
        return result;
    }
    commands->Begin();
    commands->Barrier(Rendering::ResourceBarrier::CreateTextureBarrier(
        cache, Rendering::ResourceState::UnorderedAccess, Rendering::ResourceState::CopySource, 0u, 1u, layer, 1u));
    commands->CopyTextureSubresourceToBuffer(cache, 0u, layer, readback, width, height);
    commands->Barrier(Rendering::ResourceBarrier::CreateTextureBarrier(
        cache, Rendering::ResourceState::CopySource, Rendering::ResourceState::UnorderedAccess, 0u, 1u, layer, 1u));
    commands->End();
    device.ExecuteCommandLists({commands.get()});
    device.WaitForIdle();
    if (const auto* mapped = static_cast<const uint8_t*>(device.MapBuffer(readback)))
    {
        const size_t offset = (static_cast<size_t>(y) * width + x) * 4u;
        std::memcpy(result.data(), mapped + offset, 4u);
        device.UnmapBuffer(readback);
    }
    device.DestroyBuffer(readback);
    return result;
}

class RuntimeVirtualTextureFeatureGpuFixture : public Testing::TemporaryWorkspaceEngineFixture
{
  protected:
    void SetUp() override
    {
        TemporaryWorkspaceEngineFixture::SetUp();
        if (HasFatalFailure())
            return;
        // EngineCore installs its workspace shader resolver during Initialize. The temporary workspace has no
        // staged shader packages, so resolve against the build directory where this suite's packages are staged.
        Rendering::Utils::SetShaderPathResolver(&Testing::EngineTestShaderPathResolver);
        device = CreateVulkanDeviceFast();
        if (!device)
            GTEST_SKIP() << "No Vulkan device available";
        ASSERT_TRUE(services.Initialize(device.get()));
        servicesInitialized = true;
        persistentPool = std::make_unique<Rendering::RenderGraph::RGResourcePool>(device.get());
        transientPool = std::make_unique<Rendering::RenderGraph::RGTransientPool>(device.get());
        uploadRing = std::make_unique<Rendering::RenderGraph::RGUploadRing>(device.get(), 4u, 256u * 1024u);
        frame = std::make_unique<Rendering::RenderGraph::RGFrame>(
            device.get(), persistentPool.get(), transientPool.get(), uploadRing.get());
    }

    void TearDown() override
    {
        if (frame)
        {
            frame->WaitForPendingWork();
            frame.reset();
        }
        feature.reset();
        uploadRing.reset();
        transientPool.reset();
        persistentPool.reset();
        if (servicesInitialized)
        {
            services.Shutdown();
            servicesInitialized = false;
        }
        if (device)
        {
            device->WaitForIdle();
            device->Shutdown();
            device.reset();
        }
        TemporaryWorkspaceEngineFixture::TearDown();
    }

    void SubmitAndRetire(uint64_t frameIndex, Rendering::RenderGraph::RGFrame& submitted)
    {
        submitted.Execute();
        const Rendering::IDevice::GpuSyncToken token = submitted.SubmissionToken();
        feature->OnFrameSubmittedRG(submitted, token);
        feature->OnFrameStreamRetiredRG(submitted);
        (void)frameIndex;
    }

    std::unique_ptr<Rendering::IDevice> device;
    Engine::Renderer::RenderServices services;
    bool servicesInitialized = false;
    std::unique_ptr<Rendering::RenderGraph::RGResourcePool> persistentPool;
    std::unique_ptr<Rendering::RenderGraph::RGTransientPool> transientPool;
    std::unique_ptr<Rendering::RenderGraph::RGUploadRing> uploadRing;
    std::unique_ptr<Rendering::RenderGraph::RGFrame> frame;
    std::unique_ptr<Engine::Renderer::RuntimeVirtualTextureFeature> feature;
};

} // namespace

TEST_F(RuntimeVirtualTextureFeatureGpuFixture, ResolverUsesResidentTextureHandlesAndTracksRevisions)
{
    Engine::Renderer::TextureService& textures = services.Textures();

    const GUID weightGuid = GUID::Generate();
    const GUID layerGuid = GUID::Generate();
    const Rendering::TextureHandle weight = CreateSolidRgba8(*device, 255u, 255u, 255u, 255u);
    const Rendering::TextureHandle layer = CreateSolidRgba8(*device, 255u, 0u, 0u, 255u);
    ASSERT_TRUE(weight.IsValid());
    ASSERT_TRUE(layer.IsValid());
    textures.PublishExternalTexture(weightGuid, weight, Engine::Renderer::TextureService::ExternalTextureView::Texture2D);
    textures.PublishExternalTexture(layerGuid, layer, Engine::Renderer::TextureService::ExternalTextureView::Texture2D);

    ECS::World world;
    const ECS::EntityHandle entity = world.CreateEntity();
    Components::RuntimeVirtualTextureVolume volume{};
    volume.PageCountX = 2u;
    volume.PageCountY = 1u;
    volume.MaxMipLevels = 2u;
    volume.PhysicalPages = 3u;
    volume.WeightMap.Set(weightGuid);
    volume.Layers[0].Set(layerGuid);
    volume.LayerWeight[0] = 0.5f;
    volume.LayerWeightChannel[0] = 1;
    world.AddComponentImmediate(entity, volume);
    Components::WorldTransform transform{};
    transform.Position = Mathematics::WorldPosition::FromVector3(Mathematics::Vector3(1.0f, 2.0f, 3.0f));
    transform.Basis[0].x = 4.0f;
    transform.Basis[1].y = 6.0f;
    transform.Basis[2].z = 2.0f;
    transform.Version = 1u;
    world.AddComponentImmediate(entity, transform);

    std::vector<Engine::Renderer::RuntimeVirtualTextureVolumeSource> sources{};
    Engine::Renderer::RuntimeVirtualTextureVolumeResolver::Extract(world, textures, 42u, sources);
    ASSERT_EQ(sources.size(), 1u);
    const auto& source = sources[0];
    EXPECT_EQ(source.WorldId, 42u);
    EXPECT_EQ(source.EntityKey, entity.Bits());
    EXPECT_TRUE(source.SourcesReady);
    EXPECT_TRUE(source.HasLayer);
    EXPECT_EQ(source.WeightMap, weight);
    EXPECT_EQ(source.Layers[0], layer);
    EXPECT_EQ(source.Layers[1], textures.GetDefaultWhiteTexture());
    EXPECT_EQ(source.LayerConfigs[0].Weight, 0.5f);
    EXPECT_EQ(source.LayerConfigs[0].WeightSource, Engine::Renderer::RuntimeVirtualTextureWeightSource::SplatGreen);
    EXPECT_EQ(source.LayerConfigs[1].Weight, 0.0f);
    EXPECT_GT(source.WeightRevision, 0u);
    EXPECT_GT(source.LayerRevisions[0], 0u);
    EXPECT_FLOAT_EQ(source.Desc.WorldMin.x, -1.0f);
    EXPECT_FLOAT_EQ(source.Desc.WorldMin.y, -1.0f);
    EXPECT_FLOAT_EQ(source.Desc.WorldMin.z, 2.0f);
    EXPECT_FLOAT_EQ(source.Desc.WorldMax.x, 3.0f);
    EXPECT_FLOAT_EQ(source.Desc.WorldMax.y, 5.0f);
    EXPECT_FLOAT_EQ(source.Desc.WorldMax.z, 4.0f);
    const uint64 firstRevision = source.LayerRevisions[0];

    textures.PublishExternalTexture(layerGuid, layer, Engine::Renderer::TextureService::ExternalTextureView::Texture2D);
    Engine::Renderer::RuntimeVirtualTextureVolumeResolver::Extract(world, textures, 42u, sources);
    ASSERT_EQ(sources.size(), 1u);
    EXPECT_GT(sources[0].LayerRevisions[0], firstRevision);

    textures.WithdrawExternalTexture(layerGuid);
    Engine::Renderer::RuntimeVirtualTextureVolumeResolver::Extract(world, textures, 42u, sources);
    ASSERT_EQ(sources.size(), 1u);
    EXPECT_FALSE(sources[0].SourcesReady);

    textures.PublishExternalTexture(layerGuid, layer, Engine::Renderer::TextureService::ExternalTextureView::Texture2D);
    Engine::Renderer::RuntimeVirtualTextureVolumeResolver::Extract(world, textures, 42u, sources);
    ASSERT_EQ(sources.size(), 1u);
    EXPECT_TRUE(sources[0].SourcesReady);

    auto* authored = world.GetComponentForWrite<Components::RuntimeVirtualTextureVolume>(entity);
    ASSERT_NE(authored, nullptr);
    authored->WeightMap.Clear();
    Engine::Renderer::RuntimeVirtualTextureVolumeResolver::Extract(world, textures, 42u, sources);
    ASSERT_EQ(sources.size(), 1u);
    EXPECT_FALSE(sources[0].SourcesReady);
    authored->LayerWeightChannel[0] = Components::kRuntimeVirtualTextureConstantWeightChannel;
    Engine::Renderer::RuntimeVirtualTextureVolumeResolver::Extract(world, textures, 42u, sources);
    ASSERT_EQ(sources.size(), 1u);
    EXPECT_TRUE(sources[0].SourcesReady);
    EXPECT_EQ(sources[0].WeightMap, textures.GetDefaultWhiteTexture());

    textures.WithdrawExternalTexture(weightGuid);
    textures.WithdrawExternalTexture(layerGuid);
    device->WaitForIdle();
    device->DestroyTexture(layer);
    device->DestroyTexture(weight);
}

TEST_F(RuntimeVirtualTextureFeatureGpuFixture, ProjectsRealTexturesPublishesAfterRetirementAndInvalidatesOnRevision)
{
    feature = std::make_unique<Engine::Renderer::RuntimeVirtualTextureFeature>();
    feature->Initialize(device.get());
    Engine::Renderer::TextureService& textures = services.Textures();
    const GUID weightGuid = GUID::Generate();
    const GUID redGuid = GUID::Generate();
    const GUID blueGuid = GUID::Generate();
    const Rendering::TextureHandle white = CreateSolidRgba8(*device, 255u, 255u, 255u, 255u);
    const Rendering::TextureHandle red = CreateSolidRgba8(*device, 255u, 0u, 0u, 255u);
    const Rendering::TextureHandle blue = CreateSolidRgba8(*device, 0u, 0u, 255u, 255u);
    ASSERT_TRUE(white.IsValid());
    ASSERT_TRUE(red.IsValid());
    ASSERT_TRUE(blue.IsValid());
    textures.PublishExternalTexture(weightGuid, white, Engine::Renderer::TextureService::ExternalTextureView::Texture2D);
    textures.PublishExternalTexture(redGuid, red, Engine::Renderer::TextureService::ExternalTextureView::Texture2D);
    textures.PublishExternalTexture(blueGuid, blue, Engine::Renderer::TextureService::ExternalTextureView::Texture2D);

    ECS::World world;
    const ECS::EntityHandle entity = world.CreateEntity();
    Components::RuntimeVirtualTextureVolume volume{};
    volume.PageCountX = 1u;
    volume.PageCountY = 1u;
    volume.MaxMipLevels = 1u;
    volume.PhysicalPages = 2u;
    volume.WeightMap.Set(weightGuid);
    volume.Layers[0].Set(redGuid);
    volume.Layers[1].Set(blueGuid);
    volume.LayerWeight[0] = 1.0f;
    volume.LayerWeight[1] = 1.0f;
    volume.LayerWeight[2] = 1.0f;
    volume.LayerWeight[3] = 1.0f;
    world.AddComponentImmediate(entity, volume);
    Components::WorldTransform transform{};
    transform.Position = Mathematics::WorldPosition::FromVector3(Mathematics::Vector3(0.0f, 0.0f, 0.0f));
    transform.Basis[0].x = 4.0f;
    transform.Basis[1].y = 4.0f;
    transform.Basis[2].z = 4.0f;
    transform.Version = 1u;
    world.AddComponentImmediate(entity, transform);

    const Rendering::CameraId camera = services.Views().AllocateCamera("RvtFeatureTest.Camera");
    Rendering::CameraData cameraData{};
    cameraData.view = Mathematics::Matrix4x4::Identity();
    cameraData.proj = Mathematics::Matrix4x4::Identity();
    cameraData.viewProj = Mathematics::Matrix4x4::Identity();
    cameraData.cameraPos.x = 0.0f;
    cameraData.cameraPos.y = 0.0f;
    cameraData.cameraPos.z = -5.0f;
    cameraData.cameraPos.w = 1.0f;
    services.Views().SetCameraData(camera, Tests::TestCameraWithEye(cameraData), {0.1f, 1000.0f});
    const Rendering::ViewId view = services.Views().AllocateView("RvtFeatureTest.View", camera);
    services.Views().SetViewRenderLayerMask(view, Rendering::RenderLayerMask::Default());
    services.Views().SetViewWorldId(view, 42u);

    feature->ExtractVolumes(world, textures, 42u);

    frame->BeginFrame(1u);
    feature->DeclareFrameStage(*frame, services);
    Engine::Renderer::RuntimeVirtualTextureViewBinding binding{};
    ASSERT_TRUE(feature->AcquireViewResources(*frame, view, services, binding));
    ASSERT_TRUE(binding.IsValid());
    EXPECT_EQ(binding.PhysicalLayers, 2u);
    ASSERT_GE(binding.TableByteSize, 20u * sizeof(uint32));
    const uint32_t invalidLayer = Engine::Renderer::kRuntimeVirtualTextureInvalidLayer;
    uint32_t firstTableWord = 0u;
    if (const auto* mapped = static_cast<const uint8_t*>(device->MapBuffer(binding.TableBuffer)))
    {
        std::memcpy(&firstTableWord, mapped + binding.TableByteOffset + 19u * sizeof(uint32), sizeof(uint32));
        device->UnmapBuffer(binding.TableBuffer);
        EXPECT_EQ(firstTableWord, invalidLayer) << "dirty page must not enter the table before projection retires";
    }
    SubmitAndRetire(1u, *frame);

    frame->BeginFrame(2u);
    feature->DeclareFrameStage(*frame, services);
    ASSERT_TRUE(feature->AcquireViewResources(*frame, view, services, binding));
    if (const auto* mapped = static_cast<const uint8_t*>(device->MapBuffer(binding.TableBuffer)))
    {
        std::memcpy(&firstTableWord, mapped + binding.TableByteOffset + 19u * sizeof(uint32), sizeof(uint32));
        device->UnmapBuffer(binding.TableBuffer);
        EXPECT_EQ(firstTableWord, 0u) << "retired projection must publish layer 0";
    }
    SubmitAndRetire(2u, *frame);

    constexpr uint32_t kPhysicalSize = Engine::Renderer::kRuntimeVirtualTexturePhysicalSize;
    const std::array<uint8_t, 4> projected = ReadCacheTexel(*device, binding.CacheHandle, 0u,
                                                            kPhysicalSize / 2u, kPhysicalSize / 2u,
                                                            kPhysicalSize, kPhysicalSize);
    EXPECT_GT(projected[0], 100u) << "red layer must reach the projected cache";
    EXPECT_LT(projected[1], 20u);
    EXPECT_GT(projected[2], 100u) << "blue layer must reach the projected cache";

    const Rendering::TextureHandle green = CreateSolidRgba8(*device, 0u, 255u, 0u, 255u);
    ASSERT_TRUE(green.IsValid());
    textures.PublishExternalTexture(redGuid, green, Engine::Renderer::TextureService::ExternalTextureView::Texture2D);
    feature->ExtractVolumes(world, textures, 42u);

    frame->BeginFrame(3u);
    feature->DeclareFrameStage(*frame, services);
    ASSERT_TRUE(feature->AcquireViewResources(*frame, view, services, binding));
    if (const auto* mapped = static_cast<const uint8_t*>(device->MapBuffer(binding.TableBuffer)))
    {
        std::memcpy(&firstTableWord, mapped + binding.TableByteOffset + 19u * sizeof(uint32), sizeof(uint32));
        device->UnmapBuffer(binding.TableBuffer);
        EXPECT_EQ(firstTableWord, invalidLayer) << "revision change must invalidate the packed page";
    }
    SubmitAndRetire(3u, *frame);

    frame->BeginFrame(4u);
    feature->DeclareFrameStage(*frame, services);
    ASSERT_TRUE(feature->AcquireViewResources(*frame, view, services, binding));
    SubmitAndRetire(4u, *frame);
    const std::array<uint8_t, 4> reprojected = ReadCacheTexel(*device, binding.CacheHandle, 0u,
                                                               kPhysicalSize / 2u, kPhysicalSize / 2u,
                                                               kPhysicalSize, kPhysicalSize);
    EXPECT_LT(reprojected[0], 20u) << "invalidated red layer must be replaced by the new green texture";
    EXPECT_GT(reprojected[1], 100u);
    EXPECT_GT(reprojected[2], 100u);

    textures.WithdrawExternalTexture(weightGuid);
    textures.WithdrawExternalTexture(redGuid);
    textures.WithdrawExternalTexture(blueGuid);
    device->WaitForIdle();
    device->DestroyTexture(green);
    device->DestroyTexture(red);
    device->DestroyTexture(blue);
    device->DestroyTexture(white);
}


TEST_F(RuntimeVirtualTextureFeatureGpuFixture, AbortedProjectionKeepsThePageDirtyAndReleasesItsPins)
{
    feature = std::make_unique<Engine::Renderer::RuntimeVirtualTextureFeature>();
    feature->Initialize(device.get());
    Engine::Renderer::TextureService& textures = services.Textures();
    const GUID weightGuid = GUID::Generate();
    const GUID layerGuid = GUID::Generate();
    const Rendering::TextureHandle white = CreateSolidRgba8(*device, 255u, 255u, 255u, 255u);
    const Rendering::TextureHandle red = CreateSolidRgba8(*device, 255u, 0u, 0u, 255u);
    ASSERT_TRUE(white.IsValid());
    ASSERT_TRUE(red.IsValid());
    textures.PublishExternalTexture(weightGuid, white, Engine::Renderer::TextureService::ExternalTextureView::Texture2D);
    textures.PublishExternalTexture(layerGuid, red, Engine::Renderer::TextureService::ExternalTextureView::Texture2D);

    ECS::World world;
    const ECS::EntityHandle entity = world.CreateEntity();
    Components::RuntimeVirtualTextureVolume volume{};
    volume.PageCountX = 1u;
    volume.PageCountY = 1u;
    volume.MaxMipLevels = 1u;
    volume.PhysicalPages = 2u;
    volume.WeightMap.Set(weightGuid);
    volume.Layers[0].Set(layerGuid);
    volume.LayerWeight[0] = 1.0f;
    world.AddComponentImmediate(entity, volume);
    Components::WorldTransform transform{};
    transform.Basis[0].x = 4.0f;
    transform.Basis[1].y = 4.0f;
    transform.Basis[2].z = 4.0f;
    transform.Version = 1u;
    world.AddComponentImmediate(entity, transform);

    const Rendering::CameraId camera = services.Views().AllocateCamera("RvtAbortTest.Camera");
    Rendering::CameraData cameraData{};
    cameraData.view = Mathematics::Matrix4x4::Identity();
    cameraData.proj = Mathematics::Matrix4x4::Identity();
    cameraData.viewProj = Mathematics::Matrix4x4::Identity();
    cameraData.cameraPos.x = 0.0f;
    cameraData.cameraPos.y = 0.0f;
    cameraData.cameraPos.z = -5.0f;
    cameraData.cameraPos.w = 1.0f;
    services.Views().SetCameraData(camera, Tests::TestCameraWithEye(cameraData), {0.1f, 1000.0f});
    const Rendering::ViewId view = services.Views().AllocateView("RvtAbortTest.View", camera);
    services.Views().SetViewRenderLayerMask(view, Rendering::RenderLayerMask::Default());
    services.Views().SetViewWorldId(view, 42u);
    feature->ExtractVolumes(world, textures, 42u);

    Engine::Renderer::RuntimeVirtualTextureViewBinding binding{};
    frame->BeginFrame(1u);
    feature->DeclareFrameStage(*frame, services);
    ASSERT_TRUE(feature->AcquireViewResources(*frame, view, services, binding));
    feature->OnFrameAbortedRG(*frame);

    uint32_t tableWord = 0u;
    frame->BeginFrame(2u);
    feature->DeclareFrameStage(*frame, services);
    ASSERT_TRUE(feature->AcquireViewResources(*frame, view, services, binding));
    if (const auto* mapped = static_cast<const uint8_t*>(device->MapBuffer(binding.TableBuffer)))
    {
        std::memcpy(&tableWord, mapped + binding.TableByteOffset + 19u * sizeof(uint32), sizeof(uint32));
        device->UnmapBuffer(binding.TableBuffer);
    }
    EXPECT_EQ(tableWord, Engine::Renderer::kRuntimeVirtualTextureInvalidLayer)
        << "an aborted projection must leave its page dirty and unpublishable";
    SubmitAndRetire(2u, *frame);

    frame->BeginFrame(3u);
    feature->DeclareFrameStage(*frame, services);
    ASSERT_TRUE(feature->AcquireViewResources(*frame, view, services, binding));
    if (const auto* mapped = static_cast<const uint8_t*>(device->MapBuffer(binding.TableBuffer)))
    {
        std::memcpy(&tableWord, mapped + binding.TableByteOffset + 19u * sizeof(uint32), sizeof(uint32));
        device->UnmapBuffer(binding.TableBuffer);
    }
    EXPECT_EQ(tableWord, 0u) << "the next submitted frame must reproject the still-dirty page";
    SubmitAndRetire(3u, *frame);

    constexpr uint32_t kPhysicalSize = Engine::Renderer::kRuntimeVirtualTexturePhysicalSize;
    const std::array<uint8_t, 4> projected = ReadCacheTexel(*device, binding.CacheHandle, 0u,
                                                            kPhysicalSize / 2u, kPhysicalSize / 2u,
                                                            kPhysicalSize, kPhysicalSize);
    EXPECT_GT(projected[0], 100u);
    EXPECT_LT(projected[1], 20u);
    EXPECT_LT(projected[2], 20u);

    textures.WithdrawExternalTexture(weightGuid);
    textures.WithdrawExternalTexture(layerGuid);
    device->WaitForIdle();
    device->DestroyTexture(red);
    device->DestroyTexture(white);
}

TEST_F(RuntimeVirtualTextureFeatureGpuFixture, CameraMotionMovesFinePagesAndPreservesCoarseCoverage)
{
    feature = std::make_unique<Engine::Renderer::RuntimeVirtualTextureFeature>();
    feature->Initialize(device.get());
    auto& textures = services.Textures();
    const GUID layer = GUID::Generate();
    textures.PublishExternalTexture(layer, textures.GetDefaultWhiteTexture(),
                                    Engine::Renderer::TextureService::ExternalTextureView::Texture2D);
    ECS::World world;
    const auto entity = world.CreateEntity();
    Components::RuntimeVirtualTextureVolume volume{};
    volume.Projection = Components::RuntimeVirtualTextureProjection::XY;
    volume.PageCountX = 8u;
    volume.PageCountY = 1u;
    volume.PhysicalPages = 2u;
    volume.Layers[0].Set(layer);
    world.AddComponentImmediate(entity, volume);
    Components::WorldTransform transform{};
    transform.Basis[0].x = 8.0f;
    transform.Basis[1].y = 1.0f;
    transform.Basis[2].z = 1.0f;
    world.AddComponentImmediate(entity, transform);
    const auto camera = services.Views().AllocateCamera("RvtFeedback.Camera");
    const auto view = services.Views().AllocateView("RvtFeedback.View", camera);
    services.Views().SetViewRenderLayerMask(view, Rendering::RenderLayerMask::Default());
    services.Views().SetViewWorldId(view, 42u);
    feature->ExtractVolumes(world, textures, 42u);

    uint64 index = 0u;
    for (uint32 target : {7u, 0u, 4u})
    {
        const Mathematics::Vector3 eye{static_cast<float>(target) - 3.5f, 0.0f, -5.0f};
        Rendering::CameraData data{};
        data.cameraPos = Mathematics::Vector4(eye, 0.0f);
        data.view = Mathematics::MakeLookAtLH(eye, eye + Mathematics::Vector3{0, 0, 1}, {0, 1, 0});
        data.proj = Mathematics::MakeOrthographicLH_ZO_ReverseZ(-0.4f, 0.4f, -0.4f, 0.4f, 0.1f, 50.0f);
        data.viewProj = data.proj * data.view;
        services.Views().SetCameraData(camera, Tests::TestCameraWithEye(data), {0.1f, 50.0f});
        for (uint32 step = 0; step < 2u; ++step)
        {
            frame->BeginFrame(++index);
            feature->DeclareFrameStage(*frame, services);
            Engine::Renderer::RuntimeVirtualTextureViewBinding binding{};
            ASSERT_TRUE(feature->AcquireViewResources(*frame, view, services, binding));
            if (step == 1u)
            {
                const auto* bytes = static_cast<const uint8_t*>(device->MapBuffer(binding.TableBuffer));
                ASSERT_NE(bytes, nullptr);
                const auto* table = reinterpret_cast<const uint32*>(bytes + binding.TableByteOffset);
                const uint32 directory = Engine::Renderer::kRuntimeVirtualTextureTableHeaderWords;
                const uint32 fine = table[directory + 2u];
                const uint32 tail = table[directory + 3u * (table[5] - 1u) + 2u];
                EXPECT_LT(table[tail], volume.PhysicalPages);
                EXPECT_LT(table[fine + target], volume.PhysicalPages) << target;
                device->UnmapBuffer(binding.TableBuffer);
            }
            SubmitAndRetire(index, *frame);
        }
    }
    textures.WithdrawExternalTexture(layer);
}

TEST_F(RuntimeVirtualTextureFeatureGpuFixture, DepthFeedbackSelectsVisiblePageBehindEmptySpace)
{
    feature = std::make_unique<Engine::Renderer::RuntimeVirtualTextureFeature>();
    feature->Initialize(device.get());
    auto& textures = services.Textures();
    const GUID layer = GUID::Generate();
    textures.PublishExternalTexture(layer, textures.GetDefaultWhiteTexture(),
                                    Engine::Renderer::TextureService::ExternalTextureView::Texture2D);
    ECS::World world;
    const auto entity = world.CreateEntity();
    Components::RuntimeVirtualTextureVolume volume{};
    volume.Projection = Components::RuntimeVirtualTextureProjection::XZ;
    volume.PageCountX = 1u;
    volume.PageCountY = 8u;
    volume.PhysicalPages = 2u;
    volume.Layers[0].Set(layer);
    world.AddComponentImmediate(entity, volume);
    Components::WorldTransform transform{};
    transform.Basis[0].x = 1.0f;
    transform.Basis[1].y = 1.0f;
    transform.Basis[2].z = 8.0f;
    world.AddComponentImmediate(entity, transform);
    const auto camera = services.Views().AllocateCamera("RvtFeedback.Camera");
    const auto view = services.Views().AllocateView("RvtFeedback.View", camera);
    services.Views().SetViewRenderLayerMask(view, Rendering::RenderLayerMask::Default());
    services.Views().SetViewWorldId(view, 42u);
    feature->ExtractVolumes(world, textures, 42u);

    // CPU prediction favors the near edge. The depth plane is 8.15 m
    // from the camera, in the last Z page. Only the tail and one tile fit.
    const auto depth = CreateSolidRgba8(*device, 126u, 0u, 0u, 255u);
    ASSERT_TRUE(depth.IsValid());
    const Mathematics::Vector3 eye{0.0f, 0.0f, -5.0f};
    Rendering::CameraData data{};
    data.cameraPos = Mathematics::Vector4(eye, 0.0f);
    data.view = Mathematics::MakeLookAtLH(eye, eye + Mathematics::Vector3{0, 0, 1}, {0, 1, 0});
    data.proj = Mathematics::MakeOrthographicLH_ZO_ReverseZ(-0.02f, 0.02f, -0.02f, 0.02f, 0.1f, 16.0f);
    data.viewProj = data.proj * data.view;
    services.Views().SetCameraData(camera, Tests::TestCameraWithEye(data), {0.1f, 16.0f});
    uint32 dispatches = 0u;
    for (uint32 step = 1; step <= 22; ++step)
    {
        // Resume after the expiry check. Zoom and cut on consecutive
        // frames, then coalesce one small step after the cut.
        if (step >= 20u)
        {
            const Mathematics::Vector3 moved{step == 22u ? 0.01f : 0.0f, 0.0f, step >= 21u ? -7.0f : -5.0f};
            data.cameraPos = Mathematics::Vector4(moved, 0.0f);
            data.view = Mathematics::MakeLookAtLH(moved, moved + Mathematics::Vector3{0, 0, 1}, {0, 1, 0});
            if (step == 20u)
                data.proj = Mathematics::MakeOrthographicLH_ZO_ReverseZ(-0.01f, 0.01f, -0.01f, 0.01f, 0.1f, 16.0f);
            data.viewProj = data.proj * data.view;
            services.Views().SetCameraData(camera, Tests::TestCameraWithEye(data), {0.1f, 16.0f});
        }
        frame->BeginFrame(step);
        feature->DeclareFrameStage(*frame, services);
        const auto input = frame->ImportExternalTexture("Rvt.Depth", depth, Rendering::ResourceState::ShaderResource,
                                                        Rendering::TextureFormat::RGBA8_UNORM, 1u, 1u);
        if (step <= 10u || step >= 19u)
        {
            const auto before = frame->Graph().PassCount();
            feature->RecordDepthFeedback(*frame, view, services, input);
            const auto added = static_cast<uint32>(frame->Graph().PassCount() - before);
            if (step <= 10u)
                dispatches += added;
            else
                EXPECT_EQ(added, step == 22u ? 0u : 1u) << step;
        }
        Engine::Renderer::RuntimeVirtualTextureViewBinding binding{};
        ASSERT_TRUE(feature->AcquireViewResources(*frame, view, services, binding));
        if (step == 4u || step == 10u || step == 18u)
        {
            const auto* bytes = static_cast<const uint8_t*>(device->MapBuffer(binding.TableBuffer));
            ASSERT_NE(bytes, nullptr);
            const auto* table = reinterpret_cast<const uint32*>(bytes + binding.TableByteOffset);
            const uint32 directory = Engine::Renderer::kRuntimeVirtualTextureTableHeaderWords;
            const auto visible = table[table[directory + 2u] + 7u];
            if (step <= 10u)
                EXPECT_LT(visible, volume.PhysicalPages);
            else
                EXPECT_EQ(visible, Engine::Renderer::kRuntimeVirtualTextureInvalidLayer);
            EXPECT_LT(table[table[directory + 3u * (table[5] - 1u) + 2u]], volume.PhysicalPages);
            device->UnmapBuffer(binding.TableBuffer);
        }
        SubmitAndRetire(step, *frame);
        device->WaitForIdle();
    }
    // A stationary view still refreshes for moving occluders, without
    // inserting a compute pass between depth and shading every frame.
    EXPECT_GE(dispatches, 3u);
    EXPECT_LE(dispatches, 5u);
    device->DestroyTexture(depth);
    textures.WithdrawExternalTexture(layer);
}

TEST_F(RuntimeVirtualTextureFeatureGpuFixture, ForwardCommandPassDeclaresReadEdgeOnRvtCache)
{
    auto& rvt = services.EnsureFeature<Engine::Renderer::RuntimeVirtualTextureFeature>();
    rvt.Initialize(device.get());

    auto& textures = services.Textures();
    const GUID layerGuid = GUID::Generate();
    textures.PublishExternalTexture(layerGuid, textures.GetDefaultWhiteTexture(),
                                    Engine::Renderer::TextureService::ExternalTextureView::Texture2D);

    ECS::World world;
    const ECS::EntityHandle entity = world.CreateEntity();
    Components::RuntimeVirtualTextureVolume volume{};
    volume.PageCountX = 1u;
    volume.PageCountY = 1u;
    volume.MaxMipLevels = 1u;
    volume.PhysicalPages = 2u;
    volume.Layers[0].Set(layerGuid);
    volume.LayerWeight[0] = 1.0f;
    world.AddComponentImmediate(entity, volume);
    Components::WorldTransform transform{};
    transform.Basis[0].x = 4.0f;
    transform.Basis[1].y = 4.0f;
    transform.Basis[2].z = 4.0f;
    transform.Version = 1u;
    world.AddComponentImmediate(entity, transform);

    const Rendering::CameraId camera = services.Views().AllocateCamera("RvtForwardEdge.Camera");
    Rendering::CameraData cameraData{};
    cameraData.view = Mathematics::Matrix4x4::Identity();
    cameraData.proj = Mathematics::Matrix4x4::Identity();
    cameraData.viewProj = Mathematics::Matrix4x4::Identity();
    cameraData.cameraPos = Mathematics::Vector4(0.0f, 0.0f, -5.0f, 1.0f);
    services.Views().SetCameraData(camera, Tests::TestCameraWithEye(cameraData), {0.1f, 1000.0f});
    const Rendering::ViewId view = services.Views().AllocateView("RvtForwardEdge.View", camera);
    services.Views().SetViewRenderLayerMask(view, Rendering::RenderLayerMask::Default());
    services.Views().SetViewWorldId(view, 42u);

    rvt.ExtractVolumes(world, textures, 42u);

    frame->BeginFrame(1u);
    rvt.DeclareFrameStage(*frame, services);

    Rendering::TextureDesc colorDesc{};
    colorDesc.width = 64u;
    colorDesc.height = 64u;
    colorDesc.mipLevels = 1u;
    colorDesc.arrayLayers = 1u;
    colorDesc.sampleCount = 1u;
    colorDesc.format = static_cast<uint32_t>(Rendering::TextureFormat::RGBA8_UNORM);
    colorDesc.usage = static_cast<uint32_t>(Rendering::TextureUsage::RenderTarget |
                                            Rendering::TextureUsage::ShaderResource);

    Rendering::TextureDesc depthDesc{};
    depthDesc.width = 64u;
    depthDesc.height = 64u;
    depthDesc.mipLevels = 1u;
    depthDesc.arrayLayers = 1u;
    depthDesc.sampleCount = 1u;
    depthDesc.format = static_cast<uint32_t>(Rendering::TextureFormat::D32_FLOAT);
    depthDesc.usage = static_cast<uint32_t>(Rendering::TextureUsage::DepthStencil |
                                            Rendering::TextureUsage::ShaderResource);

    Engine::Renderer::RenderServices::WorldPassTargetsRG targets{};
    targets.Color = frame->ImportPersistentTexture("RvtForwardEdge.Color", colorDesc);
    targets.Depth = frame->ImportPersistentTexture("RvtForwardEdge.Depth", depthDesc);

    const Engine::Renderer::DrawCommand command{};
    const Rendering::RenderGraph::RGPass forwardPass = services.AddForwardCommandPassForView(
        *frame, view, targets, Rendering::MaterialKeyword::None,
        std::span<const Engine::Renderer::DrawCommand>(&command, 1), {}, "RvtForwardEdgeProbe");
    ASSERT_TRUE(forwardPass.IsValid());

    Engine::Renderer::RuntimeVirtualTextureViewBinding binding{};
    ASSERT_TRUE(rvt.AcquireViewResources(*frame, view, services, binding));
    ASSERT_TRUE(binding.CacheTexture.IsValid());

    EXPECT_TRUE(frame->Graph().HasReadAccess(forwardPass.Id, binding.CacheTexture.Id))
        << "AddForwardCommandPassForView must declare a sampled RG read edge on RuntimeVirtualTextureCache";

    rvt.OnFrameAbortedRG(*frame);
    textures.WithdrawExternalTexture(layerGuid);
}
