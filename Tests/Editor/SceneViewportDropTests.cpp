// The asset drop of a Scene View pane, through the debug drop that perform_drop runs: the pane under the pointer
// takes the drop, aims along its own controller's ray and becomes the active pane; an online drag's pill is at the
// pointer in its host's pixels; a bind clears the preview through the old services; the panel is no drop target.

#include <gtest/gtest.h>

#include "../TestTempDir.h"
#include "Assets/AssetManager.h"
#include "Assets/DownloadPillOverlay.h"
#include "Components/Transform.h"
#include "DebugServer/PerformDropRequest.h"
#include "ECS/World.h"
#include "Editor/DragDropPayloads.h"
#include "EditorContext.h"
#include "Engine/Rendering/RenderServices.h"
#include "SceneView/SceneViewController.h"
#include "SceneView/SceneViewPanel.h"
#include "SceneView/SceneViewport/SceneViewport.h"
#include "SceneView/SceneViewport/SceneViewportBinding.h"
#include "SceneView/SceneViewport/SceneViewportDropRegistry.h"
#include "SceneView/SceneViewport/SceneViewportDropServices.h"
#include "SceneView/SceneViewport/SceneViewportHost.h"
#include "UI/Interaction/DragDrop/DragDropManager.h"
#include "UI/Interaction/DropTarget.h"
#include "UI/Interaction/Payload.h"
#include "UI/StyleProperties.h"
#include "UI/UIElement.h"
#include "UI/UIManager.h"
#include "UIRgTestHarness.h"

#include "SceneViewportDropLeafStubs.h"

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <memory>
#include <new>
#include <type_traits>
#include <vector>

namespace
{
using GameEngine::DownloadPillOverlay;
using GameEngine::SceneViewController;
using GameEngine::SceneViewport;
using GameEngine::SceneViewportBinding;
using GameEngine::SceneViewportDropServices;
using GameEngine::UIElement;
using GameEngine::UIEvent;
using GameEngine::UIManager;
namespace TestStubs = GameEngine::Editor::TestStubs;

constexpr float kWindowWidth = 400.0f;
constexpr float kPaneHeight = 200.0f;

/// Two panes in a 400x400 window: "UpperPane" over "LowerPane", each 400x200.
struct TwoPanes
{
    SceneViewport* Upper = nullptr;
    SceneViewport* Lower = nullptr;
};

std::unique_ptr<SceneViewport> MakePane(const char* id)
{
    auto pane = std::make_unique<SceneViewport>();
    pane->SetId(id);
    pane->Style()
        .Set(GameEngine::Style::Width, GameEngine::StyleLength::Px(kWindowWidth))
        .Set(GameEngine::Style::Height, GameEngine::StyleLength::Px(kPaneHeight));
    return pane;
}

TwoPanes MountTwoPanes(UIManager& ui)
{
    ui.SetLayoutSizeOverride(static_cast<int>(kWindowWidth), static_cast<int>(2.0f * kPaneHeight));
    auto root = std::make_unique<UIElement>();
    root->Style()
        .Set(GameEngine::Style::Width, GameEngine::StyleLength::Px(kWindowWidth))
        .Set(GameEngine::Style::Height, GameEngine::StyleLength::Px(2.0f * kPaneHeight));
    TwoPanes panes;
    auto upper = MakePane("UpperPane");
    auto lower = MakePane("LowerPane");
    panes.Upper = upper.get();
    panes.Lower = lower.get();
    root->AddChild(std::move(upper));
    root->AddChild(std::move(lower));
    ui.SetRoot(std::move(root));
    ui.Update(0.0f, /*interactive=*/false);
    return panes;
}

/// A binding with drop services and no controller: the drop resolves its target and refuses for want of a world.
SceneViewportBinding DropBinding(const SceneViewportDropServices& services)
{
    SceneViewportBinding binding;
    binding.Drop = &services;
    return binding;
}

std::filesystem::path WriteFile(const std::filesystem::path& path)
{
    std::filesystem::create_directories(path.parent_path());
    std::ofstream(path) << "probe";
    return path;
}

/// Records the panes it is asked to make active; the other host actions are not part of these tests.
class ActivationHost final : public GameEngine::SceneViewportHost
{
public:
    void ActivateViewport(SceneViewport& pane) override { Activated.push_back(&pane); }
    void HoverViewport(SceneViewport&, bool) override {}
    bool IsPanHoldDown() const override { return false; }
    void MarkPanHoldDragged() override {}
    bool HandleViewportKey(SceneViewport&, UIEvent&, bool) override { return false; }
    bool ShowViewportContextMenu(const GameEngine::Mathematics::Vector2&) override { return false; }
    void ExitMeasureTool(SceneViewController&) override {}
    bool IsSplitView() const override { return true; }
    const UIElement* GetHostLabel() const override { return nullptr; }
    void NotifyRotationGizmoOrbit(SceneViewport&) override {}
    void NotifyRotationGizmoAxisSnap(SceneViewport&, int) override {}

    std::vector<SceneViewport*> Activated;
};

/// Zeroed storage read as an object of `T` that the code under test only passes on: the material drop binds the
/// asset manager by reference and reads nothing through it, and the stub pill overlay records its address only.
template <typename T>
T* UnreadObject(std::size_t index = 0)
{
    alignas(T) static std::byte s_Storage[2][sizeof(T)] = {};
    return reinterpret_cast<T*>(s_Storage[index]);
}

/// Each of the two panes bound to a controller on a world of its own, with one host and one set of drop services.
struct BoundPanes
{
    GameEngine::ECS::World UpperWorld;
    GameEngine::ECS::World LowerWorld;
    SceneViewController UpperController{nullptr, UpperWorld};
    SceneViewController LowerController{nullptr, LowerWorld};
    GameEngine::EditorContext Context;
    SceneViewportDropServices Services;
    ActivationHost Host;

    void Bind(const TwoPanes& panes)
    {
        Context.Assets = UnreadObject<GameEngine::AssetManager>();
        Context.RenderServices = UnreadObject<GameEngine::Engine::Renderer::RenderServices>();
        Services.Context = &Context;
        panes.Upper->Bind(BindingFor(UpperController));
        panes.Lower->Bind(BindingFor(LowerController));
    }

    SceneViewportBinding BindingFor(SceneViewController& controller)
    {
        SceneViewportBinding binding;
        binding.Controller = &controller;
        binding.Host = &Host;
        binding.Drop = &Services;
        return binding;
    }
};

/// Drop services whose pill overlay reads as a poisoned address once they are destroyed.
struct PoisonedOnDestroyServices : SceneViewportDropServices
{
    ~PoisonedOnDestroyServices()
    {
        *const_cast<DownloadPillOverlay* volatile*>(&Pills) = UnreadObject<DownloadPillOverlay>(1);
    }
};

bool WasHidden(const DownloadPillOverlay* overlay)
{
    const auto& hidden = TestStubs::HiddenPillOverlays();
    return std::find(hidden.begin(), hidden.end(), overlay) != hidden.end();
}

TEST(SceneViewportDropTests, ADropGoesToThePaneUnderThePointerForEitherPane)
{
    GameEngine::Rendering::IDevice* device = SharedHeadlessDevice();
    if (!device)
        GTEST_SKIP() << "no Vulkan device";
    UIManager ui(device);
    const TwoPanes panes = MountTwoPanes(ui);
    const SceneViewportDropServices services;
    panes.Upper->Bind(DropBinding(services));
    panes.Lower->Bind(DropBinding(services));
    const GameEngine::TestUtils::ScopedTempDir dir(GameEngine::TestUtils::MakeUniqueTempDirectory("ge_pane_drop"));
    const std::filesystem::path assets = dir.Path() / "project" / "Assets";
    const std::filesystem::path model = WriteFile(assets / "Duck.glb");

    const auto onLower =
        GameEngine::Editor::PerformAssetFileDrop(ui, {model}, {assets}, kWindowWidth * 0.5f, kPaneHeight * 1.5f);
    EXPECT_TRUE(onLower.Refusal.empty()) << onLower.Refusal;
    EXPECT_EQ(onLower.TargetElement, "LowerPane") << onLower.Reason;

    const auto onUpper =
        GameEngine::Editor::PerformAssetFileDrop(ui, {model}, {assets}, kWindowWidth * 0.5f, kPaneHeight * 0.5f);
    EXPECT_TRUE(onUpper.Refusal.empty()) << onUpper.Refusal;
    EXPECT_EQ(onUpper.TargetElement, "UpperPane") << onUpper.Reason;
}

TEST(SceneViewportDropTests, APaneWithoutDropServicesIsNoDropTarget)
{
    GameEngine::Rendering::IDevice* device = SharedHeadlessDevice();
    if (!device)
        GTEST_SKIP() << "no Vulkan device";
    UIManager ui(device);
    const TwoPanes panes = MountTwoPanes(ui);
    const SceneViewportDropServices services;
    panes.Upper->Bind(DropBinding(services));
    const GameEngine::TestUtils::ScopedTempDir dir(GameEngine::TestUtils::MakeUniqueTempDirectory("ge_pane_drop"));
    const std::filesystem::path assets = dir.Path() / "project" / "Assets";
    const std::filesystem::path model = WriteFile(assets / "Duck.glb");

    const auto onLower =
        GameEngine::Editor::PerformAssetFileDrop(ui, {model}, {assets}, kWindowWidth * 0.5f, kPaneHeight * 1.5f);
    EXPECT_TRUE(onLower.TargetElement.empty()) << "the pane without drop services took the drag";
    EXPECT_FALSE(onLower.Accepted);
}

TEST(SceneViewportDropTests, ADropAimsAlongTheRayOfThePaneUnderThePointer)
{
    GameEngine::Rendering::IDevice* device = SharedHeadlessDevice();
    if (!device)
        GTEST_SKIP() << "no Vulkan device";
    UIManager ui(device);
    const TwoPanes panes = MountTwoPanes(ui);
    BoundPanes bound;
    bound.Bind(panes);
    const GameEngine::TestUtils::ScopedTempDir dir(GameEngine::TestUtils::MakeUniqueTempDirectory("ge_pane_drop"));
    const std::filesystem::path assets = dir.Path() / "project" / "Assets";
    const std::filesystem::path material = WriteFile(assets / "Brick.material");
    TestStubs::PointerRayCalls().clear();

    const auto outcome =
        GameEngine::Editor::PerformAssetFileDrop(ui, {material}, {assets}, kWindowWidth * 0.5f, kPaneHeight * 1.5f);

    EXPECT_TRUE(outcome.Accepted) << outcome.Reason;
    const auto& calls = TestStubs::PointerRayCalls();
    ASSERT_FALSE(calls.empty()) << "the drop cast no ray";
    for (const TestStubs::PointerRayCall& call : calls)
    {
        EXPECT_EQ(call.Controller, &bound.LowerController) << "a ray of another pane's controller";
        EXPECT_FLOAT_EQ(call.X, kWindowWidth * 0.5f);
        EXPECT_FLOAT_EQ(call.Y, kPaneHeight * 0.5f) << "the pointer is not in the pane's pixels";
        EXPECT_FLOAT_EQ(call.Width, kWindowWidth);
        EXPECT_FLOAT_EQ(call.Height, kPaneHeight);
    }
    for (SceneViewport* pane : {panes.Upper, panes.Lower})
        pane->Bind(SceneViewportBinding{});
}

// A prefab dropped on a mesh that is still being prepared for picking is not refused: the drop waits for the mesh
// along its ray and shows no notice.
TEST(SceneViewportDropTests, ADropOnAMeshStillBeingPreparedWaitsForIt)
{
    GameEngine::Rendering::IDevice* device = SharedHeadlessDevice();
    if (!device)
        GTEST_SKIP() << "no Vulkan device";
    UIManager ui(device);
    const TwoPanes panes = MountTwoPanes(ui);
    BoundPanes bound;
    bound.Bind(panes);
    const GameEngine::TestUtils::ScopedTempDir dir(GameEngine::TestUtils::MakeUniqueTempDirectory("ge_pane_drop"));
    const std::filesystem::path assets = dir.Path() / "project" / "Assets";
    const std::filesystem::path prefab = WriteFile(assets / "Hut.prefab");
    TestStubs::ReadyWaits().clear();
    TestStubs::SceneViewNotices().clear();
    TestStubs::DropPointIsOnPendingMesh() = true;

    const auto outcome =
        GameEngine::Editor::PerformAssetFileDrop(ui, {prefab}, {assets}, kWindowWidth * 0.5f, kPaneHeight * 1.5f);

    EXPECT_TRUE(outcome.Accepted) << outcome.Reason;
    EXPECT_TRUE(TestStubs::SceneViewNotices().empty()) << "the drop was refused with a notice";
    const auto& waits = TestStubs::ReadyWaits();
    const bool readyWhilePending = !waits.empty() && waits.front().IsReady();
    TestStubs::DropPointIsOnPendingMesh() = false;
    ASSERT_EQ(waits.size(), 1u) << "the drop did not wait for the mesh";
    EXPECT_EQ(waits.front().Label, "Hut.prefab");
    EXPECT_FALSE(readyWhilePending) << "ready while the mesh is still being prepared";
    EXPECT_TRUE(waits.front().IsReady());

    TestStubs::ReadyWaits().clear();
    for (SceneViewport* pane : {panes.Upper, panes.Lower})
        pane->Bind(SceneViewportBinding{});
}

TEST(SceneViewportDropTests, ADropMakesItsPaneTheActivePane)
{
    GameEngine::Rendering::IDevice* device = SharedHeadlessDevice();
    if (!device)
        GTEST_SKIP() << "no Vulkan device";
    UIManager ui(device);
    const TwoPanes panes = MountTwoPanes(ui);
    BoundPanes bound;
    bound.Bind(panes);
    const GameEngine::TestUtils::ScopedTempDir dir(GameEngine::TestUtils::MakeUniqueTempDirectory("ge_pane_drop"));
    const std::filesystem::path assets = dir.Path() / "project" / "Assets";
    const std::filesystem::path material = WriteFile(assets / "Brick.material");

    GameEngine::Editor::PerformAssetFileDrop(ui, {material}, {assets}, kWindowWidth * 0.5f, kPaneHeight * 1.5f);

    EXPECT_EQ(bound.Host.Activated, (std::vector<SceneViewport*>{panes.Lower}));
    for (SceneViewport* pane : {panes.Upper, panes.Lower})
        pane->Bind(SceneViewportBinding{});
}

TEST(SceneViewportDropTests, ARebindClearsTheDragPreviewThroughTheServicesItWasMadeWith)
{
    SceneViewport pane;
    SceneViewportDropServices first;
    first.Pills = UnreadObject<DownloadPillOverlay>(0);
    SceneViewportDropServices second;
    pane.Bind(DropBinding(first));
    TestStubs::HiddenPillOverlays().clear();

    pane.Bind(DropBinding(second));

    EXPECT_TRUE(WasHidden(first.Pills)) << "the rebind left the preview of the first services";
    pane.Bind(SceneViewportBinding{});
}

TEST(SceneViewportDropTests, AnOnlineDragPillIsAtThePointerInTheHostPixelsOverAPaneThatIsNotActive)
{
    GameEngine::Rendering::IDevice* device = SharedHeadlessDevice();
    if (!device)
        GTEST_SKIP() << "no Vulkan device";
    UIManager ui(device);
    const TwoPanes panes = MountTwoPanes(ui);
    BoundPanes bound;
    bound.Services.Pills = UnreadObject<DownloadPillOverlay>(0);
    // The host's pill host holds both panes; the pointer is over the lower pane, which is not the active one.
    bound.Services.PillHost = UIElement::MakeWeakRef(ui.GetRootElement());
    bound.Bind(panes);
    GameEngine::Editor::OnlineAssetDragPayload online;
    online.slug = "rock";
    online.type = "models";
    TestStubs::DragPillCalls().clear();

    GameEngine::UI::Interaction::DragDropManager& dragDrop = *ui.GetDragDropManager();
    dragDrop.BeginDrag(GameEngine::UI::Interaction::DragPayload::Create(online));
    dragDrop.UpdateHover(panes.Lower, kWindowWidth * 0.25f, kPaneHeight * 1.75f, /*mods=*/0);
    dragDrop.CancelDrag();

    const auto& calls = TestStubs::DragPillCalls();
    ASSERT_FALSE(calls.empty()) << "the online drag showed no pill";
    EXPECT_FLOAT_EQ(calls.back().X, kWindowWidth * 0.25f);
    EXPECT_FLOAT_EQ(calls.back().Y, kPaneHeight * 1.75f) << "the point is not in the pixels of the pill's host";
    EXPECT_TRUE(bound.Host.Activated.empty()) << "a drag made a pane active before a drop";
    for (SceneViewport* pane : {panes.Upper, panes.Lower})
        pane->Bind(SceneViewportBinding{});
}

TEST(SceneViewportDropTests, APaneUnboundFromItsServicesDoesNotReadThemWhenDestroyed)
{
    auto pane = std::make_unique<SceneViewport>();
    // The storage outlives the services, so the poison written by their destructor stays in place.
    alignas(PoisonedOnDestroyServices) std::byte storage[sizeof(PoisonedOnDestroyServices)];
    auto* services = new (storage) PoisonedOnDestroyServices();
    pane->Bind(DropBinding(*services));
    // The host's teardown: it unbinds its panes before it destroys their services.
    pane->Bind(SceneViewportBinding{});
    services->~PoisonedOnDestroyServices();
    TestStubs::HiddenPillOverlays().clear();

    pane.reset();

    EXPECT_FALSE(WasHidden(UnreadObject<DownloadPillOverlay>(1))) << "the pane read services that were destroyed";
}

TEST(SceneViewportDropTests, TheSceneViewPanelIsNoDropTarget)
{
    EXPECT_FALSE((std::is_base_of_v<GameEngine::UI::Interaction::IDropTarget, GameEngine::SceneViewPanel>))
        << "the panel is a second drop path around its panes";
    EXPECT_TRUE((std::is_base_of_v<GameEngine::UI::Interaction::IDropTarget, SceneViewport>));
}

TEST(SceneViewportDropTests, CustomRegisteredPayloadIsAcceptedAndDroppedThroughRegistry)
{
    struct TestDropPayload
    {
        std::string Name;
    };

    static int s_CanDropCalls = 0;
    static int s_PerformDropCalls = 0;
    static std::string s_LastName;
    s_CanDropCalls = 0;
    s_PerformDropCalls = 0;
    s_LastName.clear();

    const auto typeId = GameEngine::UI::Interaction::GetPayloadTypeId<TestDropPayload>();
    GameEngine::Editor::SceneViewportDropAcceptor acceptor{};
    acceptor.CanDrop = [](const GameEngine::Editor::SceneViewportCustomDrop& drop) -> GameEngine::UI::Interaction::DropFeedback {
        ++s_CanDropCalls;
        const auto* p = drop.Request.payload.TryGet<TestDropPayload>();
        if (!p || p->Name.empty())
            return {false, "Empty test payload"};
        return {true, {}};
    };
    acceptor.PerformDrop = [](const GameEngine::Editor::SceneViewportCustomDrop& drop) -> std::vector<GameEngine::ECS::EntityHandle> {
        ++s_PerformDropCalls;
        if (const auto* p = drop.Request.payload.TryGet<TestDropPayload>())
            s_LastName = p->Name;
        return {};
    };
    GameEngine::Editor::SceneViewportDropRegistry::Get().Register(typeId, acceptor);

    SceneViewport pane;
    EXPECT_FALSE(pane.AcceptsPayload(typeId));

    BoundPanes bound;
    bound.Context.Assets = UnreadObject<GameEngine::AssetManager>();
    bound.Context.RenderServices = UnreadObject<GameEngine::Engine::Renderer::RenderServices>();
    bound.Services.Context = &bound.Context;
    pane.Bind(bound.BindingFor(bound.UpperController));
    EXPECT_TRUE(pane.AcceptsPayload(typeId));

    GameEngine::UI::Interaction::DropRequest req{};
    req.payload = GameEngine::UI::Interaction::DragPayload::Create(TestDropPayload{"Oak"});
    EXPECT_TRUE(pane.CanDrop(req).Allowed);
    EXPECT_EQ(s_CanDropCalls, 1);

    GameEngine::Editor::SceneViewportCustomDrop customDrop{req, pane.GetWorld(), nullptr, {}, &pane.GetBinding()};
    GameEngine::Editor::SceneViewportDropRegistry::Get().PerformDrop(customDrop);
    EXPECT_EQ(s_PerformDropCalls, 1);
    EXPECT_EQ(s_LastName, "Oak");

    GameEngine::Editor::SceneViewportDropRegistry::Get().Unregister(typeId);
    EXPECT_FALSE(pane.AcceptsPayload(typeId));
    pane.Bind(SceneViewportBinding{});
}

TEST(SceneViewportDropTests, CustomRegisteredPayloadOnPendingMeshDropsImmediatelyAndSnapsWhenReady)
{
    struct PendingDropPayload
    {
        std::string Name;
    };

    static int s_SpawnCalls = 0;
    s_SpawnCalls = 0;

    const auto typeId = GameEngine::UI::Interaction::GetPayloadTypeId<PendingDropPayload>();
    GameEngine::Editor::SceneViewportDropAcceptor acceptor{};
    acceptor.CanDrop = [](const GameEngine::Editor::SceneViewportCustomDrop& drop)
        -> GameEngine::UI::Interaction::DropFeedback
    {
        return {drop.World != nullptr, {}};
    };
    acceptor.PerformDrop = [](const GameEngine::Editor::SceneViewportCustomDrop& drop)
        -> std::vector<GameEngine::ECS::EntityHandle>
    {
        ++s_SpawnCalls;
        if (!drop.World)
            return {};
        const GameEngine::ECS::EntityHandle e = drop.World->CreateEntity();
        GameEngine::Components::Transform xf{};
        xf.Position = drop.DropPosition;
        drop.World->AddComponent<GameEngine::Components::Transform>(e, xf);
        return {e};
    };
    GameEngine::Editor::SceneViewportDropRegistry::Get().Register(typeId, acceptor);

    GameEngine::Rendering::IDevice* device = SharedHeadlessDevice();
    if (!device)
    {
        GameEngine::Editor::SceneViewportDropRegistry::Get().Unregister(typeId);
        GTEST_SKIP() << "no Vulkan device";
    }
    UIManager ui(device);
    const TwoPanes panes = MountTwoPanes(ui);
    BoundPanes bound;
    bound.Bind(panes);

    TestStubs::ReadyWaits().clear();
    TestStubs::SceneViewNotices().clear();
    TestStubs::DropPointIsOnPendingMesh() = true;

    auto* dd = ui.GetDragDropManager();
    ASSERT_NE(dd, nullptr);
    GameEngine::UI::Interaction::DragPayload payload =
        GameEngine::UI::Interaction::DragPayload::Create(PendingDropPayload{"English Oak"});
    payload.DisplayLabel = "English Oak";
    dd->BeginDrag(std::move(payload), {});
    dd->UpdateHover(panes.Upper, kWindowWidth * 0.5f, kPaneHeight * 0.5f, 0);
    dd->CommitDrop(0);

    EXPECT_TRUE(TestStubs::SceneViewNotices().empty()) << "drop was refused with a notice";
    EXPECT_EQ(s_SpawnCalls, 1) << "drop should place immediately instead of refusing";
    const auto& waits = TestStubs::ReadyWaits();
    ASSERT_EQ(waits.size(), 1u) << "drop did not queue exact-surface snap once picking finishes";
    EXPECT_EQ(waits.front().Label, "English Oak");
    EXPECT_FALSE(waits.front().IsReady()) << "should stay waiting while mesh is pending";
    TestStubs::DropPointIsOnPendingMesh() = false;
    EXPECT_TRUE(waits.front().IsReady()) << "should become ready once mesh finishes preparing";

    TestStubs::ReadyWaits().clear();
    GameEngine::Editor::SceneViewportDropRegistry::Get().Unregister(typeId);
    for (SceneViewport* pane : {panes.Upper, panes.Lower})
        pane->Bind(SceneViewportBinding{});
}

} // namespace
