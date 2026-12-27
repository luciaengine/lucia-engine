#pragma once

#include "UI/Controls/DockPanel.h"

#include "Platform/WebView.h"
#include "Rendering/Core/Device.h"
#include "UI/UIManagerRef.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace JobSystem
{
class JobChannel;
class TaskHandle;
}

namespace GameEngine
{
struct AssetLoadHandle;
class UIElement;
class SaveSceneChangesModal;
class SaveSceneAsModal;
class Button;
class TextField;
class Label;
namespace Platform
{
class Window;
}

// Web panel: loads any URL or YouTube in platform web views (WKWebView/WebView2/WebKitGTK),
// one view per tab.
class WebPanel : public DockPanel
{
  public:
    std::string_view DeclaredTabIconClass() const override
    {
        return m_CustomTabIconClass.empty() ? std::string_view{"dock-web-icon"} : std::string_view{m_CustomTabIconClass};
    }

    /// Engine documentation; also the panel's first-run start page (afterwards the
    /// last user-entered URL is restored from editor preferences).
    static constexpr const char* kHelpDocsURL = "https://luciaengine.com/docs/";
    /// Blueprint Bin technique catalog, opened in a default tab alongside the start page.
    static constexpr const char* kBlueprintBinURL = "https://blueprintbin.com/";

    struct InitialTabSpec
    {
        std::string Url;
        std::string Title;
    };

    static std::string TabTitleForURL(std::string_view url);
    static std::vector<InitialTabSpec> InitialTabsForStartURL(std::string_view primaryURL,
                                                              std::string_view fixedStartURL);
    static std::string ExtractOrigin(std::string_view url);
    static std::vector<std::string> ExtractFaviconURLsFromHtml(std::string_view html, std::string_view pageURL);
    static bool DecodeFaviconRgba(std::span<const uint8_t> bytes, std::string_view sourceName,
                                  uint32_t& outWidth, uint32_t& outHeight, std::vector<uint8_t>& outRgba);

    explicit WebPanel(std::string title = "Web", std::string startURL = {},
                      std::filesystem::path bundledApp = {});
    ~WebPanel() override;

    void OnPostLayout() override;

    static bool TryStartNativeAssetDrag(const std::filesystem::path& path);

    /// The host window the platform web views are children of. Setting it runs
    /// the setup that needs it, because the two arrive in either order: the
    /// panel binds (and tries to set up) when it is first shown, while
    /// ShowOrActivateWebPanel shows the panel and only then hands it the window.
    void SetWindow(Platform::Window* window);
    bool IsHostedBy(const Platform::Window* window) const { return m_ParentWindow == window; }

    /// Show a URL without disturbing a page the user is browsing: activates an
    /// existing tab already on that URL, reuses a blank tab, or opens a new tab.
    /// Defers until the platform web views exist (created on first layout).
    void Navigate(const std::string& url);

    // When the panel is not the active dock tab, move the web views off-screen instead of
    // hiding them, so pages stay alive and audio keeps playing in the background.
    void SetWebViewOffScreen(bool offScreen, bool editorOverlayOpen);
    bool OverlapsEditorForeground() const;

    /// The installed app owns the current pointer drag.
    bool HasBundledAppDragFramePriority();

    void RunBundledDocumentCommand(const std::string& request, std::function<void(std::string)> done);
    bool HasBundledAppCloseConfirmation();
    void ConfirmBundledAppClose(std::function<void(bool)> done);

    /// Configures allowed save extensions (lowercase with leading dot) and modal ID prefix for a bundled app.
    /// Leaving allowedExtensions empty preserves the default ".fig" restriction.
    void SetBundledSaveOptions(std::vector<std::string> allowedExtensions, std::string modalIdPrefix);
    void SetTabIconClassOverride(std::string iconClass);

  protected:
    std::string CurrentPageURL() const;

  private:
    friend struct WebPanelTestAccess;

    struct Favicon
    {
        uint32_t Width = 0;
        uint32_t Height = 0;
        std::vector<uint8_t> Rgba;
    };

    struct WebTab
    {
        std::unique_ptr<Platform::IWebView> view;
        std::string url;   // URL this tab last loaded; empty while blank
        std::string title; // short label shown in the tab bar
        std::string faviconOrigin;
        std::string faviconResourceName;
        Rendering::TextureHandle faviconTexture;
    };

    void BindFromAssetsDeferred();
    void LoadBindAttachLayoutAndStyle();
    void MarkBindFailed(std::string_view reason);
    void RefreshElementPointers();
    void OnURLChanged(const std::string& url);
    void OnLoadButtonClicked();
    void LoadURL(const std::string& url);
    void LoadYouTubeVideo(const std::string& embedURL);
    std::string ConvertToEmbedURL(const std::string& url);
    std::string ConvertEmbedToWatchURL(const std::string& embedURL);
    int ConvertTimestampToSeconds(const std::string& timestamp);
    void UpdateWebViewSize();
    void OnReloadClicked();
    void UpdateNavigationControls();
    void SetupWebView();

    WebTab* ActiveTab();
    Platform::IWebView* ActiveView();
    bool CreateTabWebView(WebTab& tab);
    void OnWebViewUnavailable(const std::string& message);
    void OpenBlankTab();
    void ActivateTab(size_t index);
    void CloseTab(size_t index);
    void RebuildTabBar();
    void MoveViewOffScreen(Platform::IWebView& view);
    void ShowBundledSavePrompt(const std::string& name, Platform::DocumentCloseReply reply);
    void FinishBundledSavePrompt(Platform::DocumentCloseChoice choice);
    void ShowBundledSaveAs(const std::string& name, Platform::DocumentSaveReply reply);
    void FinishBundledSaveAs(std::filesystem::path path);
    void UpdateEditorOverlayBackdrop(bool open);
    void WithBundledDialogBackdrop(std::function<void(WebPanel&)> show);
    void BindWebViewBackdrop(const Platform::WebViewSnapshot& snapshot);
    void ClearWebViewBackdrop();
    void RequestFaviconForTab(size_t tabIndex, const std::string& url);
    static Favicon FetchFavicon(const std::string& pageURL, const std::string& origin, const std::atomic<bool>& cancel);
    void BindMatchingFavicons(const std::string& origin, const Favicon& icon);
    JobSystem::TaskHandle SubmitFaviconFetch(const std::string& origin,
                                             std::function<Favicon(const std::atomic<bool>&)> fetch);
    void BindTabFavicon(size_t tabIndex, const std::string& origin,
                        uint32_t width, uint32_t height, const std::vector<uint8_t>& rgba);
    void ClearTabFavicon(WebTab& tab);

  private:
    // Deferred layout bind. m_BindPending covers the whole attempt — the queued action
    // AND the async asset loads it starts — so a bind in flight is not re-armed by every
    // layout pass. Every path that can end the attempt releases it: applied, failed,
    // "panel detached, try again", and the deferred action being dropped outright
    // (PostAction returning false, which is why OnPostLayout checks it).
    bool m_BindApplied = false;
    bool m_BindPending = false;
    bool m_BindFailed = false;
    bool m_WasVisible = true;

    // Stored so in-flight callbacks are cancelled if the panel is destroyed.
    std::unique_ptr<AssetLoadHandle> m_LayoutLoadHandle;
    std::unique_ptr<AssetLoadHandle> m_PanelStyleLoadHandle;

    UIElement* m_Container = nullptr;
    TextField* m_URLField = nullptr;
    Button* m_BackButton = nullptr;
    Button* m_ForwardButton = nullptr;
    Button* m_ReloadButton = nullptr;
    UIElement* m_TabBar = nullptr;
    UIElement* m_WebViewContainer = nullptr;
    Label* m_ErrorLabel = nullptr;

    std::vector<WebTab> m_Tabs;
    size_t m_ActiveTab = 0;
    std::shared_ptr<JobSystem::JobChannel> m_FaviconChannel;
    std::shared_ptr<std::atomic<bool>> m_FaviconCancel = std::make_shared<std::atomic<bool>>(false);
    Platform::Window* m_ParentWindow = nullptr;
    const std::string m_StartURL;
    const std::filesystem::path m_BundledApp;
    std::vector<std::string> m_AllowedSaveExtensions;
    std::string m_SaveModalIdPrefix = "openpencil";
    std::string m_CustomTabIconClass;
    std::string m_PendingURL;
    UIElement::WeakRef<SaveSceneChangesModal> m_BundledSaveModal;
    Platform::DocumentCloseReply m_BundledSaveReply;
    UIElement::WeakRef<SaveSceneAsModal> m_BundledSaveAsModal;
    Platform::DocumentSaveReply m_BundledSaveAsReply;
    Rendering::TextureHandle m_WebViewBackdrop;
    std::string m_WebViewBackdropName;
    Platform::IWebView* m_OverlaySnapshotView = nullptr;
    uint64_t m_OverlaySnapshotRequest = 0;
    bool m_OverlayBackdropActive = false;
    // The active view's navigation state the controls last showed; empty until they first show one.
    std::optional<Platform::WebViewNavigation> m_ShownNavigation;
    // The page changes the state without a layout pass (a link, a load finishing), so the controls
    // also refresh on the manager's periodic tick.
    UIManagerRef m_RefreshManager;
    uint64_t m_RefreshToken = 0;
    // Why the web view cannot be created, stating the fix; empty while it can.
    std::string m_WebViewUnavailableMessage;
};

} // namespace GameEngine
