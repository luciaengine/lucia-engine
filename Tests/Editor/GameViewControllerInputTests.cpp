#include <gtest/gtest.h>

#include "Core/Engine.h"
#include "Components/Rendering/Camera.h"
#include "Components/SceneEntityTag.h"
#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "Engine/Rendering/ExposureReadbackFeature.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/Pipeline/PipelineFrameResources.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
#include "TestDeviceHelper.h"
#include "ECS/Entity.h"
#include "Engine/GameUI/GameUIHost.h"
#include "Engine/GameUI/GameplayUI.h"
#include "EditorChangeNotifications.h"
#include "GameView/GameCameraLens.h"
#include "GameView/GameViewController.h"
#include "Input/InputSystem.h"
#include "Input/KeyCodes.h"
#include "Mathematics/Angle.h"
#include "UI/Controls/Button.h"
#include "UI/Internal/LayoutAccess.h"
#include "UI/UIManager.h"

#include <chrono>
#include <cmath>
#include <memory>
#include <utility>

namespace GameEngine
{
struct GameViewControllerTestAccess
{
    static GameUIHost& InstallHost(GameViewController& controller)
    {
        controller.m_GameUI = std::make_unique<GameUIHost>(nullptr, nullptr, nullptr);
        return *controller.m_GameUI;
    }

    static void BindServices(GameViewController& controller, Engine::Renderer::RenderServices& services)
    {
        controller.m_RenderServices = &services;
    }

    static void SetUiFrame(GameViewController& controller, const ECS::World& world,
                           uint32_t width = 800, uint32_t height = 400)
    {
        controller.m_GameUiWidth = width;
        controller.m_GameUiHeight = height;
        controller.m_GameUiWorldId = world.GetWorldId();
        controller.m_GameUiWorldGeneration = world.GetLifecycleResetGeneration();
    }
};
} // namespace GameEngine

using namespace GameEngine;

namespace
{
class GameViewControllerInputTests : public testing::Test
{
  protected:
    GameUIHost OtherHost{nullptr, nullptr, nullptr};
    GameViewController Controller{nullptr, {}};
    GameUIHost* Host = nullptr;
    ECS::World* World = nullptr;
    Button* Target = nullptr;
    int Clicks = 0;
    int Presses = 0;
    int Cancels = 0;

    void SetUp() override
    {
        World = EngineCore::GetInstance().EnsurePrimaryWorld();
        ASSERT_NE(World, nullptr);
        World->Clear();
        Host = &GameViewControllerTestAccess::InstallHost(Controller);
        auto root = std::make_unique<UIElement>();
        auto button = std::make_unique<Button>();
        Target = button.get();
        Target->SetOnClick([this](auto&)
                           {
            ++Clicks;
            EXPECT_EQ(GameUI::GetHost(), Host);
            EXPECT_EQ(GameUI::GetUIManager(), Host->GetUIManager()); });
        Target->RegisterEventHandler(kEventMouseDown, [this](auto&)
                                     { ++Presses; });
        Target->RegisterEventHandler(kEventMouseCancel, [this](auto&)
                                     {
            ++Cancels;
            EXPECT_EQ(GameUI::GetHost(), Host);
            EXPECT_EQ(GameUI::GetUIManager(), Host->GetUIManager()); });
        root->AddChild(std::move(button));
        Host->GetUIManager()->SetRoot(std::move(root));
        UILayoutAccess::SetLastLayoutRect(*Host->GetUIManager()->GetRootElement(), 0, 0, 800, 400);
        UILayoutAccess::SetLastLayoutRect(*Target, 200, 100, 100, 80);
        GameViewControllerTestAccess::SetUiFrame(Controller, *World);
    }

    void TearDown() override
    {
        Controller.HandleGameUiPointerMove(false, 0, 0, 0);
        GameUI::SetHost(nullptr);
        World->Clear();
    }

    void Move(float x = .3125f, float y = .35f, int mods = 0)
    {
        Controller.HandleGameUiPointerMove(true, x, y, mods);
    }
    void Press(float x = .3125f, float y = .35f, int mods = 0)
    {
        Move(x, y, mods);
        Controller.HandleGameUiPointerButton(Input::kMouseButton_Left, true, mods);
    }
    void Release(float x = .3125f, float y = .35f, int mods = 0)
    {
        Move(x, y, mods);
        Controller.HandleGameUiPointerButton(Input::kMouseButton_Left, false, mods);
    }
};

TEST_F(GameViewControllerInputTests, HidingTheOverlayCancelsTheGestureAndBlocksInvisibleButtons)
{
    Press();
    Controller.SetGameOverlayVisible(false);
    EXPECT_EQ(Cancels, 1);
    Release();
    Press();
    Release();
    EXPECT_EQ(Presses, 1);
    EXPECT_EQ(Clicks, 0);
    Controller.SetGameOverlayVisible(true);
    Press();
    Release();
    EXPECT_EQ(Clicks, 1);
}

TEST_F(GameViewControllerInputTests, MapsAgainstLastUiExtentWithoutRendering)
{
    Press();
    Release();
    EXPECT_EQ(Clicks, 1);
    // A different recorded UI extent uses different normalized coordinates for
    // the same gameplay button. Neither input sequence invokes a render path.
    GameViewControllerTestAccess::SetUiFrame(Controller, *World, 1600, 800);
    Controller.HandleGameUiPointerMove(true, .15625f, .175f, 0);
    Controller.HandleGameUiPointerButton(Input::kMouseButton_Left, true, 0);
    Controller.HandleGameUiPointerMove(true, .15625f, .175f, 0);
    Controller.HandleGameUiPointerButton(Input::kMouseButton_Left, false, 0);
    EXPECT_EQ(Clicks, 2);
    EXPECT_EQ(Presses, 2);
}

TEST_F(GameViewControllerInputTests, ActivatesReceivingHostBeforeButtonCallbacks)
{
    GameUI::SetHost(&OtherHost);
    Press();
    GameUI::SetHost(&OtherHost);
    Release();
    EXPECT_EQ(Clicks, 1);
    EXPECT_EQ(GameUI::GetHost(), Host);
}

TEST_F(GameViewControllerInputTests, CarriesReleaseModifiersIntoTheReceivingHost)
{
    int modifiers = -1;
    Target->SetOnClick([&](UIEvent& event) { modifiers = event.Mods; });
    Controller.HandleGameUiPointerMove(true, .3125f, .35f, Input::kModControl);
    Controller.HandleGameUiPointerButton(Input::kMouseButton_Left, true, Input::kModControl);
    Controller.HandleGameUiPointerMove(true, .3125f, .35f, Input::kModShift);
    Controller.HandleGameUiPointerButton(Input::kMouseButton_Left, false, Input::kModShift);
    EXPECT_EQ(modifiers, Input::kModShift);
    Press();
    Release();
    EXPECT_EQ(modifiers, 0);
}

TEST_F(GameViewControllerInputTests, UnsetExtentDoesNotDeliverPointerEdges)
{
    for (const auto extent : {std::pair{0u, 400u}, std::pair{800u, 0u}, std::pair{0u, 0u}})
    {
        GameViewControllerTestAccess::SetUiFrame(Controller, *World, extent.first, extent.second);
        Press();
        Release();
    }
    EXPECT_EQ(Presses, 0);
    EXPECT_EQ(Clicks, 0);
    GameViewControllerTestAccess::SetUiFrame(Controller, *World);
    Press();
    Release();
    EXPECT_EQ(Clicks, 1);
}

TEST_F(GameViewControllerInputTests, ForeignWorldUiFrameCancelsWithoutAnOrphanClick)
{
    Press();
    ECS::World foreign(nullptr);
    ASSERT_NE(foreign.GetWorldId(), World->GetWorldId());
    GameViewControllerTestAccess::SetUiFrame(Controller, foreign);
    GameUI::SetHost(&OtherHost);
    Release();
    EXPECT_EQ(Cancels, 1);
    EXPECT_FALSE(Target->HasClass("pressed"));
    EXPECT_EQ(Clicks, 0);
    GameViewControllerTestAccess::SetUiFrame(Controller, *World);
    Press();
    Release();
    EXPECT_EQ(Clicks, 1);
}

TEST_F(GameViewControllerInputTests, WorldResetInvalidatesPreviousUiFrameInput)
{
    Press();
    const auto generation = World->GetLifecycleResetGeneration();
    World->Clear();
    ASSERT_NE(World->GetLifecycleResetGeneration(), generation);
    GameUI::SetHost(&OtherHost);
    Release();
    EXPECT_EQ(Cancels, 1);
    EXPECT_EQ(Clicks, 0);
    EXPECT_FALSE(Target->HasClass("pressed"));
    GameViewControllerTestAccess::SetUiFrame(Controller, *World);
    Press();
    Release();
    EXPECT_EQ(Clicks, 1);
}

TEST_F(GameViewControllerInputTests, ExplicitCancellationUsesReceivingHost)
{
    Press();
    GameUI::SetHost(&OtherHost);
    Controller.HandleGameUiPointerMove(false, 0, 0, 0);
    Controller.HandleGameUiPointerButton(Input::kMouseButton_Left, false, 0);
    EXPECT_EQ(Cancels, 1);
    EXPECT_FALSE(Target->HasClass("pressed"));
    Release();
    EXPECT_EQ(Clicks, 0);
}
TEST_F(GameViewControllerInputTests, PressBeforeValidExtentCannotArmOnLaterHeldMovement)
{
    GameViewControllerTestAccess::SetUiFrame(Controller, *World, 0, 0);
    Press();
    GameViewControllerTestAccess::SetUiFrame(Controller, *World);
    Controller.HandleGameUiPointerMove(true, .3125f, .35f, 0); // held movement, not another physical press
    Release();
    EXPECT_EQ(Presses, 0);
    EXPECT_EQ(Clicks, 0);
    Press();
    Release();
    EXPECT_EQ(Clicks, 1);
}

class GameViewControllerReadbackTests : public testing::Test
{
  protected:
    std::unique_ptr<Rendering::IDevice> Device;
    Engine::Renderer::RenderServices Services;
    ECS::World World;
    GameViewController Controller{nullptr, {}};
    ECS::EntityHandle CameraEntity;
    std::unique_ptr<Rendering::RenderGraph::RGResourcePool> Persistent;
    std::unique_ptr<Rendering::RenderGraph::RGTransientPool> Transient;
    std::unique_ptr<Rendering::RenderGraph::RGUploadRing> Upload;

    void SetUp() override
    {
        Device = CreateVulkanDeviceFast();
        if (!Device)
            GTEST_SKIP() << "No Vulkan device available";
        ASSERT_TRUE(Services.Initialize(Device.get()));
        GameViewControllerTestAccess::InstallHost(Controller);
        GameViewControllerTestAccess::BindServices(Controller, Services);
        AddCamera();
        Persistent = std::make_unique<Rendering::RenderGraph::RGResourcePool>(Device.get());
        Transient = std::make_unique<Rendering::RenderGraph::RGTransientPool>(Device.get());
        Upload = std::make_unique<Rendering::RenderGraph::RGUploadRing>(Device.get(), 2, 262144);
    }

    void TearDown() override
    {
        Controller.DeactivateRenderView();
        GameUI::SetHost(nullptr);
        World.Clear();
        Upload.reset();
        Transient.reset();
        Persistent.reset();
        Services.Shutdown();
        if (Device)
            Device->Shutdown();
    }

    void AddCamera()
    {
        CameraEntity = World.CreateEntity();
        Components::Camera camera;
        camera.FovY = 48.0f;
        camera.ExposureControl = Components::ExposureMode::Auto;
        World.AddComponentImmediate(CameraEntity, camera);
        Components::Transform transform;
        transform.Position = Mathematics::WorldPosition{12.0, 3.0, 0.0};
        World.AddComponentImmediate(CameraEntity, transform);
    }

    void Declare(uint64_t frameIndex)
    {
        Rendering::RenderGraph::RGFrame frame(Device.get(), Persistent.get(), Transient.get(), Upload.get());
        frame.BeginFrame(frameIndex);
        Engine::Renderer::Pipeline::ViewTargetsRG targets;
        ASSERT_TRUE(Controller.DeclareTargetsRG(frame, 160, 90, 1, &World, targets));
        Device->WaitForIdle();
    }

    // The Engine Update half of one app frame, in its order: the registry ages the
    // on-demand requests, then extraction marks every participating view.
    void RunEngineUpdate(uint64_t frameIndex)
    {
        auto& views = Services.Views();
        views.BeginFrame();
        const Rendering::ViewDesc* desc = views.FindViewDesc(Controller.GetViewId());
        if (desc && desc->Participates())
            views.MarkViewExtracted(desc->id, frameIndex);
        views.MarkWorldExtracted(World.GetWorldId(), frameIndex);
    }

    // One app frame up to the declare: the end of App Update, then Engine Update.
    void RunAppFrame(uint64_t frameIndex, bool tabActive)
    {
        Controller.RequestFrameWhenActive(&World, tabActive, 160, 90);
        RunEngineUpdate(frameIndex);
    }
};

// A tab press does nothing; the release a frame or more later activates the tab in App
// Update. The release frame's declare must find this frame's extraction current.
TEST_F(GameViewControllerReadbackTests, AnActivationOneFrameAfterThePressRendersInItsOwnFrame)
{
    RunAppFrame(1, false);
    RunAppFrame(2, false);
    RunAppFrame(3, true);
    Declare(3);
    EXPECT_FALSE(Controller.IsWaitingForExtraction())
        << "the release frame presents an older image instead of its own frame";
}

TEST_F(GameViewControllerReadbackTests, APressAndReleaseInOneFrameRendersInThatFrame)
{
    RunAppFrame(1, true);
    Declare(1);
    EXPECT_FALSE(Controller.IsWaitingForExtraction());
    EXPECT_FALSE(Controller.MissedActivationRequest());
}

TEST_F(GameViewControllerReadbackTests, AHiddenGameViewRequestsNoViewAndNoMetering)
{
    for (uint64_t frameIndex = 1; frameIndex <= 8; ++frameIndex)
        RunAppFrame(frameIndex, false);
    EXPECT_EQ(Controller.GetViewId(), 0u) << "a hidden Game View allocates no view";
    EXPECT_FALSE(Controller.GetDeclaredCamera().has_value());
}

TEST_F(GameViewControllerReadbackTests, AnActiveViewStaysCurrentEveryFrameAfterItsActivation)
{
    for (uint64_t frameIndex = 1; frameIndex <= 4; ++frameIndex)
    {
        RunAppFrame(frameIndex, true);
        Declare(frameIndex);
        EXPECT_FALSE(Controller.IsWaitingForExtraction()) << "frame " << frameIndex;
        ASSERT_TRUE(Controller.GetDeclaredCamera().has_value());
        EXPECT_EQ(Controller.GetDeclaredCamera()->FrameIndex, frameIndex);
    }
}

// The safety net: an activation after extraction (no request this frame) waits one frame,
// says so, and renders the next frame from its own declare's request.
TEST_F(GameViewControllerReadbackTests, AnActivationAfterExtractionWaitsOneFrameAndReportsIt)
{
    RunAppFrame(1, false);
    Declare(1);
    EXPECT_TRUE(Controller.IsWaitingForExtraction());
    EXPECT_TRUE(Controller.MissedActivationRequest());
    RunAppFrame(2, true);
    Declare(2);
    EXPECT_FALSE(Controller.IsWaitingForExtraction());
    EXPECT_FALSE(Controller.MissedActivationRequest());
}

// A requested view whose world was not extracted waits, but no activation path was missed.
TEST_F(GameViewControllerReadbackTests, AWorldWithoutExtractionWaitsWithoutAMissedRequest)
{
    Controller.RequestFrameWhenActive(&World, true, 160, 90);
    Services.Views().BeginFrame();
    Declare(1);
    EXPECT_TRUE(Controller.IsWaitingForExtraction());
    EXPECT_FALSE(Controller.MissedActivationRequest());
}

// A system creates the camera after the request: the wait is covered, so the panel shows the
// Game View's own clear and never another view's image.
TEST_F(GameViewControllerReadbackTests, ACameraCreatedAfterTheRequestWaitsOnTheGameViewsOwnClear)
{
    World.DestroyEntityImmediate(CameraEntity);
    RunAppFrame(1, true);
    AddCamera();
    Declare(1);
    EXPECT_TRUE(Controller.IsWaitingForExtraction());
    EXPECT_FALSE(Controller.MissedActivationRequest());
    EXPECT_TRUE(Controller.GetNoCameraPhysicalRG().IsValid())
        << "a covered wait declares no clear, so the panel binds another view's image";
}

TEST_F(GameViewControllerReadbackTests, DeclaredCameraTracksDeclaresAndSurvivesAnExtractionWait)
{
    EXPECT_FALSE(Controller.GetDeclaredCamera().has_value());
    Controller.RequestFrameWhenActive(&World, true, 160, 90);
    EXPECT_FALSE(Controller.GetDeclaredCamera().has_value()) << "a request is not a declared frame";
    const auto view = Controller.GetViewId();
    Services.Views().MarkWorldExtracted(World.GetWorldId(), 7);
    Services.Views().MarkViewExtracted(view, 7);
    const auto before = std::chrono::steady_clock::now();
    Declare(7);
    Editor::GameCameraFrame first;
    ASSERT_TRUE(Controller.GetCameraFrame(first));
    EXPECT_GE(first.DeclarationStart, before);
    EXPECT_LE(first.DeclarationStart, std::chrono::steady_clock::now());
    ASSERT_TRUE(Controller.GetDeclaredCamera().has_value());
    EXPECT_EQ(Controller.GetDeclaredCamera()->FrameIndex, 7u);
    EXPECT_FLOAT_EQ(Controller.GetDeclaredCamera()->Data.cameraPos[0], 12.0f);
    EXPECT_FLOAT_EQ(Controller.GetDeclaredCamera()->Data.cameraPos[1], 3.0f);
    EXPECT_EQ(Controller.GetDeclaredCamera()->Width, 160u);
    EXPECT_EQ(Controller.GetDeclaredCamera()->Height, 90u);
    EXPECT_EQ(Controller.GetDeclaredCamera()->ExposureMode, Components::ExposureMode::Auto);

    // An extraction wait keeps the last declared camera; there is no presented copy.
    World.GetComponentForWrite<Components::Transform>(CameraEntity)->Position.X = 17.0;
    Services.Views().MarkWorldExtracted(World.GetWorldId(), 8);
    Declare(8);
    EXPECT_TRUE(Controller.IsWaitingForExtraction());
    Editor::GameCameraFrame next;
    ASSERT_TRUE(Controller.GetCameraFrame(next));
    EXPECT_TRUE(next.WaitingForExtraction);
    EXPECT_EQ(next.DeclarationStart, first.DeclarationStart);
    ASSERT_TRUE(Controller.GetDeclaredCamera().has_value());
    EXPECT_EQ(Controller.GetDeclaredCamera()->FrameIndex, 7u);
    EXPECT_FLOAT_EQ(Controller.GetDeclaredCamera()->Data.cameraPos[0], 12.0f);
    Services.Views().MarkViewExtracted(view, 8);
    const auto resumed = std::chrono::steady_clock::now();
    Declare(9);
    ASSERT_TRUE(Controller.GetCameraFrame(next));
    EXPECT_FALSE(next.WaitingForExtraction);
    EXPECT_GE(next.DeclarationStart, resumed);
    EXPECT_EQ(next.FrameIndex, 9u);
    EXPECT_FALSE(Controller.IsWaitingForExtraction());
    ASSERT_TRUE(Controller.GetDeclaredCamera().has_value());
    EXPECT_EQ(Controller.GetDeclaredCamera()->FrameIndex, 9u);
    EXPECT_FLOAT_EQ(Controller.GetDeclaredCamera()->Data.cameraPos[0], 17.0f);

    Controller.DeactivateRenderView();
    EXPECT_FALSE(Controller.GetDeclaredCamera().has_value());
}

TEST_F(GameViewControllerReadbackTests, LiveLensEditUndoAndRedoReachTheSameViewsProjection)
{
    World.AddComponentImmediate(CameraEntity, Components::SceneEntityTag{"lens"});
    World.GetComponentForWrite<Components::Camera>(CameraEntity)->FovY = 60;
    Editor::GameCameraFrame frame;
    const auto CheckProjection = [&](uint64_t index, float degrees, bool markerInside) {
        RunAppFrame(index, true);
        Declare(index);
        ASSERT_TRUE(Controller.GetCameraFrame(frame));
        EXPECT_FALSE(frame.WaitingForExtraction);
        EXPECT_EQ(frame.Entity, CameraEntity);
        EXPECT_EQ(frame.FrameIndex, index);
        EXPECT_NEAR(frame.VerticalDegrees, degrees, 0.1f);
        // A ray 34 degrees above the camera axis crosses the top of the
        // frustum between these two angles. Test the actual projection scale.
        const auto scale = Controller.GetDeclaredCamera()->Data.proj[1][1];
        EXPECT_EQ(std::tan(Mathematics::ToRadians(34.0f)) * scale <= 1.0f, markerInside);
    };
    CheckProjection(1, 60, false);
    const auto view = frame.ViewId;
    Editor::UndoRedoService undo;
    Editor::GameCameraLens lens;
    ASSERT_TRUE(lens.Begin(frame, "lens", 60, "drag", undo, nullptr, {}));
    ASSERT_TRUE(lens.Preview(75));
    ASSERT_TRUE(lens.Preview(75));
    ASSERT_TRUE(lens.Commit());
    ASSERT_EQ(undo.GetUndoCount(), 1u);
    CheckProjection(2, 75, true);
    EXPECT_EQ(frame.ViewId, view);
    undo.Undo();
    CheckProjection(3, 60, false);
    EXPECT_EQ(frame.ViewId, view);
    undo.Redo();
    CheckProjection(4, 75, true);
    EXPECT_EQ(frame.ViewId, view);
}

TEST_F(GameViewControllerReadbackTests, MeteringFollowsAutoCameraAndReleasesOnlyItsOwnView)
{
    Controller.RequestFrameWhenActive(&World, true, 160, 90);
    const auto view = Controller.GetViewId();
    auto* readback = Services.GetFeature<Engine::Renderer::ExposureReadbackFeature>();
    ASSERT_NE(readback, nullptr);
    EXPECT_TRUE(readback->IsReadbackEnabled(view));
    const Rendering::ViewId otherView = view + 100;
    readback->SetReadbackEnabled(otherView, true);
    float scale = 123.0f;
    EXPECT_FALSE(readback->TryResolveAdaptedExposure(view, scale));
    EXPECT_FLOAT_EQ(scale, 123.0f) << "no invented metered exposure before a completed GPU sample";

    World.GetComponentForWrite<Components::Camera>(CameraEntity)->ExposureControl = Components::ExposureMode::Fixed;
    Controller.RequestFrameWhenActive(&World, true, 160, 90);
    EXPECT_FALSE(readback->IsReadbackEnabled(view));
    World.GetComponentForWrite<Components::Camera>(CameraEntity)->ExposureControl = Components::ExposureMode::Auto;
    Controller.RequestFrameWhenActive(&World, true, 160, 90);
    EXPECT_TRUE(readback->IsReadbackEnabled(view));
    Controller.RequestFrameWhenActive(nullptr, true, 160, 90);
    EXPECT_FALSE(readback->IsReadbackEnabled(view));
    Controller.RequestFrameWhenActive(&World, true, 160, 90);
    EXPECT_TRUE(readback->IsReadbackEnabled(view));
    Controller.DeactivateRenderView();
    EXPECT_FALSE(readback->IsReadbackEnabled(view));
    EXPECT_TRUE(readback->IsReadbackEnabled(otherView));
    readback->SetReadbackEnabled(otherView, false);
}

} // namespace
