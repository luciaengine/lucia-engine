#include "ECS/ModuleRegistration.h"
#include "Editor/Registries/AssetOpenerRegistry.h"
#include "Editor/Registries/EditorMenuRegistry.h"
#include "Editor/Registries/EditorModuleActivation.h"
#include "Editor/Registries/EditorPanelRegistry.h"
#include "Editor/Registries/EditorPluginRegistry.h"
#include "Editor/Settings/EditorSettingsRegistry.h"
#include "Editor/Vcs/EditorVcsProviderRegistry.h"
#include "InspectorRegistry.h"
#include "UI/UIElement.h"
#include "VCSIntegration/IVCSIntegration.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <memory>
#include <string>
#include <vector>

namespace ed = GameEngine::Editor;
namespace ecs = GameEngine::ECS;

namespace
{

struct StampScope
{
    StampScope(std::string_view moduleId, std::uint64_t generation)
    {
        ecs::SetActiveRegistrationModule(moduleId, generation);
    }
    ~StampScope() { ecs::ClearActiveRegistrationModule(); }
};

struct ResolverScope
{
    explicit ResolverScope(ed::EditorModuleAvailabilityResolver resolver)
    {
        ed::SetEditorModuleAvailabilityResolver(std::move(resolver));
    }
    ~ResolverScope() { ed::SetEditorModuleAvailabilityResolver({}); }
};

class ActivationTestPlugin final : public ed::IEditorPlugin
{
  public:
    ActivationTestPlugin() { m_Descriptor = {"test.activation.plugin", "Activation Test", "1.0.0", true}; }
    const GameEngine::Plugins::PluginDescriptor& GetDescriptor() const override { return m_Descriptor; }
    void OnEditorAttach(const ed::EditorHostServices&) override { ++AttachCount; }
    void OnEditorShutdown() override { ++ShutdownCount; }

    int AttachCount = 0;
    int ShutdownCount = 0;

  private:
    GameEngine::Plugins::PluginDescriptor m_Descriptor;
};

class ActivationTestVcs final : public GameEngine::IVCSIntegration
{
  public:
    bool Initialize(const std::filesystem::path&, const std::filesystem::path&) override { return true; }
    void Shutdown() override { ++ShutdownCount; }
    bool IsAvailable() const override { return true; }
    bool IsRepository() const override { return true; }
    GameEngine::VCSFileStatus GetFileStatus(const std::filesystem::path&) override
    {
        return GameEngine::VCSFileStatus::Clean;
    }
    bool Add(const std::filesystem::path&) override { return false; }
    bool Remove(const std::filesystem::path&) override { return false; }
    bool Move(const std::filesystem::path&, const std::filesystem::path&) override { return false; }
    bool Commit(const std::string&) override { return false; }
    bool Update() override { return false; }
    bool Revert(const std::filesystem::path&) override { return false; }
    bool IsIgnored(const std::filesystem::path&) override { return false; }
    void RefreshStatus(const std::filesystem::path&) override {}
    std::filesystem::path GetRepositoryRoot() const override { return {}; }
    std::string GetCurrentBranch() const override { return {}; }
    std::vector<GameEngine::VCSLogEntry> GetLog(const std::filesystem::path&, int) override { return {}; }
    std::filesystem::path GetExecutable() const override { return {}; }
    void SetStatusChangedCallback(StatusChangedCallback) override {}

    int ShutdownCount = 0;
};

TEST(EditorModuleActivation, HidesAndRestoresRegistriesWithoutUnload)
{
    constexpr std::string_view kModule = "LiveToggleTestPack";
    constexpr ecs::ComponentTypeId kInspectorType = 0xE771;
    static ActivationTestVcs vcs;
    static GameEngine::ScopedSubscription menuSub;
    static bool active = true;

    {
        StampScope stamp(kModule, 1);

        ed::EditorPanelDescriptor panel;
        panel.PanelId = "LiveTogglePanel";
        panel.Factory = [] { return std::unique_ptr<GameEngine::UIElement>(); };
        ed::EditorPanelRegistry::Get().RegisterPanel(std::move(panel));
        ed::EditorPanelRegistry::Get().RegisterEditorStyleSheet({"livetoggle", "Editor/UI/Live.css"});
        ed::EditorPanelRegistry::Get().RegisterOverlay(
            {"LiveToggleOverlay", [] { return std::unique_ptr<GameEngine::UIElement>(); }});

        menuSub = ed::EditorMenuRegistry::Get().RegisterMenuItem({"Tools/Live Toggle Item", 0, [] {}});
        ed::EditorMenuRegistry::Get().RegisterDirectoryMenuItem(
            {"Live Toggle Dir", 0, {}, [](const std::filesystem::path&) { return ed::EditorDirectoryItemOutcome::NoFile(); }});
        ed::EditorMenuRegistry::Get().RegisterAssetFileMenuItem(
            {"Live Toggle File", 0, {}, [](const std::filesystem::path&) { return true; },
             [](const std::filesystem::path&) {}});

        ed::SettingsCategoryDescriptor cat;
        cat.CategoryId = "live.toggle.settings";
        cat.Title = "Live Toggle";
        ed::EditorSettingsRegistry::Get().RegisterCategory(std::move(cat));

        ed::EditorVcsProviderDescriptor vcsDesc;
        vcsDesc.TypeId = "live-toggle-vcs";
        vcsDesc.DisplayName = "Live Toggle VCS";
        vcsDesc.Detect = [](const std::filesystem::path&) { return true; };
        vcsDesc.Integration = []() -> GameEngine::IVCSIntegration& { return vcs; };
        vcsDesc.Initialize = [](const std::filesystem::path&, std::function<void()>) { return true; };
        ed::EditorVcsProviderRegistry::Get().RegisterProvider(std::move(vcsDesc));

        ed::AssetOpenerRegistry::Get().Register(
            {"live.toggle.opener", [](std::string_view ext) { return ext == ".ltg"; },
             [](const std::filesystem::path&) { return true; }});

        GameEngine::InspectorRegistry::Get().RegisterComponentInspectorByTypeId(
            kInspectorType, [](const GameEngine::InspectorContext&) {});
    }

    ResolverScope resolver([&](std::string_view moduleId) {
        return moduleId == kModule ? active : true;
    });

    std::vector<std::string> deliveredPanels;
    std::vector<std::string> deliveredOverlays;
    std::vector<std::string> deliveredSheets;
    ed::EditorPanelRegistry::Consumers consumers;
    consumers.Panel = [&](const ed::EditorPanelDescriptor& d) { deliveredPanels.push_back(d.PanelId); };
    consumers.Overlay = [&](const ed::EditorOverlayDescriptor& d) { deliveredOverlays.push_back(d.OverlayId); };
    consumers.StyleSheet = [&](const ed::EditorStyleSheetContribution& c) { deliveredSheets.push_back(c.StyleAssetPath); };
    ed::EditorPanelRegistry::Get().SetConsumers(std::move(consumers));
    deliveredPanels.clear();
    deliveredOverlays.clear();
    deliveredSheets.clear();

    // Deactivate: every registry hides the module's entries immediately.
    active = false;
    ed::EditorPanelDescriptor outPanel;
    EXPECT_FALSE(ed::EditorPanelRegistry::Get().TryGetPanel("LiveTogglePanel", outPanel));
    EXPECT_EQ(ed::EditorPanelRegistry::Get().PanelIdsForModule(kModule), (std::vector<std::string>{"LiveTogglePanel"}));
    EXPECT_EQ(ed::EditorPanelRegistry::Get().OverlayIdsForModule(kModule), (std::vector<std::string>{"LiveToggleOverlay"}));

    const auto menusOff = ed::EditorMenuRegistry::Get().Snapshot();
    EXPECT_TRUE(std::none_of(menusOff.begin(), menusOff.end(),
                             [](const auto& item) { return item.Path == "Tools/Live Toggle Item"; }));
    const auto dirOff = ed::EditorMenuRegistry::Get().DirectoryMenuSnapshot();
    EXPECT_TRUE(std::none_of(dirOff.begin(), dirOff.end(),
                             [](const auto& item) { return item.Path == "Live Toggle Dir"; }));
    const auto fileOff = ed::EditorMenuRegistry::Get().AssetFileMenuSnapshot("foo.txt");
    EXPECT_TRUE(std::none_of(fileOff.begin(), fileOff.end(),
                             [](const auto& item) { return item.Path == "Live Toggle File"; }));

    ed::SettingsCategoryDescriptor outCat;
    EXPECT_FALSE(ed::EditorSettingsRegistry::Get().TryGet("live.toggle.settings", outCat));
    ed::EditorVcsProviderDescriptor outVcs;
    EXPECT_FALSE(ed::EditorVcsProviderRegistry::Get().TryGet("live-toggle-vcs", outVcs));
    EXPECT_FALSE(ed::AssetOpenerRegistry::Get().HasOpener("live.toggle.opener"));
    EXPECT_EQ(GameEngine::InspectorRegistry::Get().TryGetComponentInspector(kInspectorType), nullptr);

    // ShutdownModuleIntegrations still shuts down the deactivated provider.
    const int prevShutdown = vcs.ShutdownCount;
    ed::EditorVcsProviderRegistry::Get().ShutdownModuleIntegrations(kModule);
    EXPECT_EQ(vcs.ShutdownCount, prevShutdown + 1);

    // Reactivate: entries reappear and RequeueModuleRegistrations re-delivers them.
    active = true;
    EXPECT_TRUE(ed::EditorPanelRegistry::Get().TryGetPanel("LiveTogglePanel", outPanel));
    const auto menusOn = ed::EditorMenuRegistry::Get().Snapshot();
    EXPECT_TRUE(std::any_of(menusOn.begin(), menusOn.end(),
                            [](const auto& item) { return item.Path == "Tools/Live Toggle Item"; }));
    EXPECT_TRUE(ed::EditorSettingsRegistry::Get().TryGet("live.toggle.settings", outCat));
    EXPECT_TRUE(ed::EditorVcsProviderRegistry::Get().TryGet("live-toggle-vcs", outVcs));
    EXPECT_TRUE(ed::AssetOpenerRegistry::Get().HasOpener("live.toggle.opener"));
    EXPECT_NE(GameEngine::InspectorRegistry::Get().TryGetComponentInspector(kInspectorType), nullptr);

    ed::EditorPanelRegistry::Get().RequeueModuleRegistrations(kModule);
    ed::EditorPanelRegistry::Get().DeliverPendingRegistrations();
    EXPECT_EQ(deliveredPanels, (std::vector<std::string>{"LiveTogglePanel"}));
    EXPECT_EQ(deliveredOverlays, (std::vector<std::string>{"LiveToggleOverlay"}));
    EXPECT_EQ(deliveredSheets, (std::vector<std::string>{"Editor/UI/Live.css"}));

    ed::EditorPanelRegistry::Get().SetConsumers({});
    menuSub.Reset();
}

TEST(EditorModuleActivation, DeactivateModulePluginsShutsDownAttachedPlugin)
{
    constexpr std::string_view kModule = "LivePluginTestPack";
    static ActivationTestPlugin plugin;
    {
        StampScope stamp(kModule, 1);
        ed::EditorPluginRegistry::Get().RegisterPlugin(plugin);
    }

    ed::EditorHostServices host;
    host.IsModuleAvailable = [](std::string_view) { return true; };
    ed::EditorPluginRegistry::Get().AttachHost(host);
    ed::EditorPluginRegistry::Get().Update();
    ASSERT_EQ(plugin.AttachCount, 1);
    ASSERT_EQ(plugin.ShutdownCount, 0);

    ed::EditorPluginRegistry::Get().DeactivateModulePlugins(kModule);
    EXPECT_EQ(plugin.ShutdownCount, 1);
    ed::EditorPluginRegistry::Get().Shutdown();
}

} // namespace
