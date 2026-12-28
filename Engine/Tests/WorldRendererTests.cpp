#include "Components/Rendering/Camera.h"
#include "Components/Rendering/Light.h"
#include "Components/Rendering/MeshRenderer.h"
#include "Components/Rendering/RenderSorting.h"
#include "Components/Rendering/Sprite2D.h"
#include "Components/Transform.h"
#include "Core/Application.h"
#include "Core/Engine.h"
#include "ECS/ECSTemplates.h"
#include "ECS/Entity.h"
#include "ECS/SystemScheduling.h"
#include "ECS/World.h"
#include "Engine/Hosting/RuntimeFrameReadback.h"
#include "Engine/Hosting/RuntimeHost.h"
#include "Engine/Rendering/DefaultWorldRenderer.h"
#include "Engine/Rendering/FrameOrchestrator.h"
#include "Engine/Rendering/IWorldRenderer.h"
#include "Engine/Rendering/Layered2DWorldRenderer.h"
#include "Engine/Rendering/Pipeline/PipelineFrameResources.h"
#include "Engine/Rendering/RenderDeviceContext.h"
#include "Engine/Rendering/RenderSceneDeltaAbi.h"
#include "Engine/Rendering/RenderSceneDeltaExtractor.h"
#include "Engine/Rendering/ViewReadbackUtils.h"
#include "Engine/Rendering/WorldRendererRegistry.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/PassPhase.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
#include "RuntimeHostTestBringUp.h"
#include "ScopedPlatformCacheRoot.h"
#include "Types/Color.h"
#include "UI/UITextureSpace.h"

#include <gtest/gtest.h>

#include <cmath>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <vector>

namespace
{
using namespace GameEngine;
using namespace GameEngine::Engine::Renderer;
namespace fs = std::filesystem;

constexpr float kClearR = 0.25f;
constexpr float kClearG = 0.75f;
constexpr float kClearB = 0.125f;

uint8_t LinearToSrgbByte(float linear)
{
    const float clamped = linear < 0.0f ? 0.0f : (linear > 1.0f ? 1.0f : linear);
    const float encoded = clamped <= 0.0031308f
                              ? clamped * 12.92f
                              : 1.055f * std::pow(clamped, 1.0f / 2.4f) - 0.055f;
    return static_cast<uint8_t>(std::lround(encoded * 255.0f));
}

class CustomWorldTestApp final : public Application
{
  public:
    using Application::Application;
};

class CounterExtractionSystem : public ECS::ISystem
{
  public:
    explicit CounterExtractionSystem(int* tickCount) : m_TickCount(tickCount) {}
    void Update(ECS::World& /*world*/, float32 /*deltaTime*/) override { ++(*m_TickCount); }
    const char* GetName() const override { return "MockCustomExtraction"; }

  private:
    int* m_TickCount = nullptr;
};

class MockWorldRenderer final : public IWorldRenderer
{
  public:
    bool Initialize(const RendererInitContext& /*context*/) override { return true; }
    void Shutdown() override {}
    Rendering::IDevice* GetDevice() const override { return nullptr; }

    void RegisterWorldHooks(ECS::World& /*world*/) override { ++RegisterHooksCalls; }
    void AddExtractionSystems(ECS::SystemScheduleBuilder& schedule) override
    {
        ++AddSystemsCalls;
        schedule.Add<CounterExtractionSystem>("MockCustomExtraction", ECS::SystemPhase::Extraction, 10,
                                              {}, &CustomSystemTicks);
    }
    bool BeginWorldUpdate(ECS::World& /*world*/, float32 /*deltaTime*/,
                          WorldUpdateContext& /*context*/) override
    {
        ++BeginUpdateCalls;
        return AllowUpdate;
    }
    void EndWorldUpdate(ECS::World& /*world*/) override { ++EndUpdateCalls; }

    int RegisterHooksCalls = 0;
    int AddSystemsCalls = 0;
    int BeginUpdateCalls = 0;
    int EndUpdateCalls = 0;
    int CustomSystemTicks = 0;
    bool AllowUpdate = true;
};

class SolidColorWorldRenderer final : public IWorldRenderer
{
  public:
    SolidColorWorldRenderer(int* submittedCalls, int* retiredCalls)
        : m_SubmittedCalls(submittedCalls), m_RetiredCalls(retiredCalls)
    {
    }

    bool Initialize(const RendererInitContext& context) override
    {
        m_Device = context.Device;
        return m_Device != nullptr;
    }
    void Shutdown() override { m_Device = nullptr; }
    Rendering::IDevice* GetDevice() const override { return m_Device; }

    Rendering::ViewId CreateView(std::string_view /*debugName*/) override { return m_NextViewId++; }
    void DestroyView(Rendering::ViewId /*viewId*/) override {}

    std::span<const ViewRenderOutput> RenderViews(Rendering::RenderGraph::RGFrame& frame,
                                                  std::span<const ViewRenderRequest> requests,
                                                  const FrameRenderContext& /*context*/) override
    {
        m_Outputs.clear();
        for (const ViewRenderRequest& req : requests)
        {
            const uint32_t usage = static_cast<uint32_t>(Rendering::TextureUsage::RenderTarget) |
                                   static_cast<uint32_t>(Rendering::TextureUsage::ShaderResource);
            const Rendering::TextureDesc desc = Pipeline::MakeViewTargetDescRG(
                "SolidColorWorldRenderer.Color", req.Width, req.Height,
                Rendering::TextureFormat::R16G16B16A16_FLOAT, usage, 1u);
            const Rendering::RenderGraph::RGTexture target =
                frame.CreateTexture("SolidColorWorldRenderer.Color", desc);

            Rendering::RenderGraph::RGAttachmentOps ops{};
            ops.Load = Rendering::RenderGraph::RGLoadOp::Clear;
            ops.Store = Rendering::RenderGraph::RGStoreOp::Store;
            ops.Clear.Color = ColorLinear(kClearR, kClearG, kClearB, 1.0f);
            frame.AddPass(
                "SolidColorWorldRenderer.Clear", Rendering::PassPhase::kDefault,
                [target, ops](Rendering::RenderGraph::RGPassBuilder& p)
                {
                    p.AttachColor(0, target, ops);
                },
                [](Rendering::RenderGraph::RGContext& /*c*/) {});

            ViewRenderOutput out{};
            out.View = req.View;
            out.FinalColor = target;
            out.ColorSpace = UI::UITextureSpace::DisplayLinearSdr();
            m_Outputs.push_back(out);
        }
        return m_Outputs;
    }

    void OnFrameSubmitted(Rendering::RenderGraph::RGFrame& /*frame*/,
                          const Rendering::IDevice::GpuSyncToken& /*token*/) override
    {
        if (m_SubmittedCalls)
            ++(*m_SubmittedCalls);
    }

    void OnFrameStreamRetired(Rendering::RenderGraph::RGFrame& /*frame*/) override
    {
        if (m_RetiredCalls)
            ++(*m_RetiredCalls);
    }

  private:
    int* m_SubmittedCalls = nullptr;
    int* m_RetiredCalls = nullptr;
    Rendering::IDevice* m_Device = nullptr;
    Rendering::ViewId m_NextViewId = 1;
    std::vector<ViewRenderOutput> m_Outputs;
};
} // namespace

TEST(WorldRendererTests, RegistryCreatesDefaultAndCustomRenderers)
{
    auto& registry = WorldRendererRegistry::Get();
    EXPECT_TRUE(registry.Has(""));
    EXPECT_TRUE(registry.Has(WorldRendererRegistry::kDefaultRendererId));

    std::unique_ptr<IWorldRenderer> defaultRenderer = registry.Create("");
    ASSERT_NE(defaultRenderer, nullptr);
    EXPECT_NE(dynamic_cast<DefaultWorldRenderer*>(defaultRenderer.get()), nullptr);
    EXPECT_EQ(defaultRenderer->GetExtension<IRenderPipelineHostExtension>(), nullptr);
    EXPECT_EQ(defaultRenderer->GetExtension<DefaultRendererExtension>(), nullptr);

    constexpr std::string_view kCustomId = "test.mock_world_renderer";
    EXPECT_FALSE(registry.Has(kCustomId));
    registry.Register(kCustomId, []() { return std::make_unique<MockWorldRenderer>(); });
    EXPECT_TRUE(registry.Has(kCustomId));

    std::unique_ptr<IWorldRenderer> custom = registry.Create(kCustomId);
    ASSERT_NE(custom, nullptr);
    EXPECT_EQ(custom->GetExtension<DefaultRendererExtension>(), nullptr);
    EXPECT_EQ(custom->GetExtension<IRenderPipelineHostExtension>(), nullptr);

    EXPECT_TRUE(registry.Unregister(kCustomId));
    EXPECT_FALSE(registry.Has(kCustomId));
    EXPECT_EQ(registry.Create(kCustomId), nullptr);
}

TEST(WorldRendererTests, RenderingLoopDrivesCustomWorldRendererWithoutRenderServices)
{
    const fs::path previousCwd = fs::current_path();
    const fs::path root = fs::temp_directory_path() / ("world-renderer-loop-" + GUID::Generate().ToString());
    ApplicationConfig config = Testing::ConfigureRuntimeHostTestEngine("WorldRendererLoopTest", root);
    config.Headless = true;
    CustomWorldTestApp app(config);
    ASSERT_TRUE(app.Initialize());

    auto& engine = EngineCore::GetInstance();
    MockWorldRenderer mock;
    ASSERT_TRUE(engine.EnableRenderingLoop(&mock));
    EXPECT_EQ(engine.GetWorldRenderer(), &mock);
    EXPECT_EQ(engine.GetRenderServices(), nullptr);
    EXPECT_GE(mock.RegisterHooksCalls, 1);
    EXPECT_EQ(mock.AddSystemsCalls, 1);

    engine.StepRenderingLoop(1.0f / 60.0f);
    EXPECT_EQ(mock.BeginUpdateCalls, 1);
    EXPECT_EQ(mock.EndUpdateCalls, 1);
    EXPECT_EQ(mock.CustomSystemTicks, 1);

    mock.AllowUpdate = false;
    engine.StepRenderingLoop(1.0f / 60.0f);
    EXPECT_EQ(mock.BeginUpdateCalls, 2);
    EXPECT_EQ(mock.EndUpdateCalls, 1);
    EXPECT_EQ(mock.CustomSystemTicks, 1);

    engine.DisableRenderingLoop();
    EXPECT_EQ(engine.GetWorldRenderer(), nullptr);
    app.Shutdown();

    std::error_code ec;
    fs::current_path(previousCwd, ec);
    fs::remove_all(root, ec);
}

TEST(WorldRendererTests, RuntimeHostRendersAndReadsBackCustomSolidColorWorldRenderer)
{
    const fs::path previousCwd = fs::current_path();
    const fs::path root = fs::temp_directory_path() / ("world-renderer-host-" + GUID::Generate().ToString());
    TestUtils::ScopedPlatformCacheRoot cacheRoot(root / "cache-root");

    ApplicationConfig config = Testing::ConfigureRuntimeHostTestEngine("WorldRendererHostTest", root);
    config.Offscreen = true;
    CustomWorldTestApp app(config);

    IWorldRenderer* rawRenderer = nullptr;
    int submittedCalls = 0;
    int retiredCalls = 0;
    std::shared_ptr<Rendering::RGReadbackTicket> ticket;
    std::optional<UI::UITextureSpace> presentSpace;

    RuntimeHostDesc desc = Testing::MakeRuntimeHostTestDesc("WorldRendererHostTest", "");
    desc.WorldRendererFactory = [&rawRenderer, &submittedCalls, &retiredCalls]() -> std::unique_ptr<IWorldRenderer>
    {
        auto renderer = std::make_unique<SolidColorWorldRenderer>(&submittedCalls, &retiredCalls);
        rawRenderer = renderer.get();
        return renderer;
    };

    RuntimeHostHooks hooks;
    hooks.OnFrameComposited = [&ticket, &presentSpace](RuntimeFrameReadback& readback)
    {
        if (!readback.GetComposite().PresentSrc.IsValid())
            return;
        ticket = Rendering::RequestTextureReadbackRG(&readback.GetDevice(), readback.GetFrame(),
                                                     readback.GetComposite().PresentSrc,
                                                     "WorldRendererTests.SolidColor");
        presentSpace = readback.GetComposite().PresentSpace;
    };

    RuntimeHost host(app, desc, std::move(hooks));
    ASSERT_TRUE(app.Initialize());
    ASSERT_NO_FATAL_FAILURE(Testing::UseTheStagedRuntimeAssets());
    Testing::BringUpWindowAndDevice(host);
    if (!::testing::Test::IsSkipped())
    {
        ASSERT_NE(rawRenderer, nullptr);
        EXPECT_EQ(host.GetRenderDeviceContext()->GetWorldRenderer(), rawRenderer);
        EXPECT_EQ(host.GetRenderDeviceContext()->GetRenderServices(), nullptr);
        EXPECT_EQ(host.LoadRenderPipeline(), PipelineResolveFailure::None);

        RuntimeFrameResult result = RuntimeFrameResult::DeviceSkippedFrame;
        for (int attempt = 0; attempt < Testing::kMostSkippedFramesInARow; ++attempt)
        {
            result = host.Render(1.0f / 60.0f);
            if (result == RuntimeFrameResult::Rendered)
                break;
        }
        ASSERT_EQ(result, RuntimeFrameResult::Rendered) << Testing::DescribeSkippedFrames(result);
        host.GetRenderDeviceContext()->GetDevice()->WaitForIdle();

        EXPECT_GE(submittedCalls, 1);
        ASSERT_TRUE(ticket);
        ASSERT_TRUE(presentSpace.has_value());
        Rendering::ViewReadbackResult readback{};
        ASSERT_TRUE(ticket->TryGet(readback));
        const std::vector<uint8_t> rgba = Rendering::ReadbackToRgba8Srgb(readback, *presentSpace);
        ASSERT_GE(rgba.size(), 4u);

        const uint8_t expectedR = LinearToSrgbByte(kClearR);
        const uint8_t expectedG = LinearToSrgbByte(kClearG);
        const uint8_t expectedB = LinearToSrgbByte(kClearB);
        EXPECT_NEAR(rgba[0], expectedR, 2);
        EXPECT_NEAR(rgba[1], expectedG, 2);
        EXPECT_NEAR(rgba[2], expectedB, 2);
    }

    ticket.reset();
    const bool hadRenderer = (rawRenderer != nullptr);
    host.Shutdown();
    rawRenderer = nullptr;
    if (hadRenderer)
        EXPECT_GE(retiredCalls, 1);
    app.Shutdown();

    std::error_code ec;
    fs::current_path(previousCwd, ec);
    fs::remove_all(root, ec);
}

TEST(WorldRendererTests, RenderSceneDeltaExtractsIncrementalDirtyUpdatesRemovalsAndGoldenDigest)
{
    ECS::World world;
    Components::WorldTransform wt{};
    wt.Position = Mathematics::WorldPosition{1.0, 2.0, 3.0};
    wt.Basis = Mathematics::Matrix3x3::Identity();
    wt.Version = 1u;

    Components::Sprite2D sp{};
    sp.Tint = ColorLinear(1.0f, 0.25f, 0.5f, 1.0f);
    sp.Visible = true;
    Components::MeshRenderer mr{};
    mr.meshId = 2u;
    Components::Light light{};
    light.Type = Components::LightType::Point;
    light.Intensity = 4.0f;
    Components::Camera cam{};
    cam.Perspective = false;
    cam.OrthographicSize = 10.0f;

    const ECS::EntityHandle entA = world.Create()
        .Set<Components::WorldTransform>(wt)
        .Set<Components::Sprite2D>(sp)
        .Set<Components::MeshRenderer>(mr)
        .GetHandle();
    const ECS::EntityHandle entB = world.Create()
        .Set<Components::WorldTransform>(wt)
        .Set<Components::Light>(light)
        .Set<Components::Camera>(cam)
        .GetHandle();
    world.ProcessCommands();

    GeRenderSceneDeltaExtractor* extractor = ge_render_delta_create_extractor();
    ASSERT_NE(extractor, nullptr);

    GeRenderSceneDeltaPacket pkt1{};
    ASSERT_EQ(ge_render_delta_extract_world(extractor, &world, 1ull, &pkt1), 1);
    EXPECT_EQ(pkt1.abiVersion, GE_RENDER_SCENE_DELTA_ABI_VERSION);
    EXPECT_EQ(pkt1.fullSync, 1u);
    EXPECT_EQ(pkt1.transformCount, 2u);
    EXPECT_EQ(pkt1.meshInstanceCount, 1u);
    EXPECT_EQ(pkt1.spriteCount, 1u);
    EXPECT_EQ(pkt1.lightCount, 1u);
    EXPECT_EQ(pkt1.cameraCount, 1u);
    EXPECT_EQ(pkt1.removedEntityCount, 0u);
    const uint64_t golden1 = ge_render_delta_packet_digest(&pkt1);
    EXPECT_NE(golden1, 0u);

    // Steady frame emits zero dirty records.
    GeRenderSceneDeltaPacket pkt2{};
    ASSERT_EQ(ge_render_delta_extract_world(extractor, &world, 2ull, &pkt2), 1);
    EXPECT_EQ(pkt2.fullSync, 0u);
    EXPECT_EQ(pkt2.transformCount, 0u);
    EXPECT_EQ(pkt2.spriteCount, 0u);
    EXPECT_EQ(pkt2.removedEntityCount, 0u);

    // Mutate only entity A transform + sprite.
    wt.Position.X = 5.0;
    wt.Version = 2u;
    sp.Tint = ColorLinear(0.0f, 1.0f, 0.0f, 1.0f);
    ECS::Entity(&world, entA).Set<Components::WorldTransform>(wt).Set<Components::Sprite2D>(sp);
    world.ProcessCommands();
    GeRenderSceneDeltaPacket pkt3{};
    ASSERT_EQ(ge_render_delta_extract_world(extractor, &world, 3ull, &pkt3), 1);
    EXPECT_EQ(pkt3.transformCount, 1u);
    EXPECT_EQ(pkt3.spriteCount, 1u);
    EXPECT_EQ(pkt3.meshInstanceCount, 0u);
    EXPECT_EQ(pkt3.lightCount, 0u);
    EXPECT_EQ(pkt3.cameraCount, 0u);
    EXPECT_EQ(pkt3.transforms[0].entityId, entA.Bits());

    // Destroy entity B -> reported in removedEntityIds.
    world.DestroyEntity(entB);
    world.ProcessCommands();
    GeRenderSceneDeltaPacket pkt4{};
    ASSERT_EQ(ge_render_delta_extract_world(extractor, &world, 4ull, &pkt4), 1);
    ASSERT_EQ(pkt4.removedEntityCount, 1u);
    EXPECT_EQ(pkt4.removedEntityIds[0], entB.Bits());

    // ForceFullSync is repeatable with an identical digest.
    ge_render_delta_force_full_sync(extractor);
    GeRenderSceneDeltaPacket pkt5{};
    ASSERT_EQ(ge_render_delta_extract_world(extractor, &world, 5ull, &pkt5), 1);
    const uint64_t digestA = ge_render_delta_packet_digest(&pkt5);
    ge_render_delta_force_full_sync(extractor);
    GeRenderSceneDeltaPacket pkt6{};
    ASSERT_EQ(ge_render_delta_extract_world(extractor, &world, 6ull, &pkt6), 1);
    EXPECT_EQ(ge_render_delta_packet_digest(&pkt6), digestA);

    ge_render_delta_destroy_extractor(extractor);
}

TEST(WorldRendererTests, Layered2DWorldRendererRendersSortedAlphaBlendedSpritesWithoutRenderServices)
{
    ASSERT_TRUE(WorldRendererRegistry::Get().Has(WorldRendererRegistry::kLayered2DRendererId));
    auto created = WorldRendererRegistry::Get().Create(WorldRendererRegistry::kLayered2DRendererId);
    ASSERT_NE(created, nullptr);

    const fs::path previousCwd = fs::current_path();
    const fs::path root = fs::temp_directory_path() / ("lucia-layered-2d-" + GUID::Generate().ToString());
    TestUtils::ScopedPlatformCacheRoot cacheRoot(root / "cache-root");

    ApplicationConfig config = Testing::ConfigureRuntimeHostTestEngine("Layered2DHostTest", root);
    config.Offscreen = true;
    CustomWorldTestApp app(config);
    Layered2DWorldRenderer* raw2d = nullptr;
    std::shared_ptr<Rendering::RGReadbackTicket> ticket;
    std::optional<UI::UITextureSpace> presentSpace;
    uint64_t uploadsAfterFrame1 = 0u;
    uint64_t uploadsAfterFrame2 = 0u;

    RuntimeHostDesc desc = Testing::MakeRuntimeHostTestDesc("Layered2DHostTest", "");
    desc.WorldRendererFactory = [&raw2d]() -> std::unique_ptr<IWorldRenderer>
    {
        auto r = std::make_unique<Layered2DWorldRenderer>();
        raw2d = r.get();
        return r;
    };

    RuntimeHostHooks hooks;
    hooks.OnFrameComposited = [&ticket, &presentSpace](RuntimeFrameReadback& readback)
    {
        if (!readback.GetComposite().PresentSrc.IsValid())
            return;
        ticket = Rendering::RequestTextureReadbackRG(&readback.GetDevice(), readback.GetFrame(),
                                                     readback.GetComposite().PresentSrc,
                                                     "WorldRendererTests.Layered2D");
        presentSpace = readback.GetComposite().PresentSpace;
    };

    RuntimeHost host(app, desc, std::move(hooks));
    ASSERT_TRUE(app.Initialize());
    ASSERT_NO_FATAL_FAILURE(Testing::UseTheStagedRuntimeAssets());
    Testing::BringUpWindowAndDevice(host);
    if (!::testing::Test::IsSkipped())
    {
        ASSERT_NE(raw2d, nullptr);
        EXPECT_EQ(host.GetRenderDeviceContext()->GetRenderServices(), nullptr);
        ASSERT_EQ(host.LoadRenderPipeline(), PipelineResolveFailure::None);

        ECS::World* worldPtr = EngineCore::GetInstance().GetPrimaryWorld();
        ASSERT_NE(worldPtr, nullptr);
        ECS::World& world = *worldPtr;
        Components::WorldTransform backWt{};
        backWt.Position = Mathematics::WorldPosition{0.0, 0.0, 1.0};
        backWt.Basis = Mathematics::Matrix3x3::Identity();
        backWt.Basis.Data()[0] = 20.0f;
        backWt.Basis.Data()[4] = 20.0f;
        backWt.Version = 1u;
        Components::Sprite2D backSp{};
        backSp.Tint = ColorLinear(0.0f, 0.0f, 1.0f, 1.0f);
        backSp.Visible = true;
        Components::RenderSorting backSort{};
        backSort.Layer = 0;

        Components::WorldTransform frontWt = backWt;
        frontWt.Position.Z = 0.0;
        Components::Sprite2D frontSp{};
        frontSp.Tint = ColorLinear(1.0f, 0.0f, 0.0f, 0.5f);
        frontSp.Visible = true;
        Components::RenderSorting frontSort{};
        frontSort.Layer = 1;

        world.Create().Set<Components::WorldTransform>(backWt).Set<Components::Sprite2D>(backSp)
            .Set<Components::RenderSorting>(backSort);
        world.Create().Set<Components::WorldTransform>(frontWt).Set<Components::Sprite2D>(frontSp)
            .Set<Components::RenderSorting>(frontSort);
        world.ProcessCommands();

        auto renderOne = [&]()
        {
            RuntimeFrameResult result = RuntimeFrameResult::DeviceSkippedFrame;
            for (int attempt = 0; attempt < Testing::kMostSkippedFramesInARow; ++attempt)
            {
                result = host.Render(1.0f / 60.0f);
                if (result == RuntimeFrameResult::Rendered)
                    break;
            }
            ASSERT_EQ(result, RuntimeFrameResult::Rendered) << Testing::DescribeSkippedFrames(result);
            host.GetRenderDeviceContext()->GetDevice()->WaitForIdle();
        };

        ASSERT_NO_FATAL_FAILURE(renderOne());
        uploadsAfterFrame1 = raw2d->GetSpriteUploadCount();
        EXPECT_EQ(uploadsAfterFrame1, 1u);

        ASSERT_NO_FATAL_FAILURE(renderOne());
        uploadsAfterFrame2 = raw2d->GetSpriteUploadCount();
        EXPECT_EQ(uploadsAfterFrame2, 1u); // retained buffer must skip re-upload on unchanged frame

        ASSERT_TRUE(ticket);
        ASSERT_TRUE(presentSpace.has_value());
        Rendering::ViewReadbackResult rb{};
        ASSERT_TRUE(ticket->TryGet(rb));
        const std::vector<uint8_t> rgba = Rendering::ReadbackToRgba8Srgb(rb, *presentSpace);
        ASSERT_GE(rgba.size(), static_cast<size_t>(rb.width) * rb.height * 4u);
        const size_t center = (static_cast<size_t>(rb.height / 2u) * rb.width + (rb.width / 2u)) * 4u;
        // 0.5 alpha red over opaque blue -> linear (0.5, 0.0, 0.5)
        EXPECT_NEAR(rgba[center + 0u], LinearToSrgbByte(0.5f), 8);
        EXPECT_NEAR(rgba[center + 1u], 0, 4);
        EXPECT_NEAR(rgba[center + 2u], LinearToSrgbByte(0.5f), 8);
    }

    ticket.reset();
    host.Shutdown();
    raw2d = nullptr;
    app.Shutdown();

    std::error_code ec;
    fs::current_path(previousCwd, ec);
    fs::remove_all(root, ec);
}
