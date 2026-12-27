#include "Panels/WebPanel.h"

#include "UI/ControlLayoutLoader.h"
#include "Panels/SaveSceneChangesModal.h"
#include "Panels/SaveSceneAsModal.h"

#include "Assets/AssetManager.h"
#include "Assets/AssetRegistry.h"
#include "Editor/Settings/SettingsStore.h"
#include "AssetCore/AssetTypes.h"
#include "Core/Engine.h"
#include "Engine/Rendering/RenderServices.h"
#include "Assets/TextureCook.h"
#include "Engine/Rendering/TextureMipUpload.h"
#include "Engine/Rendering/TextureService.h"
#include "Image/Decode.h"
#include "JobSystem/JobChannel.h"
#include "Platform/HttpClient.h"
#include "UI/UiPostHandle.h"
#include "UI/ForegroundOverlayBounds.h"
#include "UI/Layout/ElementOverrideHelpers.h"
#include "UI/Assets/UILayoutAsset.h"
#include "UI/Assets/UIStyleAsset.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/TextField.h"
#include "UI/UIManager.h"
#include "UI/UIEvents.h"
#include "Core/WindowInputRouter.h"
#include "Editor/EditorPaths.h"
#include "Platform/WebView.h"
#include "Input/KeyCodes.h"
#include "Logger/Logger.h"
#include "Types/FlatMap.h"
#include "Types/PathUtils.h"
#include "Types/StringUtils.h"
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstring>
#include <regex>
#include <string>
#include <string_view>
#include <utility>
#include <sstream>
#include <filesystem>

#include <nlohmann/json.hpp>

namespace
{
constexpr int kWebViewOffScreenX = -10000;
constexpr int kWebViewOffScreenY = -10000;
constexpr const char* kLastURLPrefKey = "ui.webpanel.lastUrl";
// The base URL of the page LoadYouTubeVideo writes, which the view reports as its URL while it shows
// that page.
constexpr const char* kYouTubeWrapperBaseURL = "https://www.youtube.com";
GameEngine::WebPanel* s_NativeDragPanel = nullptr;

bool IsNativeDragAssetSupported(const std::filesystem::path& path)
{
    if (path.empty())
        return false;

    std::error_code ec;
    if (!std::filesystem::exists(path, ec) || std::filesystem::is_directory(path, ec))
        return false;

    const std::string ext = GameEngine::LowerCaseExtension(path);

    return ext == ".png" || ext == ".jpg" || ext == ".jpeg" ||
           ext == ".webp" || ext == ".gif" || ext == ".bmp";
}
}

namespace GameEngine
{

// Same as AssetsBrowserController / BookmarksPanel / SettingsPanel: asset grid drag state
// (defined in BookmarksPanel.cpp).
struct DragState
{
    bool active = false;
    std::filesystem::path assetPath;
    std::string scenePath;
    std::string entityId;
};
extern DragState g_DragState;

WebPanel::WebPanel(std::string title, std::string startURL, std::filesystem::path bundledApp)
    : DockPanel(title), m_StartURL(std::move(startURL)), m_BundledApp(std::move(bundledApp))
{
    AddClass("web-panel");
    if (!m_BundledApp.empty())
        AddClass("web-panel-bundled-app");
    else if (m_StartURL.empty())
        s_NativeDragPanel = this;
}

WebPanel::~WebPanel()
{
    // The pending asset callbacks capture this panel; withdraw them before it goes
    // away (destroying an AssetLoadHandle does not).
    if (m_LayoutLoadHandle)
        m_LayoutLoadHandle->Cancel();
    if (m_PanelStyleLoadHandle)
        m_PanelStyleLoadHandle->Cancel();
    if (UIManager* manager = m_RefreshManager.Get(); manager && m_RefreshToken != 0)
        manager->UnregisterPeriodicRefresh(m_RefreshToken);

    if (s_NativeDragPanel == this)
        s_NativeDragPanel = nullptr;
    if (m_FaviconCancel)
        m_FaviconCancel->store(true, std::memory_order_release);
    ClearWebViewBackdrop();

    if (auto* modal = m_BundledSaveModal.Get())
    {
        modal->Hide();
        modal->SetOnSave({});
        modal->SetOnDontSave({});
        modal->SetOnCancel({});
    }
    if (auto reply = std::exchange(m_BundledSaveReply, {}))
        reply(Platform::DocumentCloseChoice::Cancel);
    if (auto* modal = m_BundledSaveAsModal.Get())
    {
        modal->Hide();
        modal->SetOnSave({});
        modal->SetOnCancel({});
    }
    if (auto reply = std::exchange(m_BundledSaveAsReply, {}))
        reply({});

    for (auto& tab : m_Tabs)
    {
        ClearTabFavicon(tab);
        if (tab.view)
        {
            tab.view->Destroy();
            tab.view.reset();
        }
    }
}

bool WebPanel::TryStartNativeAssetDrag(const std::filesystem::path& path)
{
    WebPanel* panel = s_NativeDragPanel;
    if (!panel || !panel->m_WebViewContainer)
        return false;
    Platform::IWebView* view = panel->ActiveView();
    if (!view || !view->IsVisible() || !IsNativeDragAssetSupported(path))
        return false;

    return view->BeginFileDrag(path);
}

WebPanel::WebTab* WebPanel::ActiveTab()
{
    if (m_ActiveTab >= m_Tabs.size())
        return nullptr;
    return &m_Tabs[m_ActiveTab];
}

Platform::IWebView* WebPanel::ActiveView()
{
    WebTab* tab = ActiveTab();
    return tab ? tab->view.get() : nullptr;
}

void WebPanel::MoveViewOffScreen(Platform::IWebView& view)
{
    view.SetPosition(kWebViewOffScreenX, kWebViewOffScreenY);
    view.SetVisible(true);
}

void WebPanel::OnPostLayout()
{
    float width = GetLayoutWidth();
    float height = GetLayoutHeight();
    bool isVisible = (width > 0.0f && height > 0.0f);

    if (Platform::IWebView* view = ActiveView())
    {
        if (m_WasVisible && !isVisible)
        {
            MoveViewOffScreen(*view);
        }
        else if (!m_WasVisible && isVisible)
        {
            if (WebTab* tab = ActiveTab(); tab && !tab->url.empty())
            {
                view->SetVisible(true);
            }
            if (m_WebViewContainer && m_BindApplied)
            {
                UpdateWebViewSize();
            }
        }
        else if (isVisible && m_WebViewContainer && m_BindApplied)
        {
            UpdateWebViewSize();
        }
    }
    if (m_BindApplied)
        UpdateNavigationControls();

    m_WasVisible = isVisible;

    if (m_BindApplied || m_BindPending || m_BindFailed)
        return;
    if (!GetOwnerManager())
        return;

    m_BindPending = true;
    // A dropped action never runs, so it would never release the latch: release it here
    // instead and let the next laid-out frame try again.
    if (!this->PostAction([this]()
                          { this->BindFromAssetsDeferred(); }))
        m_BindPending = false;
}

void WebPanel::BindFromAssetsDeferred()
{
    UIManager* ui = GetOwnerManager();
    if (!ui)
    {
        // Detached between scheduling and draining: transient, so release the
        // latch and let the next laid-out frame schedule a fresh attempt.
        m_BindPending = false;
        return;
    }

    // m_BindPending stays set: LoadBindAttachLayoutAndStyle hands it to the async
    // load, whose completion is what resolves it — and is also where the element
    // pointers and the web view get set up, since the UXML children exist only then.
    LoadBindAttachLayoutAndStyle();
}

void WebPanel::MarkBindFailed(std::string_view reason)
{
    m_BindPending = false;
    m_BindFailed = true;
    Logger::Log::Error(
        "WebPanel: layout bind failed ({}). The panel stays unbound; "
        "check that UI/panels/WebPanel.uxml is staged under the editor asset mount.",
        reason);
}

void WebPanel::LoadBindAttachLayoutAndStyle()
{
    // Loads are asynchronous: a blocking future.get() here would stall the UI thread,
    // and on the failure path it would do so once per layout pass.
    auto& am = EngineCore::GetInstance().GetAssetManager();
    const std::filesystem::path layoutAssetPath = std::filesystem::path("UI") / "panels" / "WebPanel.uxml";
    const std::filesystem::path styleAssetPath = std::filesystem::path("UI") / "panels" / "WebPanel.css";

    const GUID layoutGuid = am.ResolveAssetGuid(layoutAssetPath, GameEngine::kAssetSourceAliasEditor);
    const GUID styleGuid = am.ResolveAssetGuid(styleAssetPath, GameEngine::kAssetSourceAliasEditor);

    // The stylesheet is independent of the layout: a panel that fails to bind its
    // .uxml still wants its own styles on the root. The handle guard is redundant under
    // the once-latch and kept only so this reads identically to the other two panels.
    if (!styleGuid.IsNull() && !m_PanelStyleLoadHandle)
    {
        m_PanelStyleLoadHandle = std::make_unique<AssetLoadHandle>(
            am.LoadAsset(styleGuid,
                         [this, post = GetPostHandle(), styleGuid](Result<SharedPtr<Asset>, AssetError> r)
                         {
                             if (!r.IsOk() || !r.Value() || r.Value()->GetType() != AssetType::UIStyle)
                                 return;
                             post.Post([this, styleGuid]()
                                              {
                                                  UIManager* ui = GetOwnerManager();
                                                  if (!ui)
                                                      return;
                                                  auto& am2 = EngineCore::GetInstance().GetAssetManager();
                                                  auto a = am2.GetAsset(styleGuid);
                                                  if (a && a->GetType() == AssetType::UIStyle)
                                                  {
                                                      (void)ui->AttachStyleToSubtreeFromAsset(
                                                          this, *static_cast<UIStyleAsset*>(a.get()));
                                                  }
                                              });
                         },
                         AssetLoadPriority::High));
    }

    if (layoutGuid.IsNull())
    {
        MarkBindFailed("the layout guid did not resolve from the editor asset source");
        return;
    }

    // Reached once per panel: OnPostLayout holds m_BindPending for the whole attempt,
    // so there is no second entry to guard against and every exit below resolves it.
    m_LayoutLoadHandle = std::make_unique<AssetLoadHandle>(
        am.LoadAsset(layoutGuid,
                     [this, post = GetPostHandle(), layoutGuid](Result<SharedPtr<Asset>, AssetError> r)
                     {
                         // The load completes on a worker; every latch mutation below
                         // runs on the UI thread through PostAction.
                         const bool loaded = r.IsOk() && r.Value() &&
                                             r.Value()->GetType() == AssetType::UILayout;
                         post.Post([this, layoutGuid, loaded]()
                                          {
                                              if (!loaded)
                                                  return MarkBindFailed("the layout asset did not load");
                                              UIManager* ui = GetOwnerManager();
                                              if (!ui || m_BindApplied)
                                              {
                                                  m_BindPending = false;
                                                  return;
                                              }
                                              auto& am2 = EngineCore::GetInstance().GetAssetManager();
                                              auto a = am2.GetAsset(layoutGuid);
                                              if (!a || a->GetType() != AssetType::UILayout)
                                                  return MarkBindFailed("the loaded layout asset is not a UILayout");
                                              const bool ok = ui->BindLayoutToSubtreeChildrenFromAsset(
                                                  this, *static_cast<UILayoutAsset*>(a.get()));
                                              if (!ok)
                                                  return MarkBindFailed("binding the layout into the panel subtree was rejected");

                                              m_BindApplied = true;
                                              m_BindPending = false;
                                              // Success-only by construction, and that is not a
                                              // narrowing: both used to run on every deferred pass, but
                                              // RefreshElementPointers resolves ids the UXML has not yet
                                              // created and SetupWebView early-returns without
                                              // m_WebViewContainer. They did nothing until the bind
                                              // succeeded, which is exactly here.
                                              RefreshElementPointers();
                                              SetupWebView();
                                              m_RefreshManager = UIManagerRef(ui);
                                              m_RefreshToken = ui->RegisterPeriodicRefresh(
                                                  [this]() { UpdateNavigationControls(); });
                                          });
                     },
                     AssetLoadPriority::High));
}

void WebPanel::RefreshElementPointers()
{
    m_Container = FindById("WebContainer"_sid);
    m_URLField = dynamic_cast<TextField*>(FindById("WebURLField"_sid));
    m_BackButton = dynamic_cast<Button*>(FindById("WebBackButton"_sid));
    m_ForwardButton = dynamic_cast<Button*>(FindById("WebForwardButton"_sid));
    m_ReloadButton = dynamic_cast<Button*>(FindById("WebReloadButton"_sid));
    m_TabBar = FindById("WebTabBar"_sid);
    m_WebViewContainer = FindById("WebViewContainer"_sid);
    m_ErrorLabel = dynamic_cast<Label*>(FindById("WebErrorLabel"_sid));

    if (m_StartURL.empty() && m_BundledApp.empty() && m_WebViewContainer && !m_WebViewContainer->HasClass("web-asset-drop-initialized"))
    {
        m_WebViewContainer->AddClass("web-asset-drop-initialized");

        // Handle asset drag from the Assets panel (g_DragState) and load images directly
        // into the embedded web view when dropped over the WebViewContainer area.
        m_WebViewContainer->RegisterEventHandler(kEventMouseUp, [this](UIEvent& e)
        {
            if (e.Button != 0)
                return;

            if (!g_DragState.active || g_DragState.assetPath.empty())
                return;

            std::filesystem::path droppedPath = g_DragState.assetPath;

            // Clear drag state so other panels don't try to consume it again.
            g_DragState.active = false;
            g_DragState.assetPath.clear();
            g_DragState.scenePath.clear();
            g_DragState.entityId.clear();

            if (!std::filesystem::exists(droppedPath))
                return;

            const std::string ext = LowerCaseExtension(droppedPath);

            // Only handle common image formats for now.
            if (ext != ".png" && ext != ".jpg" && ext != ".jpeg" &&
                ext != ".webp" && ext != ".gif" && ext != ".bmp")
            {
                return;
            }

            Platform::IWebView* view = ActiveView();
            if (!view)
                return;

            std::string full = droppedPath.lexically_normal().string();

            // Build a basic file:// URL. Browsers generally handle spaces and native
            // separators here; we just normalize slashes for consistency.
            for (char& ch : full)
            {
                if (ch == '\\')
                    ch = '/';
            }

            std::string fileUrl = "file://";
            if (!full.empty() && full[0] != '/')
            {
                // Ensure absolute-style path for POSIX-style URLs when needed.
                fileUrl += '/';
            }
            fileUrl += full;

            if (view->LoadURL(fileUrl))
            {
                if (m_ErrorLabel)
                    m_ErrorLabel->SetText("");
                Logger::Log::Info("WebPanel: Loaded dropped image in web view: {}", fileUrl);
                e.Stop();
            }
        });
    }

    if (m_URLField)
    {
        m_URLField->SetOnValueChanged([this](const std::string& value) {
            OnURLChanged(value);
        });

        m_URLField->RegisterEventHandler(kEventKeyDown, [this](UIEvent& e) {
            if (e.Key == Input::kKeyCode_Enter || e.Key == Input::kKeyCode_NumPadEnter)
            {
                OnLoadButtonClicked();
                e.Stop();
            }
        });
    }

    if (m_BackButton)
    {
        m_BackButton->SetTooltip("Back");
        m_BackButton->RegisterEventHandler(kEventButtonClick, [this](UIEvent&) {
            if (Platform::IWebView* view = ActiveView())
                view->GoBack();
        });
    }

    if (m_ForwardButton)
    {
        m_ForwardButton->SetTooltip("Forward");
        m_ForwardButton->RegisterEventHandler(kEventButtonClick, [this](UIEvent&) {
            if (Platform::IWebView* view = ActiveView())
                view->GoForward();
        });
    }

    if (m_ReloadButton)
    {
        m_ReloadButton->SetTooltip("Reload");
        m_ReloadButton->RegisterEventHandler(kEventButtonClick, [this](UIEvent&) { OnReloadClicked(); });
    }

    if (auto* newTabButton = dynamic_cast<Button*>(FindById("WebNewTabButton"_sid)))
    {
        newTabButton->SetTooltip("New tab");
        newTabButton->RegisterEventHandler(kEventButtonClick, [this](UIEvent&) { OpenBlankTab(); });
    }

    if (m_ErrorLabel)
    {
        m_ErrorLabel->SetText("");
    }
}

void WebPanel::OnURLChanged(const std::string& /*url*/)
{
    if (m_ErrorLabel)
    {
        m_ErrorLabel->SetText("");
    }
}

namespace
{
std::string NormalizeGenericURL(std::string url)
{
    auto trim = [](std::string& s) {
        while (!s.empty() && (s.front() == ' ' || s.front() == '\t'))
            s.erase(s.begin());
        while (!s.empty() && (s.back() == ' ' || s.back() == '\t'))
            s.pop_back();
    };
    trim(url);
    if (url.empty())
        return "";
    if (url.find("http://") == 0 || url.find("https://") == 0)
        return url;
    return "https://" + url;
}

std::string HostLower(std::string_view url)
{
    std::string_view host = url;
    if (const size_t scheme = host.find("://"); scheme != std::string_view::npos)
        host.remove_prefix(scheme + 3);
    if (const size_t end = host.find_first_of("/?#"); end != std::string_view::npos)
        host = host.substr(0, end);
    if (const size_t port = host.find(':'); port != std::string_view::npos)
        host = host.substr(0, port);
    std::string lower = ToLowerAscii(host);
    if (lower.rfind("www.", 0) == 0)
        lower.erase(0, 4);
    return lower;
}

bool IsBlueprintBinURL(std::string_view url)
{
    return HostLower(url) == "blueprintbin.com";
}

bool IsLuciaDocsHost(std::string_view url)
{
    return HostLower(url) == "luciaengine.com";
}

std::atomic<uint64_t> g_FaviconTextureSeq{1};

uint16_t ReadU16LE(const uint8_t* p)
{
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}

uint32_t ReadU32LE(const uint8_t* p)
{
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
}

int32_t ReadI32LE(const uint8_t* p)
{
    return static_cast<int32_t>(ReadU32LE(p));
}

bool DecodeIcoDibFrame(std::span<const uint8_t> frame, uint32_t& outWidth, uint32_t& outHeight,
                       std::vector<uint8_t>& outRgba)
{
    if (frame.size() < 40)
        return false;
    const uint32_t headerSize = ReadU32LE(frame.data());
    if (headerSize < 40 || headerSize > frame.size())
        return false;
    const int32_t rawWidth = ReadI32LE(frame.data() + 4);
    const int32_t rawHeight = ReadI32LE(frame.data() + 8);
    const uint16_t planes = ReadU16LE(frame.data() + 12);
    const uint16_t bitCount = ReadU16LE(frame.data() + 14);
    const uint32_t compression = ReadU32LE(frame.data() + 16);
    if (rawWidth <= 0 || rawWidth > 512 || rawHeight == 0 || planes != 1 || bitCount != 32 || compression != 0)
        return false;

    const bool topDown = rawHeight < 0;
    const uint32_t absH = static_cast<uint32_t>(std::abs(static_cast<int64_t>(rawHeight)));
    const uint32_t width = static_cast<uint32_t>(rawWidth);
    const size_t pixelBytes = static_cast<size_t>(width) * static_cast<size_t>(absH) * 4u;
    const size_t available = frame.size() - headerSize;
    uint32_t height = absH;
    if (absH >= 2u && (absH % 2u) == 0u)
    {
        const uint32_t halfH = absH / 2u;
        if (available < pixelBytes || halfH == width)
            height = halfH;
    }
    if (height == 0 || height > 512)
        return false;
    const size_t needed = static_cast<size_t>(width) * static_cast<size_t>(height) * 4u;
    if (needed > available)
        return false;

    outWidth = width;
    outHeight = height;
    outRgba.resize(needed);
    const uint8_t* src = frame.data() + headerSize;
    for (uint32_t y = 0; y < height; ++y)
    {
        const uint32_t srcRow = topDown ? y : (height - 1u - y);
        const uint8_t* rowIn = src + static_cast<size_t>(srcRow) * width * 4u;
        uint8_t* rowOut = outRgba.data() + static_cast<size_t>(y) * width * 4u;
        for (uint32_t x = 0; x < width; ++x)
        {
            rowOut[x * 4u + 0u] = rowIn[x * 4u + 2u];
            rowOut[x * 4u + 1u] = rowIn[x * 4u + 1u];
            rowOut[x * 4u + 2u] = rowIn[x * 4u + 0u];
            rowOut[x * 4u + 3u] = rowIn[x * 4u + 3u];
        }
    }
    return true;
}

bool HasSvgExtension(std::string_view url)
{
    const size_t cut = url.find_first_of("?#");
    const std::string_view path = (cut == std::string_view::npos) ? url : url.substr(0, cut);
    return ToLowerAscii(path).ends_with(".svg");
}

std::string ResolveRelativeURL(std::string_view href, std::string_view pageURL, std::string_view origin)
{
    if (href.empty())
        return {};
    std::string trimmed(href);
    while (!trimmed.empty() && std::isspace(static_cast<unsigned char>(trimmed.front())))
        trimmed.erase(trimmed.begin());
    while (!trimmed.empty() && std::isspace(static_cast<unsigned char>(trimmed.back())))
        trimmed.pop_back();
    if (trimmed.empty())
        return {};
    const std::string lower = ToLowerAscii(trimmed);
    if (lower.starts_with("data:") || lower.starts_with("javascript:"))
        return {};
    if (lower.starts_with("http://") || lower.starts_with("https://"))
        return trimmed;
    if (trimmed.starts_with("//"))
    {
        const bool isHttp = ToLowerAscii(origin).starts_with("http://");
        return std::string(isHttp ? "http:" : "https:") + trimmed;
    }
    if (origin.empty())
        return {};
    if (trimmed.front() == '/')
        return std::string(origin) + trimmed;
    std::string_view base = pageURL;
    const size_t q = base.find_first_of("?#");
    if (q != std::string_view::npos)
        base = base.substr(0, q);
    const size_t slash = base.rfind('/');
    const size_t schemeEnd = base.find("://");
    if (slash == std::string_view::npos || (schemeEnd != std::string_view::npos && slash < schemeEnd + 3))
        return std::string(origin) + "/" + trimmed;
    return std::string(base.substr(0, slash + 1)) + trimmed;
}

std::string ExtractHtmlAttr(std::string_view tag, std::string_view attrName)
{
    const std::string lowerTag = ToLowerAscii(tag);
    const std::string needle = ToLowerAscii(attrName);
    size_t pos = 0;
    while (pos < lowerTag.size())
    {
        const size_t found = lowerTag.find(needle, pos);
        if (found == std::string::npos)
            return {};
        const bool boundaryBefore = found == 0 || std::isspace(static_cast<unsigned char>(lowerTag[found - 1]));
        size_t after = found + needle.size();
        while (after < lowerTag.size() && std::isspace(static_cast<unsigned char>(lowerTag[after])))
            ++after;
        if (!boundaryBefore || after >= lowerTag.size() || lowerTag[after] != '=')
        {
            pos = found + 1;
            continue;
        }
        ++after;
        while (after < tag.size() && std::isspace(static_cast<unsigned char>(tag[after])))
            ++after;
        if (after >= tag.size())
            return {};
        const char quote = tag[after];
        if (quote == '"' || quote == '\'')
        {
            const size_t end = tag.find(quote, after + 1);
            return end == std::string_view::npos ? std::string{} : std::string(tag.substr(after + 1, end - after - 1));
        }
        size_t end = after;
        while (end < tag.size() && !std::isspace(static_cast<unsigned char>(tag[end])) && tag[end] != '>')
            ++end;
        return std::string(tag.substr(after, end - after));
    }
    return {};
}

bool RelNamesIcon(std::string_view rel)
{
    const std::string lower = ToLowerAscii(rel);
    std::istringstream iss(lower);
    std::string token;
    while (iss >> token)
    {
        if (token == "icon" || token == "apple-touch-icon" || token == "apple-touch-icon-precomposed")
            return true;
    }
    return false;
}

std::string TabTitleForURL(const std::string& url)
{
    return GameEngine::WebPanel::TabTitleForURL(url);
}
} // namespace

std::string WebPanel::ExtractOrigin(std::string_view url)
{
    const std::string lower = ToLowerAscii(url);
    size_t schemeLen = 0;
    if (lower.starts_with("https://"))
        schemeLen = 8;
    else if (lower.starts_with("http://"))
        schemeLen = 7;
    else
        return {};
    const size_t end = url.find_first_of("/?#", schemeLen);
    const std::string_view host = (end == std::string_view::npos) ? url.substr(schemeLen)
                                                                    : url.substr(schemeLen, end - schemeLen);
    if (host.empty())
        return {};
    return std::string(url.substr(0, schemeLen + host.size()));
}

std::vector<std::string> WebPanel::ExtractFaviconURLsFromHtml(std::string_view html, std::string_view pageURL)
{
    const std::string origin = ExtractOrigin(pageURL);
    const std::string lower = ToLowerAscii(html);
    std::vector<std::string> out;
    const auto addUnique = [&out](std::string url) {
        if (url.empty() || HasSvgExtension(url))
            return;
        if (std::find(out.begin(), out.end(), url) == out.end())
            out.push_back(std::move(url));
    };

    size_t pos = 0;
    while (pos < lower.size())
    {
        const size_t open = lower.find("<link", pos);
        if (open == std::string::npos)
            break;
        if (open + 5 < lower.size() && !std::isspace(static_cast<unsigned char>(lower[open + 5])) &&
            lower[open + 5] != '>')
        {
            pos = open + 5;
            continue;
        }
        const size_t close = html.find('>', open);
        if (close == std::string_view::npos)
            break;
        const std::string_view tag = html.substr(open, close - open + 1);
        pos = close + 1;
        const std::string rel = ExtractHtmlAttr(tag, "rel");
        if (!RelNamesIcon(rel))
            continue;
        addUnique(ResolveRelativeURL(ExtractHtmlAttr(tag, "href"), pageURL, origin));
    }
    return out;
}

bool WebPanel::DecodeFaviconRgba(std::span<const uint8_t> bytes, std::string_view sourceName,
                                 uint32_t& outWidth, uint32_t& outHeight, std::vector<uint8_t>& outRgba)
{
    if (bytes.size() < 8)
        return false;

    const auto decodeImageBytes = [&](std::span<const uint8_t> imgBytes) -> bool {
        const Image::Image8 decoded = Image::Decode8(imgBytes, sourceName, Image::DecodeChannels::Rgba);
        if (!decoded.Valid || decoded.Width == 0 || decoded.Height == 0 ||
            decoded.Width > 512 || decoded.Height > 512)
            return false;
        outWidth = decoded.Width;
        outHeight = decoded.Height;
        outRgba.assign(decoded.Pixels.begin(), decoded.Pixels.end());
        return true;
    };

    // ICO container header: reserved=0, type=1 (icon), count>=1.
    if (ReadU16LE(bytes.data()) == 0 && ReadU16LE(bytes.data() + 2) == 1)
    {
        const uint16_t count = ReadU16LE(bytes.data() + 4);
        if (count == 0 || static_cast<size_t>(count) * 16u + 6u > bytes.size())
            return false;
        struct Entry { uint32_t size; uint32_t offset; uint32_t length; };
        std::vector<Entry> entries;
        entries.reserve(count);
        for (uint16_t i = 0; i < count; ++i)
        {
            const uint8_t* e = bytes.data() + 6u + static_cast<size_t>(i) * 16u;
            const uint32_t w = e[0] == 0 ? 256u : static_cast<uint32_t>(e[0]);
            const uint32_t h = e[1] == 0 ? 256u : static_cast<uint32_t>(e[1]);
            const uint32_t len = ReadU32LE(e + 8);
            const uint32_t off = ReadU32LE(e + 12);
            if (len == 0 || static_cast<size_t>(off) + static_cast<size_t>(len) > bytes.size())
                continue;
            entries.push_back({std::max(w, h), off, len});
        }
        std::sort(entries.begin(), entries.end(), [](const Entry& a, const Entry& b) {
            const bool aSmall = a.size <= 64u;
            const bool bSmall = b.size <= 64u;
            if (aSmall != bSmall)
                return aSmall;
            return aSmall ? (a.size > b.size) : (a.size < b.size);
        });
        static constexpr uint8_t kPngSig[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
        for (const Entry& entry : entries)
        {
            const std::span<const uint8_t> frame = bytes.subspan(entry.offset, entry.length);
            if (frame.size() >= 8 && std::memcmp(frame.data(), kPngSig, sizeof(kPngSig)) == 0)
            {
                if (decodeImageBytes(frame))
                    return true;
            }
            else if (DecodeIcoDibFrame(frame, outWidth, outHeight, outRgba))
            {
                return true;
            }
        }
        return false;
    }

    return decodeImageBytes(bytes);
}

std::string WebPanel::TabTitleForURL(std::string_view url)
{
    if (url.rfind(kHelpDocsURL, 0) == 0)
        return "Docs";
    if (IsBlueprintBinURL(url))
        return "Blueprint Bin";
    if (url.find("youtube.com") != std::string_view::npos || url.find("youtu.be") != std::string_view::npos)
        return "YouTube";

    // Host without scheme: "https://www.example.com/path" -> "www.example.com"
    std::string_view host = url;
    if (const size_t pos = host.find("://"); pos != std::string_view::npos)
        host.remove_prefix(pos + 3);
    if (const size_t pos = host.find_first_of("/?#"); pos != std::string_view::npos)
        host = host.substr(0, pos);
    return host.empty() ? "New Tab" : std::string(host);
}

std::vector<WebPanel::InitialTabSpec> WebPanel::InitialTabsForStartURL(std::string_view primaryURL,
                                                                       std::string_view fixedStartURL)
{
    std::vector<InitialTabSpec> tabs;
    if (primaryURL.empty())
        return tabs;
    tabs.push_back({std::string(primaryURL), TabTitleForURL(primaryURL)});
    if (fixedStartURL.empty() && !IsBlueprintBinURL(primaryURL))
        tabs.push_back({std::string(kBlueprintBinURL), "Blueprint Bin"});
    return tabs;
}

void WebPanel::OnLoadButtonClicked()
{
    if (!m_URLField)
        return;

    std::string url = m_URLField->GetValue();
    if (url.empty())
        return;

    LoadURL(url);

    // Remember the page the user chose so the panel reopens on it next session.
    if (WebTab* tab = ActiveTab(); m_StartURL.empty() && tab && !tab->url.empty())
    {
        auto prefs = Editor::OpenEditorPreferences();
        std::string err;
        (void)prefs.Load(&err);
        prefs.SetString(kLastURLPrefKey, tab->url);
        (void)prefs.Save(&err);
    }
}

void WebPanel::Navigate(const std::string& url)
{
    if (m_Tabs.empty())
    {
        // Web views are created after the first layout (SetupWebView); load then.
        m_PendingURL = url;
        if (m_URLField)
            m_URLField->SetValueWithoutNotify(url);
        return;
    }

    // A tab already on this URL (or a page under it) just gets activated.
    for (size_t i = 0; i < m_Tabs.size(); ++i)
    {
        if (!m_Tabs[i].url.empty() && m_Tabs[i].url.rfind(url, 0) == 0)
        {
            ActivateTab(i);
            return;
        }
    }

    // Never replace a page the user loaded: only a blank active tab is reused.
    WebTab* active = ActiveTab();
    if (!active || !active->url.empty())
    {
        const size_t tabCountBefore = m_Tabs.size();
        OpenBlankTab();
        if (m_Tabs.size() == tabCountBefore)
            return; // web view creation failed; error label already set
    }

    if (m_URLField)
        m_URLField->SetValueWithoutNotify(url);
    LoadURL(url);
}

void WebPanel::LoadURL(const std::string& url)
{
    WebTab* tab = ActiveTab();
    if (!tab || !tab->view)
    {
        if (m_ErrorLabel)
            m_ErrorLabel->SetText("Web view not available");
        Logger::Log::Error("WebPanel: Web view not initialized");
        return;
    }

    std::string embedURL = ConvertToEmbedURL(url);
    if (!embedURL.empty())
    {
        LoadYouTubeVideo(embedURL);
        return;
    }

    std::string normalized = NormalizeGenericURL(url);
    if (normalized.empty())
    {
        if (m_ErrorLabel)
            m_ErrorLabel->SetText("Invalid URL");
        Logger::Log::Warning("WebPanel: Invalid URL: {}", url);
        return;
    }

    // Load first so native view sets dark background before showing (reduces white flash)
    if (tab->view->LoadURL(normalized))
    {
        tab->url = normalized;
        tab->title = TabTitleForURL(normalized);
        RequestFaviconForTab(m_ActiveTab, normalized);
        if (m_URLField)
            m_URLField->SetValueWithoutNotify(normalized);
        tab->view->SetVisible(true);
        UpdateWebViewSize();
        if (m_ErrorLabel)
            m_ErrorLabel->SetText("");
        Logger::Log::Info("WebPanel: Loading URL: {}", normalized);
    }
    else
    {
        if (m_ErrorLabel)
            m_ErrorLabel->SetText(m_WebViewUnavailableMessage.empty() ? "Failed to load URL." : m_WebViewUnavailableMessage);
        Logger::Log::Error("WebPanel: Failed to load URL: {}", normalized);
    }
    RebuildTabBar();
}

void WebPanel::LoadYouTubeVideo(const std::string& embedURL)
{
    WebTab* tab = ActiveTab();
    if (!tab || !tab->view)
    {
        if (m_ErrorLabel)
            m_ErrorLabel->SetText("Web view not available");
        return;
    }

    std::string watchURL = ConvertEmbedToWatchURL(embedURL);
    if (watchURL.empty())
        watchURL = embedURL;

    Logger::Log::Info("WebPanel: Loading YouTube in dark wrapper: {}", watchURL);

    std::string htmlWrapper = R"(<!DOCTYPE html>
<html style="background-color: #272727 !important; margin: 0; padding: 0; width: 100%; height: 100%; overflow: hidden;">
<head>
    <meta charset="UTF-8">
    <meta name="viewport" content="width=device-width, initial-scale=1.0">
    <meta name="referrer" content="strict-origin-when-cross-origin">
    <style>
        * {
            margin: 0;
            padding: 0;
            box-sizing: border-box;
        }
        html, body {
            background-color: #272727 !important;
            width: 100%;
            height: 100%;
            overflow: hidden;
        }
        iframe {
            width: 100%;
            height: 100%;
            border: none;
            background-color: #272727;
        }
    </style>
</head>
<body style="background-color: #272727 !important; margin: 0; padding: 0; width: 100%; height: 100%;">
    <iframe src=")" + watchURL + R"("
            style="width: 100%; height: 100%; border: none; background-color: #272727;"
            referrerpolicy="strict-origin-when-cross-origin"
            allowfullscreen
            allow="autoplay; encrypted-media; picture-in-picture">
    </iframe>
</body>
</html>)";

    tab->view->SetVisible(true);
    if (tab->view->LoadHTML(htmlWrapper, kYouTubeWrapperBaseURL))
    {
        tab->url = embedURL;
        tab->title = TabTitleForURL(embedURL);
        UpdateWebViewSize();
        if (m_ErrorLabel)
            m_ErrorLabel->SetText("");
        Logger::Log::Info("WebPanel: Successfully loading YouTube in dark wrapper");
    }
    else
    {
        if (m_ErrorLabel)
            m_ErrorLabel->SetText(m_WebViewUnavailableMessage.empty() ? "Failed to load YouTube page. Please check the URL."
                                                                      : m_WebViewUnavailableMessage);
        Logger::Log::Error("WebPanel: Failed to load HTML wrapper");
    }
    RebuildTabBar();
}

std::string WebPanel::ConvertToEmbedURL(const std::string& url)
{
    if (url.empty())
        return "";

    if (url.find("youtube.com/embed/") != std::string::npos || url.find("youtube-nocookie.com/embed/") != std::string::npos)
    {
        return url;
    }

    std::string videoId;
    std::string timestamp;

    std::regex watchPattern(R"(youtube\.com/watch\?v=([a-zA-Z0-9_-]{11}))");
    std::smatch match;
    if (std::regex_search(url, match, watchPattern))
    {
        videoId = match[1].str();
        std::regex timePattern(R"([?&]t=([0-9]+[hms]?)+)");
        std::smatch timeMatch;
        if (std::regex_search(url, timeMatch, timePattern))
        {
            timestamp = timeMatch[1].str();
        }
    }
    else
    {
        std::regex shortPattern(R"(youtu\.be/([a-zA-Z0-9_-]{11}))");
        if (std::regex_search(url, match, shortPattern))
        {
            videoId = match[1].str();
            std::regex timePattern(R"([?&]t=([0-9]+[hms]?)+)");
            std::smatch timeMatch;
            if (std::regex_search(url, timeMatch, timePattern))
            {
                timestamp = timeMatch[1].str();
            }
        }
        else
        {
            std::regex watchWithParamsPattern(R"([?&]v=([a-zA-Z0-9_-]{11}))");
            if (std::regex_search(url, match, watchWithParamsPattern))
            {
                videoId = match[1].str();
                std::regex timePattern(R"([?&]t=([0-9]+[hms]?)+)");
                std::smatch timeMatch;
                if (std::regex_search(url, timeMatch, timePattern))
                {
                    timestamp = timeMatch[1].str();
                }
            }
        }
    }

    if (videoId.empty())
        return "";

    std::ostringstream embedURL;
    embedURL << "https://www.youtube.com/embed/" << videoId
             << "?autoplay=1"
             << "&rel=0"
             << "&origin=https://www.youtube.com"
             << "&enablejsapi=1"
             << "&playsinline=1";

    if (!timestamp.empty())
    {
        embedURL << "&start=" << ConvertTimestampToSeconds(timestamp);
    }

    return embedURL.str();
}

std::string WebPanel::ConvertEmbedToWatchURL(const std::string& embedURL)
{
    if (embedURL.empty())
        return "";

    std::regex embedPattern(R"(youtube\.com/embed/([a-zA-Z0-9_-]{11}))");
    std::smatch match;

    if (std::regex_search(embedURL, match, embedPattern))
    {
        std::string videoId = match[1].str();
        std::regex startPattern(R"([?&]start=(\d+))");
        std::smatch startMatch;
        std::string timestampParam = "";

        if (std::regex_search(embedURL, startMatch, startPattern))
        {
            int seconds = std::stoi(startMatch[1].str());
            timestampParam = "&t=" + std::to_string(seconds) + "s";
        }

        return "https://www.youtube.com/watch?v=" + videoId + timestampParam;
    }

    if (embedURL.find("youtube.com/watch") != std::string::npos)
    {
        return embedURL;
    }

    return "";
}

int WebPanel::ConvertTimestampToSeconds(const std::string& timestamp)
{
    int totalSeconds = 0;

    std::regex hourPattern(R"((\d+)h)");
    std::smatch hourMatch;
    if (std::regex_search(timestamp, hourMatch, hourPattern))
    {
        totalSeconds += std::stoi(hourMatch[1].str()) * 3600;
    }

    std::regex minPattern(R"((\d+)m)");
    std::smatch minMatch;
    if (std::regex_search(timestamp, minMatch, minPattern))
    {
        totalSeconds += std::stoi(minMatch[1].str()) * 60;
    }

    std::regex secPattern(R"((\d+)s)");
    std::smatch secMatch;
    if (std::regex_search(timestamp, secMatch, secPattern))
    {
        totalSeconds += std::stoi(secMatch[1].str());
    }
    else
    {
        std::regex numPattern(R"(\d+)");
        std::smatch numMatch;
        if (std::regex_search(timestamp, numMatch, numPattern))
        {
            totalSeconds = std::stoi(numMatch[0].str());
        }
    }

    return totalSeconds;
}

void WebPanel::UpdateWebViewSize()
{
    Platform::IWebView* view = ActiveView();
    if (!view || !m_WebViewContainer || m_BundledSaveReply || m_BundledSaveAsReply ||
        m_OverlayBackdropActive)
        return;

    float x = m_WebViewContainer->GetLayoutX();
    float y = m_WebViewContainer->GetLayoutY();
    float width = m_WebViewContainer->GetLayoutWidth();
    float height = m_WebViewContainer->GetLayoutHeight();

    // GetLayout* returns CSS-logical pixels (Yoga's space, shrunk by Additional UI Scale).
    // The native web view expects window client-space pixels, so undo the multiplier.
    const float scale = WindowInputRouter::UiLogicalToClientScale(m_ParentWindow, m_WebViewContainer->GetOwnerManager());
    // Each edge rounds to the nearest client pixel and the size is the distance between the rounded
    // edges, so the view ends where the container's edge rounds to. Rounding the size on its own
    // can end the view a pixel short of that edge or a pixel past it.
    if (width > 0 && height > 0)
    {
        const int left = static_cast<int>(std::lround(x * scale));
        const int top = static_cast<int>(std::lround(y * scale));
        const int right = static_cast<int>(std::lround((x + width) * scale));
        const int bottom = static_cast<int>(std::lround((y + height) * scale));
        view->Resize(right - left, bottom - top);
        view->SetPosition(left, top);
    }
}

void WebPanel::OnReloadClicked()
{
    Platform::IWebView* view = ActiveView();
    if (!view)
        return;
    if (view->GetNavigation().IsLoading)
        view->StopLoading();
    else
        view->Reload();
}

void WebPanel::UpdateNavigationControls()
{
    Platform::IWebView* view = ActiveView();
    const Platform::WebViewNavigation navigation = view ? view->GetNavigation() : Platform::WebViewNavigation{};
    if (m_ShownNavigation && navigation == *m_ShownNavigation)
        return;

    if (m_BackButton)
        m_BackButton->SetEnabled(navigation.CanGoBack);
    if (m_ForwardButton)
        m_ForwardButton->SetEnabled(navigation.CanGoForward);
    if (m_ReloadButton)
    {
        m_ReloadButton->RemoveClass(navigation.IsLoading ? "web-reload-icon" : "web-stop-icon");
        m_ReloadButton->AddClass(navigation.IsLoading ? "web-stop-icon" : "web-reload-icon");
        m_ReloadButton->SetTooltip(navigation.IsLoading ? "Stop" : "Reload");
    }

    // The field and the tab follow the page through links, redirects and history, except while the
    // user types in the field, and except on pages the panel writes itself (the dark placeholder and
    // the YouTube wrapper), whose URL is not one the user can load.
    WebTab* tab = ActiveTab();
    const bool isWebPage = navigation.URL.starts_with("http://") || navigation.URL.starts_with("https://");
    std::string_view page = navigation.URL;
    if (page.ends_with('/'))
        page.remove_suffix(1);
    const bool isPanelPage = page == kYouTubeWrapperBaseURL;
    const bool urlChanged = !m_ShownNavigation || navigation.URL != m_ShownNavigation->URL;
    if (tab && urlChanged && isWebPage && !isPanelPage && navigation.URL != tab->url)
    {
        tab->url = navigation.URL;
        const std::string title = TabTitleForURL(navigation.URL);
        if (title != tab->title)
        {
            tab->title = title;
            RebuildTabBar();
        }
        RequestFaviconForTab(m_ActiveTab, navigation.URL);
        UIManager* ui = GetOwnerManager();
        const bool typing = ui && m_URLField && ui->GetFocusedElementId() == m_URLField->GetId();
        if (m_URLField && !typing)
            m_URLField->SetValueWithoutNotify(navigation.URL);
    }

    m_ShownNavigation = navigation;
}

bool WebPanel::OverlapsEditorForeground() const
{
    const auto* manager = GetOwnerManager();
    if (!manager || !m_WebViewContainer)
        return false;

    std::vector<Mathematics::Rect> foreground;
    std::vector<Mathematics::Rect> foregroundInput;
    UI::CollectForegroundOverlayBounds(manager->GetRootElement(), *m_WebViewContainer, foreground, &foregroundInput);
    const auto container = m_WebViewContainer->GetWindowRect();
    const auto overlaps = [&container](const Mathematics::Rect& rect) {
        return rect.Overlaps(container);
    };
    return std::ranges::any_of(foreground, overlaps) || std::ranges::any_of(foregroundInput, overlaps);
}

void WebPanel::SetWebViewOffScreen(bool offScreen, bool editorOverlayOpen)
{
    UpdateEditorOverlayBackdrop(!offScreen && editorOverlayOpen);
    if (offScreen || m_OverlayBackdropActive)
    {
        for (auto& tab : m_Tabs)
        {
            if (tab.view)
                MoveViewOffScreen(*tab.view);
        }
        return;
    }

    // Inactive tabs stay off-screen; only the active tab returns to the container.
    if (Platform::IWebView* view = ActiveView())
    {
        view->SetVisible(true);
        if (m_WebViewContainer && m_BindApplied)
            UpdateWebViewSize();
    }
}

std::string WebPanel::CurrentPageURL() const
{
    if (m_ActiveTab >= m_Tabs.size() || !m_Tabs[m_ActiveTab].view)
        return {};
    const auto navigation = m_Tabs[m_ActiveTab].view->GetNavigation();
    return navigation.IsLoading ? std::string{} : navigation.URL;
}

bool WebPanel::HasBundledAppDragFramePriority()
{
    if (m_BundledApp.empty())
        return false;
    const Platform::IWebView* view = ActiveView();
    return view && view->HasNativeDragFramePriority();
}

void WebPanel::RunBundledDocumentCommand(const std::string& request, std::function<void(std::string)> done)
{
    auto* view = m_BundledApp.empty() ? nullptr : ActiveView();
    if (!view)
    {
        done({});
        return;
    }
    const auto argument = nlohmann::json(request).dump(-1, ' ', true);
    view->RunBundledScript("window.luciaDocumentCommand?.(JSON.parse(" + argument + "))", std::move(done));
}

bool WebPanel::HasBundledAppCloseConfirmation()
{
    return !m_BundledApp.empty() && ActiveView();
}

void WebPanel::SetBundledSaveOptions(std::vector<std::string> allowedExtensions, std::string modalIdPrefix)
{
    m_AllowedSaveExtensions = std::move(allowedExtensions);
    if (!modalIdPrefix.empty())
        m_SaveModalIdPrefix = std::move(modalIdPrefix);
}

void WebPanel::SetTabIconClassOverride(std::string iconClass)
{
    m_CustomTabIconClass = std::move(iconClass);
    if (!m_CustomTabIconClass.empty())
        SetTabIcon(m_CustomTabIconClass);
}

void WebPanel::ConfirmBundledAppClose(std::function<void(bool)> done)
{
    if (!HasBundledAppCloseConfirmation())
    {
        done(true);
        return;
    }
    ActiveView()->ConfirmBundledAppClose(std::move(done));
}

void WebPanel::ShowBundledSavePrompt(const std::string& name, Platform::DocumentCloseReply reply)
{
    auto* view = ActiveView();
    auto* manager = GetOwnerManager();
    auto* root = manager ? manager->GetRootElement() : nullptr;
    if (!view || !root || m_BundledSaveReply || m_BundledSaveAsReply)
    {
        reply(Platform::DocumentCloseChoice::Cancel);
        return;
    }

    auto* modal = m_BundledSaveModal.Get();
    if (!modal)
    {
        auto prompt = std::make_unique<SaveSceneChangesModal>(m_SaveModalIdPrefix);
        modal = prompt.get();
        modal->SetOnSave([this]() { FinishBundledSavePrompt(Platform::DocumentCloseChoice::Save); });
        modal->SetOnDontSave([this]() { FinishBundledSavePrompt(Platform::DocumentCloseChoice::Discard); });
        modal->SetOnCancel([this]() { FinishBundledSavePrompt(Platform::DocumentCloseChoice::Cancel); });
        m_BundledSaveModal = UIElement::MakeWeakRef(modal);
        root->AddChild(std::move(prompt));
    }

    m_BundledSaveReply = std::move(reply);
    WithBundledDialogBackdrop([name](WebPanel& panel) {
        if (auto* prompt = panel.m_BundledSaveModal.Get())
            prompt->Show("Save changes to “" + name + "”?", "Your changes will be lost if you don't save them.");
    });
}

void WebPanel::FinishBundledSavePrompt(Platform::DocumentCloseChoice choice)
{
    auto reply = std::exchange(m_BundledSaveReply, {});
    ClearWebViewBackdrop();
    if (m_WasVisible)
        UpdateWebViewSize();
    if (reply)
        reply(choice);
}

void WebPanel::ShowBundledSaveAs(const std::string& name, Platform::DocumentSaveReply reply)
{
    auto* view = ActiveView();
    auto* manager = GetOwnerManager();
    auto* root = manager ? manager->GetRootElement() : nullptr;
    std::error_code error;
    const auto project = std::filesystem::canonical(EngineCore::GetInstance().GetWorkspaceRoot(), error);
    const auto filename = PathFromUtf8(name).filename();
    const std::string ext = LowerCaseExtension(filename);
    const bool extensionAllowed = m_AllowedSaveExtensions.empty()
        ? (ext == ".fig")
        : (std::find(m_AllowedSaveExtensions.begin(), m_AllowedSaveExtensions.end(), ext) != m_AllowedSaveExtensions.end());
    if (!view || !root || error || project.empty() || !extensionAllowed ||
        m_BundledSaveReply || m_BundledSaveAsReply)
    {
        reply({});
        return;
    }

    auto* modal = m_BundledSaveAsModal.Get();
    if (!modal)
    {
        auto prompt = std::make_unique<SaveSceneAsModal>(m_SaveModalIdPrefix);
        modal = prompt.get();
        modal->SetOnSave([this](const std::filesystem::path& path) { FinishBundledSaveAs(path); });
        modal->SetOnCancel([this]() { FinishBundledSaveAs({}); });
        m_BundledSaveAsModal = UIElement::MakeWeakRef(modal);
        root->AddChild(std::move(prompt));
    }

    m_BundledSaveAsReply = std::move(reply);
    WithBundledDialogBackdrop([project, filename](WebPanel& panel) {
        if (auto* prompt = panel.m_BundledSaveAsModal.Get())
            prompt->Show(project, filename);
    });
}

void WebPanel::FinishBundledSaveAs(std::filesystem::path path)
{
    auto reply = std::exchange(m_BundledSaveAsReply, {});
    ClearWebViewBackdrop();
    if (m_WasVisible)
        UpdateWebViewSize();
    if (reply)
        reply(std::move(path));
}

void WebPanel::UpdateEditorOverlayBackdrop(bool open)
{
    auto* view = open && m_WasVisible && !m_BundledSaveReply && !m_BundledSaveAsReply
        ? ActiveView()
        : nullptr;
    if (view == m_OverlaySnapshotView)
        return;

    m_OverlaySnapshotView = view;
    const uint64_t request = ++m_OverlaySnapshotRequest;
    if (m_OverlayBackdropActive)
    {
        m_OverlayBackdropActive = false;
        ClearWebViewBackdrop();
    }
    if (!view)
        return;

    // Keep the page visible until the GPU has its backdrop. Dismissing the overlay or changing
    // tabs invalidates the pending snapshot before it can move a different view off-screen.
    auto panel = UIElement::MakeWeakRef(this);
    view->CaptureSnapshot([panel, view, request](Platform::WebViewSnapshot snapshot) {
        auto* owner = panel.Get();
        if (!owner || request != owner->m_OverlaySnapshotRequest || !owner->m_WasVisible ||
            owner->ActiveView() != view || owner->m_BundledSaveReply || owner->m_BundledSaveAsReply)
            return;

        owner->BindWebViewBackdrop(snapshot);
        owner->m_OverlayBackdropActive = !owner->m_WebViewBackdropName.empty();
        if (owner->m_OverlayBackdropActive)
            owner->MoveViewOffScreen(*view);
    });
}

void WebPanel::WithBundledDialogBackdrop(std::function<void(WebPanel&)> show)
{
    UpdateEditorOverlayBackdrop(false);
    auto* view = ActiveView();
    if (!view)
    {
        show(*this);
        return;
    }

    auto panel = UIElement::MakeWeakRef(this);
    view->CaptureSnapshot([panel, view, show = std::move(show)](Platform::WebViewSnapshot snapshot) {
        auto* owner = panel.Get();
        if (!owner || (!owner->m_BundledSaveReply && !owner->m_BundledSaveAsReply))
            return;
        if (owner->ActiveView() == view)
        {
            owner->BindWebViewBackdrop(snapshot);
            owner->MoveViewOffScreen(*view);
        }
        show(*owner);
    });
}

void WebPanel::BindWebViewBackdrop(const Platform::WebViewSnapshot& snapshot)
{
    auto* services = EngineCore::GetInstance().GetRenderServices();
    auto* device = services ? services->GetDevice() : nullptr;
    auto* manager = GetOwnerManager();
    if (snapshot.Rgba.empty() || !device || !manager || !m_WebViewContainer)
        return;

    ClearWebViewBackdrop();
    const size_t rowBytes = static_cast<size_t>(snapshot.Width) * 4;
    if (rowBytes == 0 || snapshot.Height == 0 || snapshot.Rgba.size() / rowBytes < snapshot.Height)
        return;
    TextureCookSettings settings{};
    settings.MipsEnabled = false;
    uint32_t levels = 0;
    m_WebViewBackdrop = UploadRgbaWithMips(device, snapshot.Rgba.data(), snapshot.Width, snapshot.Height,
        Rendering::TextureFormat::RGBA8_SRGB, settings, true, "Web panel backdrop", "Web panel snapshot upload", levels);
    if (!m_WebViewBackdrop.IsValid())
        return;

    m_WebViewBackdropName = "web_panel_backdrop_" + std::to_string(GetInstanceId());
    manager->SetExternalTexture(m_WebViewBackdropName, m_WebViewBackdrop,
        snapshot.Width, snapshot.Height, UI::UITextureSpace::SrgbAuthored());
    UI::Layout::SetBackgroundResourceName(*m_WebViewContainer, m_WebViewBackdropName);
}

void WebPanel::ClearWebViewBackdrop()
{
    if (!m_WebViewBackdropName.empty())
    {
        if (auto* manager = GetOwnerManager())
            manager->RemoveExternalTexture(m_WebViewBackdropName);
        if (m_WebViewContainer)
            UI::Layout::DisableBackgroundOverride(*m_WebViewContainer);
        m_WebViewBackdropName.clear();
    }
    if (m_WebViewBackdrop.IsValid())
    {
        auto* services = EngineCore::GetInstance().GetRenderServices();
        if (services && services->GetDevice())
            services->Textures().DiscardTextureDeferred(m_WebViewBackdrop);
        m_WebViewBackdrop = {};
    }
}

bool WebPanel::CreateTabWebView(WebTab& tab)
{
    if (!m_ParentWindow)
        return false;

    tab.view = Platform::CreateWebView(m_ParentWindow, Editor::GetEditorGlobalPaths().userCacheRoot / "WebView2");
    if (!tab.view || !tab.view->GetNativeView())
    {
        tab.view.reset();
        return false;
    }

    if (!m_BundledApp.empty())
    {
        tab.view->SetDocumentSavePrompt([this](const std::string& name, Platform::DocumentSaveReply reply) {
            ShowBundledSaveAs(name, std::move(reply));
        });
        tab.view->SetDocumentClosePrompt([this](const std::string& name, Platform::DocumentCloseReply reply) {
            ShowBundledSavePrompt(name, std::move(reply));
        });
    }
    tab.view->SetOnUnavailable([this](const std::string& message) { OnWebViewUnavailable(message); });
    tab.view->SetBackgroundColor(39, 39, 39);
    // Load minimal dark page so clicking in content area never shows white (blank default)
    const char* darkPlaceholder = R"(<!DOCTYPE html><html><head><meta charset="UTF-8"></head>)"
        R"(<body style="margin:0;background:#272727;width:100%;height:100%;"></body></html>)";
    tab.view->LoadHTML(darkPlaceholder, "about:blank");
    tab.view->SetPosition(kWebViewOffScreenX, kWebViewOffScreenY);
    tab.view->SetVisible(false);

    // Clicking into the page should defocus engine UI (e.g. the URL field).
    tab.view->SetOnMouseDown([this]()
    {
        if (UIManager* ui = GetOwnerManager())
            ui->ClearFocus();
    });
    return true;
}

void WebPanel::OnWebViewUnavailable(const std::string& message)
{
    m_WebViewUnavailableMessage = message;
    if (m_ErrorLabel)
        m_ErrorLabel->SetText(message);
    Logger::Log::Warning("WebPanel: {}", message);
}

void WebPanel::OpenBlankTab()
{
    WebTab tab;
    if (!CreateTabWebView(tab))
    {
        if (m_ErrorLabel)
            m_ErrorLabel->SetText("Web view not available");
        return;
    }
    m_Tabs.push_back(std::move(tab));
    ActivateTab(m_Tabs.size() - 1);
}

void WebPanel::ActivateTab(size_t index)
{
    if (index >= m_Tabs.size())
        return;

    m_ActiveTab = index;
    for (size_t i = 0; i < m_Tabs.size(); ++i)
    {
        if (i != index && m_Tabs[i].view)
            MoveViewOffScreen(*m_Tabs[i].view);
    }

    WebTab& tab = m_Tabs[index];
    if (m_URLField)
        m_URLField->SetValueWithoutNotify(tab.url);
    if (tab.view)
    {
        if (!tab.url.empty())
            tab.view->SetVisible(true);
        UpdateWebViewSize();
    }
    RebuildTabBar();
}

void WebPanel::ClearTabFavicon(WebTab& tab)
{
    if (!tab.faviconResourceName.empty())
    {
        if (auto* manager = GetOwnerManager())
            manager->RemoveExternalTexture(tab.faviconResourceName);
        tab.faviconResourceName.clear();
    }
    if (tab.faviconTexture.IsValid())
    {
        auto* services = EngineCore::GetInstance().GetRenderServices();
        if (services && services->GetDevice())
            services->Textures().DiscardTextureDeferred(tab.faviconTexture);
        tab.faviconTexture = {};
    }
}

void WebPanel::BindTabFavicon(size_t tabIndex, const std::string& origin,
                              uint32_t width, uint32_t height, const std::vector<uint8_t>& rgba)
{
    if (tabIndex >= m_Tabs.size() || rgba.empty() || width == 0 || height == 0)
        return;
    WebTab& tab = m_Tabs[tabIndex];
    if (tab.faviconOrigin != origin)
        return;
    auto* services = EngineCore::GetInstance().GetRenderServices();
    auto* device = services ? services->GetDevice() : nullptr;
    auto* manager = GetOwnerManager();
    if (!device || !manager)
        return;

    ClearTabFavicon(tab);
    TextureCookSettings settings{};
    settings.MipsEnabled = false;
    uint32_t levels = 0;
    tab.faviconTexture = UploadRgbaWithMips(device, rgba.data(), width, height,
        Rendering::TextureFormat::RGBA8_SRGB, settings, true, "Web tab favicon", "Web tab favicon upload", levels);
    if (!tab.faviconTexture.IsValid())
        return;

    tab.faviconResourceName = "web_tab_favicon_" + std::to_string(GetInstanceId()) + "_" +
                              std::to_string(g_FaviconTextureSeq.fetch_add(1, std::memory_order_relaxed));
    manager->SetExternalTexture(tab.faviconResourceName, tab.faviconTexture,
        width, height, UI::UITextureSpace::SrgbAuthored());
    RebuildTabBar();
}

void WebPanel::RequestFaviconForTab(size_t tabIndex, const std::string& url)
{
    if (tabIndex >= m_Tabs.size())
        return;
    WebTab& tab = m_Tabs[tabIndex];
    if (IsLuciaDocsHost(url))
    {
        if (tab.faviconOrigin != "lucia://builtin")
        {
            ClearTabFavicon(tab);
            tab.faviconOrigin = "lucia://builtin";
        }
        return;
    }
    const std::string origin = ExtractOrigin(url);
    if (origin.empty())
    {
        if (!tab.faviconOrigin.empty())
        {
            ClearTabFavicon(tab);
            tab.faviconOrigin.clear();
        }
        return;
    }
    if (tab.faviconOrigin == origin)
        return;
    ClearTabFavicon(tab);
    tab.faviconOrigin = origin;

    SubmitFaviconFetch(origin, [origin, pageURL = url](const std::atomic<bool>& cancel) {
        return FetchFavicon(pageURL, origin, cancel);
    });
}

WebPanel::Favicon WebPanel::FetchFavicon(const std::string& pageURL, const std::string& origin,
                                         const std::atomic<bool>& cancel)
{
    constexpr size_t kMaxPageBytes = 64u * 1024u;
    constexpr size_t kMaxIconBytes = 512u * 1024u;
    constexpr auto kRequestTimeout = std::chrono::seconds(4);
    std::vector<std::string> candidates;
    HttpClient::GetOptions htmlOpts{};
    htmlOpts.MaxResponseBytes = kMaxPageBytes;
    htmlOpts.Timeout = kRequestTimeout;
    htmlOpts.Cancellation = &cancel;
    const HttpClient::HttpResponse htmlResp = HttpClient::Get(pageURL, {}, htmlOpts);
    if (htmlResp.success && htmlResp.statusCode >= 200 && htmlResp.statusCode < 300)
        candidates = ExtractFaviconURLsFromHtml(htmlResp.body, pageURL);
    for (const char* fallback : {"/favicon.ico", "/apple-touch-icon.png", "/favicon.png"})
    {
        const std::string fallbackUrl = origin + fallback;
        if (std::find(candidates.begin(), candidates.end(), fallbackUrl) == candidates.end())
            candidates.push_back(fallbackUrl);
    }

    Favicon fetched{};
    HttpClient::GetOptions iconOpts{};
    iconOpts.MaxResponseBytes = kMaxIconBytes;
    iconOpts.Timeout = kRequestTimeout;
    iconOpts.Cancellation = &cancel;
    for (const std::string& candidate : candidates)
    {
        if (cancel.load(std::memory_order_acquire))
            return {};
        const HttpClient::HttpResponse iconResp = HttpClient::Get(candidate, {}, iconOpts);
        if (!iconResp.success || iconResp.statusCode < 200 || iconResp.statusCode >= 300 || iconResp.body.empty())
            continue;
        const std::span<const uint8_t> bytes(
            reinterpret_cast<const uint8_t*>(iconResp.body.data()), iconResp.body.size());
        if (DecodeFaviconRgba(bytes, candidate, fetched.Width, fetched.Height, fetched.Rgba))
            return fetched;
    }

    return {};
}

void WebPanel::BindMatchingFavicons(const std::string& origin, const Favicon& icon)
{
    if (icon.Rgba.empty())
        return;
    for (size_t i = 0; i < m_Tabs.size(); ++i)
    {
        if (m_Tabs[i].faviconOrigin == origin && !m_Tabs[i].faviconTexture.IsValid())
            BindTabFavicon(i, origin, icon.Width, icon.Height, icon.Rgba);
    }
}

JobSystem::TaskHandle WebPanel::SubmitFaviconFetch(const std::string& origin,
                                                  std::function<Favicon(const std::atomic<bool>&)> fetch)
{
    // Only the UI thread reads or publishes cache entries. Empty pixels cache a failed lookup.
    static FlatMap<std::string, Favicon> s_Cache;
    if (const auto* cached = s_Cache.Find(origin))
    {
        BindMatchingFavicons(origin, *cached);
        return {};
    }

    auto* jobs = EngineCore::GetInstance().FindJobSystem();
    if (!jobs || jobs->IsInlineMode() || !HttpClient::IsAvailable() || !GetOwnerManager())
        return {};

    // Share a bounded blocking channel across windows. The last panel releases it before pool shutdown.
    if (!m_FaviconChannel)
    {
        constexpr uint32_t kMaxConcurrentFetches = 2;
        static std::weak_ptr<JobSystem::JobChannel> s_SharedChannel;
        m_FaviconChannel = s_SharedChannel.lock();
        if (!m_FaviconChannel)
        {
            m_FaviconChannel = std::make_shared<JobSystem::JobChannel>(
                *jobs, JobSystem::JobChannelDesc{.Name = "Web favicons", .MaxRunning = kMaxConcurrentFetches});
            s_SharedChannel = m_FaviconChannel;
        }
    }

    return m_FaviconChannel->Submit([panel = MakeWeakRef(this), post = GetPostHandle(),
                                     cancel = m_FaviconCancel, origin, fetch = std::move(fetch)] {
        if (cancel->load(std::memory_order_acquire))
            return;
        auto fetched = fetch(*cancel);
        if (cancel->load(std::memory_order_acquire))
            return;
        post.Post([panel, cancel, origin, fetched = std::move(fetched)]() mutable {
            if (auto* owner = panel.Get(); owner && !cancel->load(std::memory_order_acquire))
                owner->BindMatchingFavicons(origin, s_Cache.InsertOrAssign(origin, std::move(fetched)));
        });
    });
}

void WebPanel::CloseTab(size_t index)
{
    if (index >= m_Tabs.size() || m_Tabs.size() < 2)
        return;

    ClearTabFavicon(m_Tabs[index]);
    if (m_Tabs[index].view)
    {
        m_Tabs[index].view->Destroy();
        m_Tabs[index].view.reset();
    }
    m_Tabs.erase(m_Tabs.begin() + static_cast<std::ptrdiff_t>(index));

    if (index < m_ActiveTab)
        --m_ActiveTab;
    ActivateTab(std::min(m_ActiveTab, m_Tabs.size() - 1));
}

void WebPanel::RebuildTabBar()
{
    if (!m_TabBar)
        return;

    m_TabBar->RemoveAllChildren();

    // A single page needs no tab strip; the "+" button lives in the URL bar.
    if (m_Tabs.size() < 2)
    {
        if (!m_TabBar->HasClass("hidden"))
            m_TabBar->AddClass("hidden");
        m_TabBar->MarkDirty(UIElement::LayoutDirty | UIElement::VisualDirty);
        return;
    }
    m_TabBar->RemoveClass("hidden");

    for (size_t i = 0; i < m_Tabs.size(); ++i)
    {
        auto* tab = Editor::ControlLayoutLoader::Mount(*m_TabBar, "UI/panels/WebPanelTab.uxml");
        if (!tab)
            continue;
        auto* favicon = tab->FindById("web-tab-favicon"_sid);
        auto* label = dynamic_cast<Button*>(tab->FindById("web-tab-label"_sid));
        auto* close = dynamic_cast<Button*>(tab->FindById("web-tab-close"_sid));
        if (!label || !close)
            continue;
        if (favicon)
        {
            favicon->RemoveClass("web-tab-favicon-default");
            favicon->RemoveClass("web-tab-favicon-lucia");
            if (!m_Tabs[i].faviconResourceName.empty())
            {
                UI::Layout::SetBackgroundResourceName(*favicon, m_Tabs[i].faviconResourceName);
            }
            else if (IsLuciaDocsHost(m_Tabs[i].url))
            {
                UI::Layout::DisableBackgroundOverride(*favicon);
                favicon->AddClass("web-tab-favicon-lucia");
            }
            else
            {
                UI::Layout::DisableBackgroundOverride(*favicon);
                favicon->AddClass("web-tab-favicon-default");
            }
        }
        if (i == m_ActiveTab)
            tab->AddClass("active");
        label->SetText(m_Tabs[i].title.empty() ? "New Tab" : m_Tabs[i].title);
        label->RegisterEventHandler(kEventButtonClick, [this, i](UIEvent&) { ActivateTab(i); });
        close->SetTooltip("Close tab");
        close->RegisterEventHandler(kEventButtonClick, [this, i](UIEvent&) { CloseTab(i); });
    }

    m_TabBar->MarkDirty(UIElement::LayoutDirty | UIElement::VisualDirty);
}

void WebPanel::SetWindow(Platform::Window* window)
{
    if (m_ParentWindow == window)
        return;
    m_ParentWindow = window;
    // The bind that runs when the panel is first shown may already have looked
    // for a window and found none — ShowOrActivateWebPanel shows the panel and
    // only afterwards hands it one. Nothing else calls SetupWebView a second
    // time, so without this the panel stays empty for the rest of the session.
    if (m_ParentWindow)
        SetupWebView();
}

void WebPanel::SetupWebView()
{
    // Both of these are ordinary not-ready-yet states rather than failures:
    // the bind and the window arrive in either order, and whichever lands
    // second re-enters here.
    if (!m_ParentWindow || !m_WebViewContainer)
        return;

    if (!m_Tabs.empty())
        return;

    WebTab tab;
    if (!CreateTabWebView(tab))
    {
        if (m_ErrorLabel)
        {
            m_ErrorLabel->SetText("Web view not supported on this platform");
        }
        Logger::Log::Warning("WebPanel: Failed to create web view");
        return;
    }

    m_Tabs.push_back(std::move(tab));
    m_ActiveTab = 0;
    UpdateWebViewSize();

    if (!m_BundledApp.empty())
    {
        if (!ActiveView()->LoadBundledApp(m_BundledApp))
        {
            auto& view = ActiveTab()->view;
            view->Destroy();
            view.reset();
            if (m_ErrorLabel)
                m_ErrorLabel->SetText("This Editor build does not include the local web app.");
        }
        return;
    }

    std::string startURL = m_PendingURL.empty() ? m_StartURL : std::move(m_PendingURL);
    m_PendingURL.clear();
    if (startURL.empty())
    {
        auto prefs = Editor::OpenEditorPreferences();
        std::string err;
        (void)prefs.Load(&err);
        (void)prefs.TryGetString(kLastURLPrefKey, startURL);
    }
    if (startURL.empty() ||
        startURL.rfind("https://www.openengine.dev/docs", 0) == 0 ||
        startURL.rfind("https://openengine.dev/docs", 0) == 0)
        startURL = kHelpDocsURL;
    const std::vector<InitialTabSpec> initialTabs = InitialTabsForStartURL(startURL, m_StartURL);
    if (m_URLField)
        m_URLField->SetValueWithoutNotify(startURL);
    LoadURL(startURL);

    // Open companion default tabs (e.g. Blueprint Bin) in the background so the primary tab stays active.
    for (size_t i = 1; i < initialTabs.size(); ++i)
    {
        WebTab extra;
        if (!CreateTabWebView(extra))
            break;
        extra.url = initialTabs[i].Url;
        extra.title = initialTabs[i].Title;
        extra.view->LoadURL(extra.url);
        MoveViewOffScreen(*extra.view);
        const size_t newIndex = m_Tabs.size();
        m_Tabs.push_back(std::move(extra));
        RequestFaviconForTab(newIndex, initialTabs[i].Url);
    }
    if (m_Tabs.size() > 1)
        RebuildTabBar();
}

} // namespace GameEngine
