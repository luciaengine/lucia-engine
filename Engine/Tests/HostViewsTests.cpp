// A host frame of several views: each camera drawn at its viewport rect of the canvas or of a render target, a
// target written and then read by a later view in the same frame, and the row order of a target.

#include "Engine/Hosting/HostViews.h"

#include "CBTTerrainECS/Systems/RegisterCBTSystems.h"
#include "Components/Rendering/Camera.h"
#include "Components/Rendering/LightPhotometry.h"
#include "Components/Rendering/PostProcessEffects/DepthPixelationEffect.h"
#include "Components/Rendering/PostProcessVolume.h"
#include "Components/Transform.h"
#include "CubeTestScene.h"
#include "ECS/World.h"
#include "ECSModules/Rendering/Systems/RenderExtractionSystem.h"
#include "ECSModules/Rendering/Systems/TransformHierarchySystem.h"
#include "Engine/Rendering/IEnvironmentSource.h" // complete type for ImageBasedLightingFeature's unique_ptr
#include "Engine/Rendering/ImageBasedLightingFeature.h"
#include "Engine/Rendering/Pipeline/RenderPipeline.h"
#include "Engine/Rendering/Pipeline/RenderPipelineNodes.h"
#include "Engine/Rendering/PrimitiveGenerator.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/RenderTargetTextures.h"
#include "Engine/Rendering/SkyEnvironmentSource.h"
#include "Engine/Rendering/SkyRenderFeature.h"
#include "Engine/Rendering/ViewReadbackUtils.h"
#include "Engine/Rendering/ViewRegistry.h"
#include "Mathematics/Quaternion.h"
#include "RGPassQuery.h"
#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
#include "Rendering/Core/RenderGraph/RGResourcePool.h"
#include "Rendering/Core/RenderGraph/RGTransientPool.h"
#include "Rendering/Core/RenderGraph/RGUploadRing.h"
#include "Rendering/Sky/SkySettings.h"
#include "Rendering/Sky/SkySunState.h"
#include "RepoRenderGraph.h"
#include "ScopedPipelineFrame.h"
#include "SharedHeadlessDevice.h"
#include "StagedTestPaths.h"
#include "TerrainECS/Systems/RegisterTerrainSystems.h"
#include "TerrainGrass/RegisterTerrainGrass.h"
#include "WorldOnlyPipeline.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <memory>
#include <optional>
#include <vector>

namespace
{
using namespace GameEngine;
using namespace GameEngine::Rendering;
using Engine::Renderer::RenderExtractionSystem;
using Engine::Renderer::RenderServices;
using Engine::Renderer::RenderTargetTextureDesc;
using Engine::Renderer::RenderTargetTextureHandle;
using Engine::Renderer::TransformHierarchySystem;
using GameEngine::Testing::HalfAt;
namespace RGQuery = GameEngine::Testing::RGQuery;

constexpr int32_t kViewSize = 32;
constexpr ColorLinear kTransparent{0.0f, 0.0f, 0.0f, 0.0f};
constexpr ColorLinear kRed{1.0f, 0.0f, 0.0f, 1.0f};
// The default material can take a few frames to reach a drawable pipeline.
constexpr uint32_t kMaxFrames = 16;

// exposure: a fixed linear exposure; 0 keeps the camera's default exposure.
ECS::EntityHandle SpawnCamera(ECS::World& world, const Mathematics::WorldPosition& eye, float exposure = 0.0f)
{
    const ECS::EntityHandle camera = world.CreateEntity();
    Components::Camera component{};
    component.FovY = 45.0f;
    component.NearZ = 0.1f;
    if (exposure > 0.0f)
    {
        component.ExposureControl = Components::ExposureMode::Fixed;
        component.Exposure = exposure;
    }
    world.AddComponentImmediate(camera, component);
    world.AddComponentImmediate(camera, Components::Transform::FromTRS(eye, Quaternion::Identity(),
                                                                       Mathematics::Vector3(1.0f, 1.0f, 1.0f)));
    world.ProcessCommands();
    return camera;
}

Components::Transform CubeAt(const Mathematics::WorldPosition& position, float scale)
{
    return Components::Transform::FromTRS(position, Quaternion::Identity(), Mathematics::Vector3(scale, scale, scale));
}

// A device, a services, a world with the cube material, and the host views over them.
struct HostViewsScene
{
    IDevice* Device = nullptr;
    std::unique_ptr<IDevice> OwnedDevice;
    std::unique_ptr<RenderServices> Services;
    std::unique_ptr<ECS::World> World;
    std::unique_ptr<HostViews> Views;
    GUID Material{};

    // validation: the scene's own device runs the Vulkan validation layer. False when there is no device or no
    // staged shader source; `reason` says which.
    bool Up(bool validation, std::string& reason)
    {
        if (validation)
        {
            DeviceDesc desc{};
            desc.preferredAPI = GraphicsAPI::Vulkan;
            desc.enableDebugLayer = true;
            desc.enableDynamicRendering = true;
            desc.descriptorBuffers = DescriptorBufferMode::Disabled;
            OwnedDevice = DeviceFactory::CreateDevice(desc);
            if (OwnedDevice && !OwnedDevice->Initialize(desc))
                OwnedDevice.reset();
            Device = OwnedDevice.get();
        }
        else
            Device = SharedHeadlessDevice();
        if (!Device)
        {
            reason = "No Vulkan device available";
            return false;
        }
        const std::filesystem::path shaderDir = GameEngine::TestPaths::StagedRenderingShadersDir();
        if (!std::filesystem::exists(shaderDir / "Adapters"))
        {
            reason = "staged shader sources not found at " + shaderDir.string();
            return false;
        }
        Services = std::make_unique<RenderServices>();
        if (!Services->Initialize(Device))
        {
            reason = "RenderServices did not initialize";
            return false;
        }
        GameEngine::Testing::PinWorldOnlyPipeline(Services->Spine());
        Engine::Renderer::PrimitiveGenerator::RegisterAll(*Services);
        Material = GameEngine::Testing::RegisterCubeMaterial(*Services, shaderDir);
        World = std::make_unique<ECS::World>();
        Views = std::make_unique<HostViews>(*Services);
        return true;
    }

    ~HostViewsScene()
    {
        Views.reset();
        World.reset();
        if (Services)
            Services->Shutdown();
        Services.reset();
        OwnedDevice.reset();
    }
};

// Renders host frames: the records of `record` each frame, and a readback of the canvas and of each target asked for.
class HostFrameRunner
{
  public:
    struct Images
    {
        ViewReadbackResult Canvas{};
        std::vector<ViewReadbackResult> Targets;
    };

    HostFrameRunner(HostViewsScene& scene, uint32_t canvasWidth, uint32_t canvasHeight)
        : m_Scene(scene), m_CanvasWidth(canvasWidth), m_CanvasHeight(canvasHeight), m_Extraction(scene.Services.get()),
          m_Persistent(scene.Device), m_Transient(scene.Device), m_Ring(scene.Device, 2, 262144),
          m_Frame(scene.Device, &m_Persistent, &m_Transient, &m_Ring), m_Registration(scene.Services->Spine(), m_Frame)
    {
    }

    RenderGraph::RGFrame& Frame() { return m_Frame; }

    // `inspect` runs after the frame is declared, before it executes.
    template <typename Record, typename Inspect>
    bool Render(const Record& record, std::span<const RenderTargetTextureHandle> targets, Images& images,
                const Inspect& inspect)
    {
        RenderServices& services = *m_Scene.Services;
        if (!m_Scene.Device->BeginFrame())
            return false;
        m_Frame.BeginFrame(m_FrameIndex++);
        // The order of a RuntimeHost frame: the world's tick extracts it, then the host prepares the recorded views.
        services.BeginWorldDrawFrame();
        services.GetPerFrameWritePool().BeginFrame(m_Scene.Device->GetFrameAdvanceToken());
        m_Hierarchy.Update(*m_Scene.World, 0.0f);
        m_Extraction.Update(*m_Scene.World, 0.0f);
        record(*m_Scene.Views);
        m_Scene.Views->PrepareViews(*m_Scene.World, m_CanvasWidth, m_CanvasHeight);
        services.BuildWorldBatchKeys();
        services.Materials().FinalizeFrameBuffers();

        RenderServices::FrameGraphBuildParamsRG params{};
        m_Scene.Views->DeclareTargets(m_Frame, params);
        services.Spine().BuildFrameGraph(m_Frame, params);
        inspect(m_Frame);

        const RenderGraph::RGTexture canvas = m_Scene.Views->CanvasImage(m_Frame);
        const auto canvasTicket =
            canvas.IsValid() ? RequestTextureReadbackRG(m_Scene.Device, m_Frame, canvas, "HostViews.Canvas") : nullptr;
        std::vector<std::shared_ptr<RGReadbackTicket>> targetTickets;
        for (const RenderTargetTextureHandle target : targets)
            targetTickets.push_back(RequestTextureReadbackRG(
                m_Scene.Device, m_Frame, m_Scene.Views->Targets().Import(target, m_Frame), "HostViews.Target"));
        m_Frame.Execute();
        OnFrameSubmittedReadbacksRG(m_Frame, m_Frame.SubmissionToken());
        m_Scene.Device->Present();
        m_Scene.Device->WaitForIdle();
        m_Scene.Views->EndFrame();

        images.Canvas = {};
        if (canvas.IsValid() && (!canvasTicket || !canvasTicket->TryGet(images.Canvas)))
            return false;
        images.Targets.assign(targetTickets.size(), {});
        for (size_t index = 0; index < targetTickets.size(); ++index)
            if (!targetTickets[index] || !targetTickets[index]->TryGet(images.Targets[index]))
                return false;
        return true;
    }

    // Renders until `drawn` holds for the images, at most kMaxFrames frames.
    template <typename Record, typename Drawn>
    bool RenderUntil(const Record& record, std::span<const RenderTargetTextureHandle> targets, Images& images,
                     const Drawn& drawn)
    {
        for (uint32_t frame = 0; frame < kMaxFrames; ++frame)
        {
            if (!Render(record, targets, images, [](RenderGraph::RGFrame&) {}))
                return false;
            if (drawn(images))
                return true;
        }
        return false;
    }

  private:
    HostViewsScene& m_Scene;
    uint32_t m_CanvasWidth;
    uint32_t m_CanvasHeight;
    TransformHierarchySystem m_Hierarchy;
    RenderExtractionSystem m_Extraction;
    RenderGraph::RGResourcePool m_Persistent;
    RenderGraph::RGTransientPool m_Transient;
    RenderGraph::RGUploadRing m_Ring;
    RenderGraph::RGFrame m_Frame;
    GameEngine::Testing::ScopedPipelineFrame m_Registration;
    uint32_t m_FrameIndex = 0;
};

float AlphaAt(const ViewReadbackResult& image, uint32_t x, uint32_t y)
{
    return HalfAt(image, x, y, 3);
}

// The revision an external GUID has published, 0 when no GUID has published one.
uint64 PublishedRevision(RenderServices& services, const GUID& guid)
{
    const std::optional<Engine::Renderer::TextureService::ExternalTextureState> state =
        services.Textures().FindExternalTexture(guid);
    return state ? state->Revision : 0u;
}

// A PBR material that emits `luminance` nits of white (203 is scene-linear 1), compiled before the first frame.
GUID RegisterEmissiveMaterial(RenderServices& services, float luminance)
{
    MaterialDocument document = MaterialDocument::CreateDefaultPBR("HostViewsTests.Emissive");
    document.surfaceShader = "Surfaces/standard_pbr.glsl";
    document.properties["emissive"] = std::vector<float>{1.0f, 1.0f, 1.0f};
    document.properties["emissionLuminance"] = luminance;
    const GUID guid = GUID::Generate();
    const Engine::Renderer::Material* material = services.Materials().RegisterMaterialFromDocument(
        guid, document, MaterialKeyword::None, Engine::Renderer::MaterialSystem::BaseCompileMode::Synchronous);
    return material && material->GetGraphicsPipelineId().IsValid() ? guid : GUID{};
}

// The red channel of texel (x, y), mip 0, of layer `face` of an RGBA16F cube at rest.
float CubeRed(IDevice& device, TextureHandle cube, uint32_t face, uint32_t x, uint32_t y)
{
    constexpr uint32_t kRowPitchBytes = 256;
    BufferDesc desc{};
    desc.size = kRowPitchBytes;
    desc.usage = static_cast<uint32_t>(BufferUsage::TransferDst);
    desc.memoryUsage = BufferMemoryUsage::Readback;
    desc.debugName = "HostViewsTests.CubeTexel";
    const BufferHandle readback = device.CreateBuffer(desc);
    auto list = device.CreateCommandList(IDevice::QueueType::Graphics);
    list->Begin();
    list->Barrier(ResourceBarrier::CreateTextureBarrier(cube, ResourceState::ShaderResource, ResourceState::CopySource,
                                                        0, 1, face, 1));
    list->CopyTextureSubresourceToBuffer(cube, 0, face, readback, 1, 1, x, y, 0, kRowPitchBytes);
    list->Barrier(ResourceBarrier::CreateTextureBarrier(cube, ResourceState::CopySource, ResourceState::ShaderResource,
                                                        0, 1, face, 1));
    list->End();
    device.ExecuteCommandLists({list.get()});
    device.WaitForIdle();
    uint16_t texel[4] = {};
    if (const void* mapped = device.MapBuffer(readback))
    {
        std::memcpy(texel, mapped, sizeof(texel));
        device.UnmapBuffer(readback);
    }
    device.DestroyBuffer(readback);
    return Mathematics::HalfToFloat(texel[0]);
}

// Frames that schedule the sky's environment bake alone, each executed and completed.
class SkyBakeFrames
{
  public:
    SkyBakeFrames(IDevice& device, Engine::Renderer::SkyEnvironmentSource& source,
                  Engine::Renderer::ImageBasedLightingFeature& ibl)
        : m_Device(device), m_Source(source), m_Ibl(ibl), m_Persistent(&device), m_Transient(&device),
          m_Ring(&device, 2, 262144), m_Frame(&device, &m_Persistent, &m_Transient, &m_Ring)
    {
    }

    // Frames enough to pass the cap on rebakes.
    static constexpr uint32_t kRebakeWindow = Engine::Renderer::ImageBasedLightingFeature::kIblRebakeIntervalFrames + 1;

    // Runs `frames` frames; returns how many declared a bake.
    uint32_t CountBakes(uint32_t frames)
    {
        uint32_t bakes = 0;
        for (uint32_t frame = 0; frame < frames; ++frame)
            bakes += Run() ? 1u : 0u;
        return bakes;
    }

    // Runs one frame; returns whether it declared a bake.
    bool Run()
    {
        m_Frame.BeginFrame(m_FrameIndex++);
        m_Source.ScheduleBake({.Frame = &m_Frame, .Device = &m_Device, .Feature = &m_Ibl});
        const bool baked = RGQuery::CountDeclared(m_Frame.Graph(), RGQuery::Exact{"IBLGen.DiffuseConvolve"}) > 0;
        m_Frame.Execute();
        m_Device.WaitForIdle();
        return baked;
    }

  private:
    IDevice& m_Device;
    Engine::Renderer::SkyEnvironmentSource& m_Source;
    Engine::Renderer::ImageBasedLightingFeature& m_Ibl;
    RenderGraph::RGResourcePool m_Persistent;
    RenderGraph::RGTransientPool m_Transient;
    RenderGraph::RGUploadRing m_Ring;
    RenderGraph::RGFrame m_Frame;
    uint64_t m_FrameIndex = 0;
};

// What a frame declared about the cube a capture writes and a host view reads.
struct CaptureReadOrder
{
    bool ViewReadsCube = false;
    bool WriteRunsBeforeTheRead = false;
};

CaptureReadOrder InspectCubeRead(RenderGraph::RGFrame& frame, RenderGraph::RGTexture cube)
{
    const RenderGraph::RGGraph& graph = frame.Graph();
    CaptureReadOrder order{};
    std::optional<RenderGraph::RGPassId> writer;
    std::optional<RenderGraph::RGPassId> firstReader;
    for (RenderGraph::RGPassId pass = 0; pass < graph.PassCount(); ++pass)
        if (graph.HasWriteAccess(pass, cube.Id) && !writer)
            writer = pass;
    for (RenderGraph::RGPassId pass = 0; pass < graph.PassCount(); ++pass)
        if ((!writer || pass != *writer) && graph.HasReadAccess(pass, cube.Id) && !firstReader)
            firstReader = pass;
    order.ViewReadsCube = firstReader.has_value();
    // Declaration order is the order the graph derives its hazard edges in: a read declared after the write sees it.
    order.WriteRunsBeforeTheRead = writer && firstReader && *writer < *firstReader;
    return order;
}

// A cube capture of a world with an emissive box on +X, then the cube as the sky's environment: the cube's +X face
// shows the box, and the irradiance that the sky bakes from the cube is higher toward +X than toward -X. A new
// revision of the cube bakes again; the same revision does not.
TEST(HostViewsTests, ACubeCaptureOfAnEmissiveBoxOnPlusXLightsPlusXAboveMinusX)
{
    HostViewsScene scene;
    std::string reason;
    if (!scene.Up(false, reason))
        GTEST_SKIP() << reason;
    ASSERT_FALSE(scene.Material.IsNull()) << "the cube's material did not compile";
    const GUID emissive = RegisterEmissiveMaterial(*scene.Services, Components::kReferenceWhiteNits);
    ASSERT_FALSE(emissive.IsNull()) << "the emissive material did not compile";
    ECS::World& world = *scene.World;
    GameEngine::Testing::SpawnCube(*scene.Services, world, emissive, CubeAt({3.0, 0.0, 0.0}, 2.0f));
    const ECS::EntityHandle camera = SpawnCamera(world, {0.0, 0.0, -2.0});
    constexpr uint32_t kCubeSize = 16;
    RenderTargetTextureDesc cubeDesc{kCubeSize, kCubeSize, TextureFormat::R16G16B16A16_FLOAT, false,
                                     "HostViewsTests.Cube"};
    cubeDesc.Cube = true;
    const GUID cubeGuid = GUID::Generate();
    cubeDesc.ExternalTextureGuid = cubeGuid;
    const RenderTargetTextureHandle target = scene.Views->Targets().Create(cubeDesc);
    const Mathematics::RectInt rect{0, 0, kViewSize, kViewSize};
    const auto record = [&](HostViews& views)
    {
        // The capture's variant of the material compiles off the frame thread.
        scene.Services->Materials().Variants().SubmitPendingVariantCompiles();
        scene.Services->Materials().Variants().ApplyPendingVariantPublishes();
        views.RecordCubeCapture({.Target = target, .Position = {0.0, 0.0, 0.0}, .Near = 0.1f, .Far = 100.0f});
        views.Record({.Camera = camera, .Viewport = rect, .Clear = kTransparent});
    };

    HostFrameRunner runner(scene, kViewSize, kViewSize);
    HostFrameRunner::Images images{};
    constexpr uint32_t kCenter = kCubeSize / 2;
    constexpr uint32_t kMaxCaptureFrames = 64;
    constexpr uint32_t kPlusX = 0;
    constexpr uint32_t kMinusX = 1;
    bool drawn = false;
    for (uint32_t frame = 0; frame < kMaxCaptureFrames && !drawn; ++frame)
    {
        ASSERT_TRUE(runner.Render(record, {}, images, [](RenderGraph::RGFrame&) {}));
        const TextureHandle cube = scene.Views->Targets().Texture(target);
        drawn = PublishedRevision(*scene.Services, cubeGuid) > 0 && cube.IsValid() &&
                CubeRed(*scene.Device, cube, kPlusX, kCenter, kCenter) > 0.5f;
    }
    ASSERT_TRUE(drawn) << "the cube's +X face never showed the emissive box";
    const TextureHandle cube = scene.Views->Targets().Texture(target);
    EXPECT_LT(CubeRed(*scene.Device, cube, kMinusX, kCenter, kCenter), 1e-3f) << "the -X face sees no box";

    auto& ibl = scene.Services->EnsureFeature<Engine::Renderer::ImageBasedLightingFeature>();
    ASSERT_TRUE(ibl.Initialize(scene.Device));
    auto& sky = scene.Services->EnsureFeature<Engine::Renderer::SkyRenderFeature>();
    ASSERT_TRUE(sky.Initialize(scene.Device));
    SkySettings settings{};
    settings.environmentTexture = cube;
    settings.environmentCube = true;
    settings.environmentRevision = PublishedRevision(*scene.Services, cubeGuid);
    sky.SetSettings(settings, SkySunState{});
    Engine::Renderer::SkyEnvironmentSource source(*scene.Services);
    SkyBakeFrames bakes(*scene.Device, source, ibl);
    ASSERT_TRUE(bakes.Run()) << "the sky declared no bake of the cube";
    const uint32_t irradianceCenter = Engine::Renderer::ImageBasedLightingFeature::kIrradianceSize / 2;
    const float towardPlusX = CubeRed(*scene.Device, ibl.GetIrradianceCube(), kPlusX, irradianceCenter, irradianceCenter);
    const float towardMinusX =
        CubeRed(*scene.Device, ibl.GetIrradianceCube(), kMinusX, irradianceCenter, irradianceCenter);
    EXPECT_GT(towardPlusX, 0.0f) << "the bake lit nothing";
    EXPECT_GT(towardPlusX, 4.0f * towardMinusX) << "the irradiance toward the box is not above the irradiance away";

    // The owner of the cube publishes a new revision after each write; the handle stays.
    EXPECT_EQ(bakes.CountBakes(SkyBakeFrames::kRebakeWindow), 0u) << "an unchanged cube baked again";
    settings.environmentRevision += 1;
    sky.SetSettings(settings, SkySunState{});
    EXPECT_EQ(bakes.CountBakes(SkyBakeFrames::kRebakeWindow), 1u) << "a new revision of the same cube must bake once";
}

// A cube capture declares ahead of every view stage, so the depth-pixelation bands of stage 0 and the host view
// that reads the cube both run after the capture's write: a view reads the cube, and no read precedes the write.
TEST(HostViewsTests, ACubeCaptureDeclaresBeforeEveryReadingView)
{
    HostViewsScene scene;
    std::string reason;
    if (!scene.Up(false, reason))
        GTEST_SKIP() << reason;
    ASSERT_FALSE(scene.Material.IsNull()) << "the cube's material did not compile";
    ECS::World& world = *scene.World;
    const ECS::EntityHandle volume = world.CreateEntity();
    world.AddComponentImmediate(volume, Components::PostProcessVolume{});
    world.AddComponentImmediate(volume, Components::DepthPixelationEffect{});
    world.AddComponentImmediate(volume, Components::Transform{});
    world.ProcessCommands();
    GameEngine::Testing::SpawnCube(*scene.Services, world, scene.Material, CubeAt({3.0, 0.0, 0.0}, 2.0f));
    const ECS::EntityHandle camera = SpawnCamera(world, {0.0, 0.0, -2.0});
    constexpr uint32_t kCubeSize = 16;
    RenderTargetTextureDesc cubeDesc{kCubeSize, kCubeSize, TextureFormat::R16G16B16A16_FLOAT, false,
                                     "HostViewsTests.DeclareOrder"};
    cubeDesc.Cube = true;
    const RenderTargetTextureHandle target = scene.Views->Targets().Create(cubeDesc);
    const Mathematics::RectInt rect{0, 0, kViewSize, kViewSize};
    const auto record = [&](HostViews& views)
    {
        scene.Services->Materials().Variants().SubmitPendingVariantCompiles();
        scene.Services->Materials().Variants().ApplyPendingVariantPublishes();
        views.RecordCubeCapture({.Target = target, .Position = {0.0, 0.0, 0.0}, .Near = 0.1f, .Far = 100.0f});
        views.Record({.Camera = camera, .Viewport = rect, .Clear = kTransparent});
    };
    const auto countBands = [&]
    {
        const auto& views = scene.Services->Views().GetViews();
        return std::count_if(views.begin(), views.end(),
                             [](const ViewDesc& view) { return view.purpose == ViewPurpose::UtilityCapture; });
    };
    HostFrameRunner runner(scene, kViewSize, kViewSize);
    HostFrameRunner::Images images{};
    CaptureReadOrder order{};
    const auto inspect = [&](RenderGraph::RGFrame& frame)
    { order = InspectCubeRead(frame, scene.Views->Targets().Import(target, frame)); };
    // The bands are made at the extraction after the first frame declares the views.
    for (uint32_t frame = 0; frame < 3; ++frame)
        ASSERT_TRUE(runner.Render(record, {}, images, inspect));
    ASSERT_GT(countBands(), 0) << "the depth pixelation made no band views: the test does not reach its case";
    EXPECT_TRUE(order.ViewReadsCube) << "no view reads the cube: the sampled-read edge is missing";
    EXPECT_TRUE(order.WriteRunsBeforeTheRead) << "a view reads the cube before the capture writes it";
}

// A cube capture whose face fails marks the cube read-only and leaves it unwritten: the external revision stays 0,
// so the cube never reaches the sky, while the faces drawn before the failure show their content.
TEST(HostViewsTests, AFailedCubeCapturePublishesNoRevision)
{
    HostViewsScene scene;
    std::string reason;
    if (!scene.Up(false, reason))
        GTEST_SKIP() << reason;
    ASSERT_FALSE(scene.Material.IsNull()) << "the cube's material did not compile";
    const GUID emissive = RegisterEmissiveMaterial(*scene.Services, Components::kReferenceWhiteNits);
    ASSERT_FALSE(emissive.IsNull()) << "the emissive material did not compile";
    ECS::World& world = *scene.World;
    GameEngine::Testing::SpawnCube(*scene.Services, world, emissive, CubeAt({3.0, 0.0, 0.0}, 2.0f));
    const ECS::EntityHandle camera = SpawnCamera(world, {0.0, 0.0, -2.0});
    constexpr uint32_t kCubeSize = 16;
    RenderTargetTextureDesc cubeDesc{kCubeSize, kCubeSize, TextureFormat::R16G16B16A16_FLOAT, false,
                                     "HostViewsTests.FailCube"};
    cubeDesc.Cube = true;
    const GUID cubeGuid = GUID::Generate();
    cubeDesc.ExternalTextureGuid = cubeGuid;
    const RenderTargetTextureHandle target = scene.Views->Targets().Create(cubeDesc);
    const Mathematics::RectInt rect{0, 0, kViewSize, kViewSize};
    const auto record = [&](HostViews& views)
    {
        scene.Services->Materials().Variants().SubmitPendingVariantCompiles();
        scene.Services->Materials().Variants().ApplyPendingVariantPublishes();
        views.RecordCubeCapture({.Target = target, .Position = {0.0, 0.0, 0.0}, .Near = 0.1f, .Far = 100.0f});
        views.Record({.Camera = camera, .Viewport = rect, .Clear = kTransparent});
    };
    // The face GE_CUBE_CAPTURE_FAIL_FACE names is not drawn: the capture fails after the earlier faces.
#ifdef _WIN32
    _putenv_s("GE_CUBE_CAPTURE_FAIL_FACE", "3");
#else
    setenv("GE_CUBE_CAPTURE_FAIL_FACE", "3", 1);
#endif
    HostFrameRunner runner(scene, kViewSize, kViewSize);
    HostFrameRunner::Images images{};
    for (uint32_t frame = 0; frame < 8; ++frame)
        ASSERT_TRUE(runner.Render(record, {}, images, [](RenderGraph::RGFrame&) {}));
#ifdef _WIN32
    _putenv_s("GE_CUBE_CAPTURE_FAIL_FACE", "");
#else
    unsetenv("GE_CUBE_CAPTURE_FAIL_FACE");
#endif
    EXPECT_EQ(PublishedRevision(*scene.Services, cubeGuid), 0u) << "a failed capture published no revision";
    const TextureHandle cube = scene.Views->Targets().Texture(target);
    constexpr uint32_t kPlusX = 0;
    EXPECT_GT(CubeRed(*scene.Device, cube, kPlusX, kCubeSize / 2, kCubeSize / 2), 0.5f)
        << "the face drawn before the failure shows its content";
}

// A cube capture of an empty world with no view: the capture's view has no batch keys, so the early return in
// ScheduleBucketerDispatchesForViewSlices lets it draw. The face holds the record's background, and each frame
// publishes the cube.
TEST(HostViewsTests, ACubeCaptureOfAnEmptyWorldWithNoViewDraws)
{
    HostViewsScene scene;
    std::string reason;
    if (!scene.Up(false, reason))
        GTEST_SKIP() << reason;
    constexpr uint32_t kCubeSize = 16;
    RenderTargetTextureDesc cubeDesc{kCubeSize, kCubeSize, TextureFormat::R16G16B16A16_FLOAT, false,
                                     "HostViewsTests.EmptyCube"};
    cubeDesc.Cube = true;
    const GUID cubeGuid = GUID::Generate();
    cubeDesc.ExternalTextureGuid = cubeGuid;
    const RenderTargetTextureHandle target = scene.Views->Targets().Create(cubeDesc);
    const ColorLinear red{1.0f, 0.0f, 0.0f, 1.0f};
    const auto record = [&](HostViews& views)
    {
        views.RecordCubeCapture({.Target = target, .Position = {0.0, 0.0, 0.0}, .Near = 0.1f, .Far = 100.0f,
                                 .Background = red});
    };
    HostFrameRunner runner(scene, kViewSize, kViewSize);
    HostFrameRunner::Images images{};
    for (uint32_t frame = 0; frame < 8; ++frame)
        ASSERT_TRUE(runner.Render(record, {}, images, [](RenderGraph::RGFrame&) {}));
    EXPECT_GT(PublishedRevision(*scene.Services, cubeGuid), 0u) << "the empty-world capture published no cube";
    const TextureHandle cube = scene.Views->Targets().Texture(target);
    const float redChannel = cube.IsValid() ? CubeRed(*scene.Device, cube, 0, kCubeSize / 2, kCubeSize / 2) : -1.0f;
    EXPECT_GT(redChannel, 0.5f) << "the face holds the background, not the old cube";
}

// The sky's environment is the capture's own cube: the capture's face reads the sky backdrop it is writing. The
// feedback guard lets the face draw, so the face clears to the new background and the cube publishes again.
TEST(HostViewsTests, ASkyThatIsItsOwnCaptureCubeDrawsTheNewBackground)
{
    HostViewsScene scene;
    std::string reason;
    if (!scene.Up(false, reason))
        GTEST_SKIP() << reason;
    constexpr uint32_t kCubeSize = 16;
    RenderTargetTextureDesc cubeDesc{kCubeSize, kCubeSize, TextureFormat::R16G16B16A16_FLOAT, false,
                                     "HostViewsTests.SelfCube"};
    cubeDesc.Cube = true;
    const GUID cubeGuid = GUID::Generate();
    cubeDesc.ExternalTextureGuid = cubeGuid;
    const RenderTargetTextureHandle target = scene.Views->Targets().Create(cubeDesc);
    ColorLinear red{1.0f, 0.0f, 0.0f, 1.0f};
    const auto record = [&](HostViews& views)
    {
        views.RecordCubeCapture({.Target = target, .Position = {0.0, 0.0, 0.0}, .Near = 0.1f, .Far = 100.0f,
                                 .Background = red});
    };
    HostFrameRunner runner(scene, kViewSize, kViewSize);
    HostFrameRunner::Images images{};
    for (uint32_t frame = 0; frame < 3; ++frame)
        ASSERT_TRUE(runner.Render(record, {}, images, [](RenderGraph::RGFrame&) {}));
    const TextureHandle cube = scene.Views->Targets().Texture(target);
    ASSERT_TRUE(cube.IsValid());
    auto& ibl = scene.Services->EnsureFeature<Engine::Renderer::ImageBasedLightingFeature>();
    ASSERT_TRUE(ibl.Initialize(scene.Device));
    auto& sky = scene.Services->EnsureFeature<Engine::Renderer::SkyRenderFeature>();
    ASSERT_TRUE(sky.Initialize(scene.Device));
    SkySettings settings{};
    settings.environmentTexture = cube;
    settings.environmentCube = true;
    settings.environmentRevision = PublishedRevision(*scene.Services, cubeGuid);
    sky.SetSettings(settings, SkySunState{});
    red = ColorLinear{0.0f, 1.0f, 0.0f, 1.0f};
    const uint64 before = PublishedRevision(*scene.Services, cubeGuid);
    for (uint32_t frame = 0; frame < 3; ++frame)
        ASSERT_TRUE(runner.Render(record, {}, images, [](RenderGraph::RGFrame&) {}));
    EXPECT_GT(PublishedRevision(*scene.Services, cubeGuid), before) << "the capture wrote the cube again";
    const float redChannel = CubeRed(*scene.Device, cube, 0, kCubeSize / 2, kCubeSize / 2);
    EXPECT_LT(redChannel, 0.5f) << "the face cleared to the new background (green), not the old cube";
}

// Two cameras side by side on one canvas, each at its own viewport and scissor: the left camera sees a large cube,
// the right camera a small one, so each half shows its own cube.
TEST(HostViewsTests, TwoCamerasSideBySideEachShowTheirOwnCube)
{
    HostViewsScene scene;
    std::string reason;
    if (!scene.Up(false, reason))
        GTEST_SKIP() << reason;
    ASSERT_FALSE(scene.Material.IsNull()) << "the cube's material did not compile";
    ECS::World& world = *scene.World;
    GameEngine::Testing::SpawnCube(*scene.Services, world, scene.Material, CubeAt({-10.0, 0.0, 0.0}, 1.0f));
    GameEngine::Testing::SpawnCube(*scene.Services, world, scene.Material, CubeAt({10.0, 0.0, 0.0}, 0.3f));
    const ECS::EntityHandle left = SpawnCamera(world, {-10.0, 0.0, -2.0});
    const ECS::EntityHandle right = SpawnCamera(world, {10.0, 0.0, -2.0});

    const Mathematics::RectInt leftRect{0, 0, kViewSize, kViewSize};
    const Mathematics::RectInt rightRect{kViewSize, 0, kViewSize, kViewSize};
    const auto record = [&](HostViews& views)
    {
        views.Record({.Camera = left, .Viewport = leftRect, .Scissor = leftRect, .Clear = kTransparent});
        views.Record({.Camera = right, .Viewport = rightRect, .Scissor = rightRect, .Clear = kTransparent});
    };
    constexpr uint32_t kCenter = kViewSize / 2;
    // The large cube covers about 13 pixels each side of its center, the small one about 3.
    constexpr uint32_t kOffset = 9;
    HostFrameRunner runner(scene, 2 * kViewSize, kViewSize);
    HostFrameRunner::Images images{};
    ASSERT_TRUE(runner.RenderUntil(record, {}, images,
                                   [&](const HostFrameRunner::Images& i)
                                   {
                                       return AlphaAt(i.Canvas, kCenter, kCenter) > 0.99f &&
                                              AlphaAt(i.Canvas, kViewSize + kCenter, kCenter) > 0.99f;
                                   }))
        << "the two cubes never covered the centers of their halves";
    ASSERT_EQ(images.Canvas.width, 2u * kViewSize);
    ASSERT_EQ(images.Canvas.height, uint32_t{kViewSize});
    EXPECT_NEAR(AlphaAt(images.Canvas, kCenter + kOffset, kCenter), 1.0f, 1e-3f) << "the left half shows the large cube";
    EXPECT_NEAR(AlphaAt(images.Canvas, kViewSize + kCenter + kOffset, kCenter), 0.0f, 1e-3f)
        << "the right half shows the small cube";
    EXPECT_NEAR(AlphaAt(images.Canvas, 0, 0), 0.0f, 1e-3f) << "the left view clears its own rect";
    EXPECT_NEAR(AlphaAt(images.Canvas, 2 * kViewSize - 1, 0), 0.0f, 1e-3f) << "the right view clears its own rect";
}

// What the frame declared about a target that a later view reads.
struct TargetReadOrder
{
    bool LaterWorldPassReadsTarget = false;
    bool WriteRunsBeforeTheRead = false;
    // An attachment view has one mip on WebGPU and Vulkan: the composite attaches mip 0 of a target with mips.
    bool CompositeAttachesMipZeroOnly = false;
};

TargetReadOrder InspectTargetRead(RenderGraph::RGFrame& frame, RenderGraph::RGTexture target)
{
    const RenderGraph::RGGraph& graph = frame.Graph();
    TargetReadOrder order{};
    std::optional<RenderGraph::RGPassId> writer;
    std::optional<RenderGraph::RGPassId> reader;
    for (RenderGraph::RGPassId pass = 0; pass < graph.PassCount(); ++pass)
    {
        if (RGQuery::Matches(graph.PassName(pass), RGQuery::Exact{"HostViews.TargetComposite"}) &&
            graph.HasWriteAccess(pass, target.Id))
            writer = pass;
        if (RGQuery::Matches(graph.PassName(pass), RGQuery::Subtree{"RenderEntities"}) &&
            graph.HasReadAccess(pass, target.Id))
            reader = pass;
    }
    order.LaterWorldPassReadsTarget = reader.has_value();
    for (const RenderGraph::RGAccessRecord& access : graph.Accesses())
        if (writer && access.Pass == *writer && access.Resource == target.Id &&
            access.Access == RenderGraph::RGAccess::ColorAttachment)
            order.CompositeAttachesMipZeroOnly = access.Range.BaseMip == 0 && access.Range.MipCount == 1;
    // Declaration order is the order the graph derives its hazard edges in: a read declared after the write sees it.
    order.WriteRunsBeforeTheRead = writer && reader && *writer < *reader;
    return order;
}

// The scene of a target written red and then read by a later view's world pass in the same frame.
struct RedTargetFrame
{
    RenderTargetTextureHandle Target{};
    GUID Guid{};
    ECS::EntityHandle Away{};
    ECS::EntityHandle Viewer{};

    explicit RedTargetFrame(HostViewsScene& scene)
    {
        ECS::World& world = *scene.World;
        GameEngine::Testing::SpawnCube(*scene.Services, world, scene.Material, CubeAt({0.0, 0.0, 0.0}, 1.0f));
        // The cube is behind this camera: its view is the clear colour alone.
        Away = SpawnCamera(world, {0.0, 0.0, 10.0});
        Viewer = SpawnCamera(world, {0.0, 0.0, -2.0});
        RenderTargetTextureDesc desc{kViewSize, kViewSize, TextureFormat::R16G16B16A16_FLOAT, true,
                                     "HostViewsTests.Red"};
        Guid = GUID::Generate();
        desc.ExternalTextureGuid = Guid;
        Target = scene.Views->Targets().Create(desc);
    }

    void Record(HostViews& views) const
    {
        const Mathematics::RectInt rect{0, 0, kViewSize, kViewSize};
        views.Record({.Camera = Away, .Target = Target, .Viewport = rect, .Clear = kRed});
        views.Record({.Camera = Viewer, .Viewport = rect, .Clear = kTransparent});
    }
};

// A target written red by the first view holds red in the frame that wrote it, down to its last mip, and the next
// view's world pass reads it after the write, not before.
TEST(HostViewsTests, ATargetWrittenRedThenReadInTheSameFrameReadsRed)
{
    HostViewsScene scene;
    std::string reason;
    if (!scene.Up(false, reason))
        GTEST_SKIP() << reason;
    ASSERT_FALSE(scene.Material.IsNull()) << "the cube's material did not compile";
    const RedTargetFrame red(scene);
    const auto record = [&](HostViews& views) { red.Record(views); };
    const RenderTargetTextureHandle targets[] = {red.Target};

    HostFrameRunner runner(scene, kViewSize, kViewSize);
    HostFrameRunner::Images images{};
    TargetReadOrder order{};
    std::shared_ptr<RGReadbackTicket> lastMipTicket;
    // A 32 x 32 target has six mips; the last one is 1 x 1.
    constexpr uint32_t kLastMip = 5;
    const auto inspect = [&](RenderGraph::RGFrame& frame)
    {
        const RenderGraph::RGTexture target = scene.Views->Targets().Import(red.Target, frame);
        order = InspectTargetRead(frame, target);
        lastMipTicket =
            RequestTextureSubresourceReadbackRG(scene.Device, frame, target, kLastMip, 0, 0, 0, 0, 0, "HostViews.LastMip");
    };
    ASSERT_TRUE(runner.Render(record, targets, images, inspect));
    EXPECT_TRUE(order.LaterWorldPassReadsTarget) << "the later view's world pass does not read the target";
    EXPECT_TRUE(order.WriteRunsBeforeTheRead) << "the later view reads the target before the first view writes it";
    EXPECT_TRUE(order.CompositeAttachesMipZeroOnly) << "the composite attaches more than mip 0 of the target";
    ASSERT_EQ(images.Targets.size(), 1u);
    const ViewReadbackResult& target = images.Targets.front();
    ASSERT_EQ(target.width, uint32_t{kViewSize});
    constexpr uint32_t kCenter = kViewSize / 2;
    EXPECT_NEAR(HalfAt(target, kCenter, kCenter, 0), 1.0f, 1e-3f) << "the target holds the red of this frame";
    EXPECT_NEAR(HalfAt(target, kCenter, kCenter, 1), 0.0f, 1e-3f);
    EXPECT_NEAR(HalfAt(target, kCenter, kCenter, 3), 1.0f, 1e-3f);
    EXPECT_EQ(PublishedRevision(*scene.Services, red.Guid), 1u) << "one frame wrote the target once";
    ViewReadbackResult lastMip{};
    ASSERT_TRUE(lastMipTicket && lastMipTicket->TryGet(lastMip));
    ASSERT_EQ(lastMip.width, 1u);
    EXPECT_NEAR(HalfAt(lastMip, 0, 0, 0), 1.0f, 1e-3f) << "the mip chain carries the red to the last mip";
    EXPECT_NEAR(HalfAt(lastMip, 0, 0, 3), 1.0f, 1e-3f);
}

// A post effect's auxiliary views (the depth pixelation bands) join the first view stage: a frame of two stages
// and the bands still writes the target before the later view reads it.
TEST(HostViewsTests, AFrameWithEffectViewsDeclaresTheirTargetsInTheFirstStage)
{
    HostViewsScene scene;
    std::string reason;
    if (!scene.Up(false, reason))
        GTEST_SKIP() << reason;
    ASSERT_FALSE(scene.Material.IsNull()) << "the cube's material did not compile";
    const RedTargetFrame red(scene);
    ECS::World& world = *scene.World;
    const ECS::EntityHandle volume = world.CreateEntity();
    world.AddComponentImmediate(volume, Components::PostProcessVolume{});
    world.AddComponentImmediate(volume, Components::DepthPixelationEffect{});
    world.AddComponentImmediate(volume, Components::Transform{});
    world.ProcessCommands();
    const auto record = [&](HostViews& views) { red.Record(views); };
    const RenderTargetTextureHandle targets[] = {red.Target};
    const auto countBandViews = [&]
    {
        const auto& views = scene.Services->Views().GetViews();
        return std::count_if(views.begin(), views.end(),
                             [](const ViewDesc& view) { return view.purpose == ViewPurpose::UtilityCapture; });
    };

    HostFrameRunner runner(scene, kViewSize, kViewSize);
    HostFrameRunner::Images images{};
    TargetReadOrder order{};
    const auto inspect = [&](RenderGraph::RGFrame& frame)
    { order = InspectTargetRead(frame, scene.Views->Targets().Import(red.Target, frame)); };
    // The bands are made at the extraction after the first frame declares the views.
    for (uint32_t frame = 0; frame < 3; ++frame)
        ASSERT_TRUE(runner.Render(record, targets, images, inspect));
    ASSERT_GT(countBandViews(), 0) << "the depth pixelation made no band views: the test does not reach its case";
    EXPECT_TRUE(order.WriteRunsBeforeTheRead) << "the later view reads the target before the first view writes it";
    ASSERT_EQ(images.Targets.size(), 1u);
    EXPECT_NEAR(HalfAt(images.Targets.front(), kViewSize / 2, kViewSize / 2, 0), 1.0f, 1e-3f);
}

// The same frame under the validation layer: the write, the mip chain and the later read have their barriers.
TEST(HostViewsTests, ATargetWrittenThenReadInTheSameFrameHasNoValidationError)
{
    HostViewsScene scene;
    std::string reason;
    if (!scene.Up(true, reason))
        GTEST_SKIP() << reason;
    ASSERT_FALSE(scene.Material.IsNull()) << "the cube's material did not compile";
    const RedTargetFrame red(scene);
    const auto record = [&](HostViews& views) { red.Record(views); };
    const RenderTargetTextureHandle targets[] = {red.Target};
    scene.Device->ResetValidationStats();
    {
        HostFrameRunner runner(scene, kViewSize, kViewSize);
        HostFrameRunner::Images images{};
        ASSERT_TRUE(runner.Render(record, targets, images, [](RenderGraph::RGFrame&) {}));
    }
    const ValidationStats stats = scene.Device->GetValidationStats();
    if (!stats.Enabled)
        GTEST_SKIP() << "the Vulkan validation layer is not installed: the frame's barriers went unchecked";
    EXPECT_EQ(stats.ErrorCount, 0u);
    for (const ValidationVuidStat& vuid : stats.Vuids)
        EXPECT_FALSE(vuid.IsError) << vuid.Vuid << " x" << vuid.Count << ": " << vuid.FirstMessage;
}

// A render target keeps the GL row order: its row 0 in memory is the bottom of the image. The canvas keeps the
// screen's: its row 0 is the top. A cube above the center shows in the target's high rows and the canvas's low rows.
TEST(HostViewsTests, ATargetsFirstRowIsTheBottomOfTheImage)
{
    HostViewsScene scene;
    std::string reason;
    if (!scene.Up(false, reason))
        GTEST_SKIP() << reason;
    ASSERT_FALSE(scene.Material.IsNull()) << "the cube's material did not compile";
    ECS::World& world = *scene.World;
    GameEngine::Testing::SpawnCube(*scene.Services, world, scene.Material, CubeAt({0.0, 0.45, 0.0}, 0.5f));
    const ECS::EntityHandle camera = SpawnCamera(world, {0.0, 0.0, -2.0});
    const RenderTargetTextureHandle target = scene.Views->Targets().Create(
        RenderTargetTextureDesc{kViewSize, kViewSize, TextureFormat::R16G16B16A16_FLOAT, false, "HostViewsTests.Rows"});
    const Mathematics::RectInt rect{0, 0, kViewSize, kViewSize};
    const auto record = [&](HostViews& views)
    {
        views.Record({.Camera = camera, .Target = target, .Viewport = rect, .Clear = kTransparent});
        views.Record({.Camera = camera, .Viewport = rect, .Clear = kTransparent});
    };
    const RenderTargetTextureHandle targets[] = {target};
    // The cube covers about rows 2 to 13 from the top of the image.
    constexpr uint32_t kCenter = kViewSize / 2;
    constexpr uint32_t kUpperRow = 8;
    constexpr uint32_t kLowerRow = kViewSize - 1 - kUpperRow;
    HostFrameRunner runner(scene, kViewSize, kViewSize);
    HostFrameRunner::Images images{};
    ASSERT_TRUE(runner.RenderUntil(record, targets, images,
                                   [&](const HostFrameRunner::Images& i)
                                   { return AlphaAt(i.Canvas, kCenter, kUpperRow) > 0.99f; }))
        << "the cube never covered the canvas above its center";
    ASSERT_EQ(images.Targets.size(), 1u);
    const ViewReadbackResult& rows = images.Targets.front();
    EXPECT_NEAR(AlphaAt(rows, kCenter, kLowerRow), 1.0f, 1e-3f) << "the top of the image is the target's last rows";
    EXPECT_NEAR(AlphaAt(rows, kCenter, kUpperRow), 0.0f, 1e-3f) << "the bottom of the image is the target's first rows";
    EXPECT_NEAR(AlphaAt(images.Canvas, kCenter, kLowerRow), 0.0f, 1e-3f) << "the canvas keeps the screen's row order";
}

// A frame whose views all draw into render targets has no canvas image: the host presents nothing. The next frame
// with a canvas view starts the canvas transparent.
TEST(HostViewsTests, AFrameWithNoCanvasViewHasNoCanvasImage)
{
    HostViewsScene scene;
    std::string reason;
    if (!scene.Up(false, reason))
        GTEST_SKIP() << reason;
    ASSERT_FALSE(scene.Material.IsNull()) << "the cube's material did not compile";
    const RedTargetFrame red(scene);
    const Mathematics::RectInt rect{0, 0, kViewSize, kViewSize};
    const Mathematics::RectInt half{0, 0, kViewSize / 2, kViewSize};
    const auto targetOnly = [&](HostViews& views)
    { views.Record({.Camera = red.Away, .Target = red.Target, .Viewport = rect, .Clear = kRed}); };
    const auto canvasRed = [&](HostViews& views) { views.Record({.Camera = red.Away, .Viewport = rect, .Clear = kRed}); };
    const auto canvasLeftRed = [&](HostViews& views)
    { views.Record({.Camera = red.Away, .Viewport = half, .Scissor = half, .Clear = kRed}); };
    const auto none = [](RenderGraph::RGFrame&) {};
    HostFrameRunner runner(scene, kViewSize, kViewSize);
    HostFrameRunner::Images images{};

    ASSERT_TRUE(runner.Render(canvasRed, {}, images, none));
    EXPECT_NEAR(HalfAt(images.Canvas, kViewSize / 2, kViewSize / 2, 0), 1.0f, 1e-3f) << "the canvas view fills it red";
    ASSERT_TRUE(runner.Render(targetOnly, {}, images, none));
    EXPECT_EQ(images.Canvas.width, 0u) << "a frame with no canvas view has a canvas image";
    ASSERT_TRUE(runner.Render(canvasLeftRed, {}, images, none));
    EXPECT_NEAR(HalfAt(images.Canvas, 0, 0, 0), 1.0f, 1e-3f) << "the view fills its half";
    EXPECT_EQ(AlphaAt(images.Canvas, kViewSize - 1, 0), 0.0f) << "the canvas starts each frame transparent";
}

// A view whose viewport moves keeps its pooled view: the pool key is the camera, the target and the viewport size.
TEST(HostViewsTests, AViewportThatMovesKeepsItsView)
{
    HostViewsScene scene;
    std::string reason;
    if (!scene.Up(false, reason))
        GTEST_SKIP() << reason;
    const ECS::EntityHandle camera = SpawnCamera(*scene.World, {0.0, 0.0, -2.0});
    const size_t viewsBefore = scene.Services->Views().GetViews().size();
    constexpr int32_t kFrames = 10;
    for (int32_t frame = 0; frame < kFrames; ++frame)
    {
        scene.Views->Record({.Camera = camera, .Viewport = {frame, 0, kViewSize, kViewSize}});
        scene.Views->PrepareViews(*scene.World, 2 * kViewSize, kViewSize);
        scene.Views->EndFrame();
    }
    EXPECT_EQ(scene.Services->Views().GetViews().size(), viewsBefore + 1) << "a moving viewport takes one view";
}

// A pooled view that no frame records for kRetireFrames frames is released.
TEST(HostViewsTests, AViewNoFrameRecordsIsReleased)
{
    HostViewsScene scene;
    std::string reason;
    if (!scene.Up(false, reason))
        GTEST_SKIP() << reason;
    const ECS::EntityHandle camera = SpawnCamera(*scene.World, {0.0, 0.0, -2.0});
    const size_t viewsBefore = scene.Services->Views().GetViews().size();
    scene.Views->Record({.Camera = camera, .Viewport = {0, 0, kViewSize, kViewSize}});
    scene.Views->Record({.Camera = camera, .Viewport = {kViewSize, 0, kViewSize, kViewSize}});
    scene.Views->PrepareViews(*scene.World, 2 * kViewSize, kViewSize);
    scene.Views->EndFrame();
    EXPECT_EQ(scene.Services->Views().GetViews().size(), viewsBefore + 2) << "each recorded rect takes a view";
    for (uint64_t frame = 1; frame < HostViews::kRetireFrames; ++frame)
        scene.Views->EndFrame();
    EXPECT_EQ(scene.Services->Views().GetViews().size(), viewsBefore + 2) << "a view is kept until it retires";
    scene.Views->EndFrame();
    EXPECT_EQ(scene.Services->Views().GetViews().size(), viewsBefore) << "an unrecorded view retires";
}
// A material binds a render target before a frame writes it: Realize makes the texture at once, and again at a new
// size.
TEST(HostViewsTests, ARealizedTargetHasItsTextureBeforeAFrameWritesIt)
{
    HostViewsScene scene;
    std::string reason;
    if (!scene.Up(false, reason))
        GTEST_SKIP() << reason;
    Engine::Renderer::RenderTargetTextures& targets = scene.Views->Targets();
    const RenderTargetTextureHandle target =
        targets.Create(RenderTargetTextureDesc{kViewSize, kViewSize, TextureFormat::RGBA8_UNORM, false, "Realized"});
    const TextureHandle first = targets.Realize(target);
    ASSERT_TRUE(first.IsValid());
    EXPECT_EQ(targets.Texture(target), first);
    EXPECT_EQ(targets.Width(target), uint32_t{kViewSize});
    EXPECT_EQ(targets.Realize(target), first) << "a texture at its size is made once";
    targets.Resize(target, kViewSize / 2, kViewSize);
    const TextureHandle resized = targets.Realize(target);
    ASSERT_TRUE(resized.IsValid());
    EXPECT_NE(resized, first) << "a new size makes a new texture";
    EXPECT_EQ(targets.Width(target), uint32_t{kViewSize / 2});
    targets.Destroy(target);
}

// The web library's pipeline, in place of the world-only pipeline the scene pins.
bool PinWebPipeline(RenderServices& services)
{
    namespace P = Engine::Renderer::Pipeline;
    P::RenderPipelineNodeRegistry& nodes = *services.Spine().GetPipelineNodeRegistry();
    TerrainECS::RegisterTerrainPipelineNodes(nodes);
    CBTTerrainECS::RegisterCBTPipelineNodes(nodes);
    TerrainGrass::RegisterTerrainGrassPipelineNodes(nodes);
    const std::optional<P::RenderPipelineBlueprint> blueprint =
        GameEngine::Testing::CompileRepoRenderGraph("Apps/WebLibrary/Assets/RenderPipelines/Web.rendergraph", nodes);
    if (!blueprint)
        return false;
    services.Spine().SetActiveRenderPipelineBlueprint(std::move(*blueprint));
    return true;
}

// Over the web pipeline, a canvas view with no clear keeps the alpha of what it draws: its pixels with no surface
// are transparent, so the view composites over the views before it.
TEST(HostViewsTests, ACanvasViewWithNoClearIsTransparentWhereItDrawsNothing)
{
    HostViewsScene scene;
    std::string reason;
    if (!scene.Up(false, reason))
        GTEST_SKIP() << reason;
    ASSERT_FALSE(scene.Material.IsNull()) << "the cube's material did not compile";
    ASSERT_TRUE(PinWebPipeline(*scene.Services)) << "the web pipeline did not compile";
    ECS::World& world = *scene.World;
    GameEngine::Testing::SpawnCube(*scene.Services, world, scene.Material, CubeAt({0.0, 0.0, 0.0}, 0.3f));
    const ECS::EntityHandle camera = SpawnCamera(world, {0.0, 0.0, -2.0});
    const Mathematics::RectInt rect{0, 0, kViewSize, kViewSize};
    const auto record = [&](HostViews& views)
    {
        views.Record({.Camera = camera, .Viewport = rect, .Clear = kRed, .Layers = RenderLayerMask::None()});
        views.Record({.Camera = camera, .Viewport = rect});
    };
    constexpr uint32_t kCenter = kViewSize / 2;
    constexpr uint32_t kLast = kViewSize - 1;
    HostFrameRunner runner(scene, kViewSize, kViewSize);
    HostFrameRunner::Images images{};
    // The cube's pipeline can take a few frames to draw: the frames go on until the red shows around a darker cube.
    const auto composited = [&](const HostFrameRunner::Images& i)
    {
        const float red = HalfAt(i.Canvas, 0, 0, 0);
        return red > 0.0f && HalfAt(i.Canvas, kLast, kLast, 0) > 0.0f && HalfAt(i.Canvas, kCenter, kCenter, 0) < red;
    };
    const bool shown = runner.RenderUntil(record, {}, images, composited);
    for (const uint32_t corner : {0u, kLast})
    {
        EXPECT_GT(HalfAt(images.Canvas, corner, corner, 0), 0.0f)
            << "the second view hides the first view's red: its pixels with no surface are opaque";
        EXPECT_NEAR(HalfAt(images.Canvas, corner, corner, 1), 0.0f, 1e-4f) << "the empty pixels add no colour";
        EXPECT_NEAR(AlphaAt(images.Canvas, corner, corner), 1.0f, 1e-3f);
    }
    ASSERT_TRUE(shown) << "the cube never covered the red at the center";
    EXPECT_NEAR(AlphaAt(images.Canvas, kCenter, kCenter), 1.0f, 1e-3f) << "the cube is opaque";
}

// A target view stores scene-linear values at exposure 1: a reference-white surface stores 1, as in a three.js
// render target, whatever sensor the world's settings default to.
TEST(HostViewsTests, ATargetViewStoresAReferenceWhiteSurfaceAsOne)
{
    HostViewsScene scene;
    std::string reason;
    if (!scene.Up(false, reason))
        GTEST_SKIP() << reason;
    ASSERT_TRUE(PinWebPipeline(*scene.Services)) << "the web pipeline did not compile";
    const GUID white = GUID::Generate();
    const Engine::Renderer::Material* registered = scene.Services->Materials().RegisterMaterialFromDocument(
        white, MaterialDocument::CreateUnlitTextured("HostViewsTests.White"), Rendering::MaterialKeyword::None,
        Engine::Renderer::MaterialSystem::BaseCompileMode::Synchronous);
    ASSERT_TRUE(registered && registered->GetGraphicsPipelineId().IsValid()) << "the unlit material did not compile";
    ECS::World& world = *scene.World;
    GameEngine::Testing::SpawnCube(*scene.Services, world, white, CubeAt({0.0, 0.0, 0.0}, 0.3f));
    // The camera of a three.js page: a fixed exposure of 1, so the canvas shows reference white as 1.
    const ECS::EntityHandle camera = SpawnCamera(world, {0.0, 0.0, -2.0}, 1.0f);
    const RenderTargetTextureHandle target = scene.Views->Targets().Create(
        RenderTargetTextureDesc{kViewSize, kViewSize, TextureFormat::R16G16B16A16_FLOAT, false, "HostViewsTests.White"});
    const Mathematics::RectInt rect{0, 0, kViewSize, kViewSize};
    const auto record = [&](HostViews& views)
    {
        views.Record({.Camera = camera, .Target = target, .Viewport = rect, .Clear = kTransparent});
        views.Record({.Camera = camera, .Viewport = rect, .Clear = kTransparent});
    };
    const RenderTargetTextureHandle targets[] = {target};
    constexpr uint32_t kCenter = kViewSize / 2;
    HostFrameRunner runner(scene, kViewSize, kViewSize);
    HostFrameRunner::Images images{};
    ASSERT_TRUE(runner.RenderUntil(record, targets, images,
                                   [&](const HostFrameRunner::Images& i)
                                   { return AlphaAt(i.Targets.front(), kCenter, kCenter) > 0.99f; }))
        << "the cube never covered the target's center";
    for (uint32_t channel = 0; channel < 3; ++channel)
        EXPECT_NEAR(HalfAt(images.Targets.front(), kCenter, kCenter, channel), 1.0f, 1e-2f)
            << "channel " << channel << ": the target holds the surface at another exposure than the canvas";
}

// A target view's exposure is the fixed 1 whatever the world's grading carries: the world's exposure compensation
// grades the canvas's sensor, and the target's override zeroes it before the camera stamp scales the exposure.
TEST(HostViewsTests, ATargetViewStoresReferenceWhiteAsOneUnderWorldExposureCompensation)
{
    HostViewsScene scene;
    std::string reason;
    if (!scene.Up(false, reason))
        GTEST_SKIP() << reason;
    ASSERT_TRUE(PinWebPipeline(*scene.Services)) << "the web pipeline did not compile";
    const GUID white = GUID::Generate();
    const Engine::Renderer::Material* registered = scene.Services->Materials().RegisterMaterialFromDocument(
        white, MaterialDocument::CreateUnlitTextured("HostViewsTests.WhiteEv"), Rendering::MaterialKeyword::None,
        Engine::Renderer::MaterialSystem::BaseCompileMode::Synchronous);
    ASSERT_TRUE(registered && registered->GetGraphicsPipelineId().IsValid()) << "the unlit material did not compile";
    ECS::World& world = *scene.World;
    GameEngine::Testing::SpawnCube(*scene.Services, world, white, CubeAt({0.0, 0.0, 0.0}, 0.3f));
    const ECS::EntityHandle camera = SpawnCamera(world, {0.0, 0.0, -2.0}, 1.0f);
    const RenderTargetTextureHandle target = scene.Views->Targets().Create(
        RenderTargetTextureDesc{kViewSize, kViewSize, TextureFormat::R16G16B16A16_FLOAT, false,
                                "HostViewsTests.WhiteEv"});
    const Mathematics::RectInt rect{0, 0, kViewSize, kViewSize};
    const auto record = [&](HostViews& views)
    {
        // The world's grading carries +1 EV of exposure compensation. Extraction rewrites the world
        // settings every frame, so the test sets them where the frame reads them: after the extraction
        // and before PrepareViews.
        Engine::Renderer::PostProcessSettings worldSettings{};
        worldSettings.ExposureCompensationEv = 1.0f;
        scene.Services->SetWorldPostProcessSettings(world.GetWorldId(), worldSettings);
        views.Record({.Camera = camera, .Target = target, .Viewport = rect, .Clear = kTransparent});
        views.Record({.Camera = camera, .Viewport = rect, .Clear = kTransparent});
    };
    const RenderTargetTextureHandle targets[] = {target};
    constexpr uint32_t kCenter = kViewSize / 2;
    HostFrameRunner runner(scene, kViewSize, kViewSize);
    HostFrameRunner::Images images{};
    ASSERT_TRUE(runner.RenderUntil(record, targets, images,
                                   [&](const HostFrameRunner::Images& i)
                                   { return AlphaAt(i.Targets.front(), kCenter, kCenter) > 0.99f; }))
        << "the cube never covered the target's center";
    for (uint32_t channel = 0; channel < 3; ++channel)
        EXPECT_NEAR(HalfAt(images.Targets.front(), kCenter, kCenter, channel), 1.0f, 1e-2f)
            << "channel " << channel << ": the world's compensation scaled the target's fixed exposure";
}

// A newly allocated pooled view (canvas or render target) draws the scene on its very first frame, matching the settled
// image rather than drawing empty pixels until frame 2.
TEST(HostViewsTests, FirstFrameOfNewPooledCanvasAndTargetViewsDrawsSettledImage)
{
    HostViewsScene scene;
    std::string reason;
    if (!scene.Up(false, reason))
        GTEST_SKIP() << reason;
    ASSERT_TRUE(PinWebPipeline(*scene.Services)) << "the web pipeline did not compile";
    const GUID white = GUID::Generate();
    const Engine::Renderer::Material* registered = scene.Services->Materials().RegisterMaterialFromDocument(
        white, MaterialDocument::CreateUnlitTextured("HostViewsTests.FirstFrameWhite"), Rendering::MaterialKeyword::None,
        Engine::Renderer::MaterialSystem::BaseCompileMode::Synchronous);
    ASSERT_TRUE(registered && registered->GetGraphicsPipelineId().IsValid()) << "the unlit material did not compile";
    ECS::World& world = *scene.World;
    GameEngine::Testing::SpawnCube(*scene.Services, world, white, CubeAt({0.0, 0.0, 0.0}, 0.3f));
    const ECS::EntityHandle warmupCamera = SpawnCamera(world, {0.0, 0.0, -2.0}, 1.0f);
    const ECS::EntityHandle camera = SpawnCamera(world, {0.0, 0.0, -2.0}, 1.0f);
    const RenderTargetTextureHandle target = scene.Views->Targets().Create(
        RenderTargetTextureDesc{kViewSize, kViewSize, TextureFormat::R16G16B16A16_FLOAT, false,
                                "HostViewsTests.FirstFrameTarget"});
    const Mathematics::RectInt rect{0, 0, kViewSize, kViewSize};
    const auto warmupRecord = [&](HostViews& views)
    {
        views.Record({.Camera = warmupCamera, .Viewport = rect, .Clear = kTransparent});
    };
    const auto record = [&](HostViews& views)
    {
        views.Record({.Camera = camera, .Target = target, .Viewport = rect, .Clear = kTransparent});
        views.Record({.Camera = camera, .Viewport = rect, .Clear = kTransparent});
    };
    const RenderTargetTextureHandle targets[] = {target};
    const auto none = [](RenderGraph::RGFrame&) {};
    constexpr uint32_t kCenter = kViewSize / 2;

    HostFrameRunner runner(scene, kViewSize, kViewSize);
    HostFrameRunner::Images warmupImages{};
    ASSERT_TRUE(runner.RenderUntil(warmupRecord, {}, warmupImages,
                                   [&](const HostFrameRunner::Images& i)
                                   { return AlphaAt(i.Canvas, kCenter, kCenter) > 0.99f; }))
        << "the material variants never warmed";

    HostFrameRunner::Images frame0{};
    HostFrameRunner::Images frame1{};
    // First frame recording `camera` on both a new pooled target view and a new pooled canvas view.
    ASSERT_TRUE(runner.Render(record, targets, frame0, none));
    ASSERT_TRUE(runner.Render(record, targets, frame1, none));

    ASSERT_EQ(frame0.Targets.size(), 1u);
    ASSERT_EQ(frame1.Targets.size(), 1u);
    EXPECT_NEAR(AlphaAt(frame0.Targets.front(), kCenter, kCenter), 1.0f, 1e-3f)
        << "the first frame of a pooled target view drew nothing";
    EXPECT_NEAR(AlphaAt(frame0.Canvas, kCenter, kCenter), 1.0f, 1e-3f)
        << "the first frame of a pooled canvas view drew nothing";
    EXPECT_NEAR(AlphaAt(frame0.Canvas, 0, 0), 0.0f, 1e-3f) << "the corner stays transparent";
    for (uint32_t channel = 0; channel < 3; ++channel)
    {
        EXPECT_NEAR(HalfAt(frame0.Targets.front(), kCenter, kCenter, channel), 1.0f, 1e-2f)
            << "target channel " << channel << " differed on frame 0";
        EXPECT_GT(HalfAt(frame0.Canvas, kCenter, kCenter, channel), 0.5f)
            << "canvas channel " << channel << " was unexposed or empty on frame 0";
        EXPECT_NEAR(HalfAt(frame0.Canvas, kCenter, kCenter, channel),
                    HalfAt(frame1.Canvas, kCenter, kCenter, channel), 1e-2f)
            << "canvas channel " << channel << " on frame 0 differed from the settled frame";
    }
}

// A pooled view added after steady state, or a pooled view that slept until its participation lapsed, draws on its
// first active frame.
TEST(HostViewsTests, LatePooledViewAddedAfterSteadyStateDrawsOnItsFirstFrame)
{
    HostViewsScene scene;
    std::string reason;
    if (!scene.Up(false, reason))
        GTEST_SKIP() << reason;
    ASSERT_TRUE(PinWebPipeline(*scene.Services)) << "the web pipeline did not compile";
    const GUID white = GUID::Generate();
    const Engine::Renderer::Material* registered = scene.Services->Materials().RegisterMaterialFromDocument(
        white, MaterialDocument::CreateUnlitTextured("HostViewsTests.LateViewWhite"), Rendering::MaterialKeyword::None,
        Engine::Renderer::MaterialSystem::BaseCompileMode::Synchronous);
    ASSERT_TRUE(registered && registered->GetGraphicsPipelineId().IsValid()) << "the unlit material did not compile";
    ECS::World& world = *scene.World;
    GameEngine::Testing::SpawnCube(*scene.Services, world, white, CubeAt({0.0, 0.0, 0.0}, 0.3f));
    const ECS::EntityHandle primaryCamera = SpawnCamera(world, {0.0, 0.0, -2.0}, 1.0f);
    const ECS::EntityHandle secondaryCamera = SpawnCamera(world, {0.0, 0.0, -2.0}, 1.0f);
    const RenderTargetTextureHandle secondaryTarget = scene.Views->Targets().Create(
        RenderTargetTextureDesc{kViewSize, kViewSize, TextureFormat::R16G16B16A16_FLOAT, false,
                                "HostViewsTests.LateTarget"});
    const Mathematics::RectInt rect{0, 0, kViewSize, kViewSize};
    const auto primaryOnly = [&](HostViews& views)
    {
        views.Record({.Camera = primaryCamera, .Viewport = rect, .Clear = kTransparent});
    };
    const auto withSecondary = [&](HostViews& views)
    {
        views.Record({.Camera = secondaryCamera, .Target = secondaryTarget, .Viewport = rect, .Clear = kTransparent});
        views.Record({.Camera = primaryCamera, .Viewport = rect, .Clear = kTransparent});
    };
    const RenderTargetTextureHandle targets[] = {secondaryTarget};
    const auto none = [](RenderGraph::RGFrame&) {};
    constexpr uint32_t kCenter = kViewSize / 2;

    HostFrameRunner runner(scene, kViewSize, kViewSize);
    HostFrameRunner::Images images{};
    // Steady state on the primary view before introducing the secondary view.
    ASSERT_TRUE(runner.RenderUntil(primaryOnly, {}, images,
                                   [&](const HostFrameRunner::Images& i)
                                   { return AlphaAt(i.Canvas, kCenter, kCenter) > 0.99f; }))
        << "the primary view never warmed the material";
    ASSERT_TRUE(runner.Render(primaryOnly, {}, images, none));

    // Frame 2 introduces the secondary pooled target view: it must draw on this very first frame.
    ASSERT_TRUE(runner.Render(withSecondary, targets, images, none));
    ASSERT_EQ(images.Targets.size(), 1u);
    EXPECT_NEAR(AlphaAt(images.Targets.front(), kCenter, kCenter), 1.0f, 1e-3f)
        << "a newly added pooled view drew nothing on its first frame";

    // Skip recording the secondary view for two frames so its RequestViewFrame participation lapses to 0.
    ASSERT_TRUE(runner.Render(primaryOnly, {}, images, none));
    ASSERT_TRUE(runner.Render(primaryOnly, {}, images, none));

    // Frame 5 wakes the reused pooled secondary view: it must draw on its wake-up frame too.
    ASSERT_TRUE(runner.Render(withSecondary, targets, images, none));
    ASSERT_EQ(images.Targets.size(), 1u);
    EXPECT_NEAR(AlphaAt(images.Targets.front(), kCenter, kCenter), 1.0f, 1e-3f)
        << "a waking pooled view drew nothing on its first active frame";
}

} // namespace
