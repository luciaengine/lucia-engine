#include "Core/Application.h"
#include "Core/Engine.h"
#include "ECS/SystemScheduling.h"
#include "ECS/World.h"
#include "Engine/Hosting/RuntimeFrameReadback.h"
#include "Engine/Hosting/RuntimeHost.h"
#include "Engine/Rendering/DefaultWorldRenderer.h"
#include "Engine/Rendering/FrameOrchestrator.h"
#include "Engine/Rendering/IWorldRenderer.h"
#include "Engine/Rendering/Pipeline/PipelineFrameResources.h"
#include "Engine/Rendering/RenderDeviceContext.h"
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
