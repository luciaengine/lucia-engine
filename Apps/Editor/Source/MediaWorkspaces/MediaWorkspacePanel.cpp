#include "MediaWorkspacePanel.h"
#include "Editor/Registries/EditorPanelRegistry.h"

#include "AssetCore/GUID.h"
#include "Assets/AssetManager.h"
#include "Assets/AssetRegistry.h"
#include "Core/ApplicationPaths.h"
#include "Core/Engine.h"
#include "Editor/DragDropPayloads.h"
#include "Engine/Rendering/RenderServices.h"
#include "Logger/Logger.h"
#include "Types/PathUtils.h"
#include "UI/Controls/Label.h"
#include "UI/ForegroundOverlayBounds.h"
#include "UI/Interaction/DragDrop/DragDropManager.h"
#include "UI/UIManager.h"

#include <filesystem>
#include <utility>

#include <nlohmann/json.hpp>

#if defined(_WIN32)
#include <windows.h>
#elif defined(__APPLE__) || defined(__linux__)
#include <dlfcn.h>
#endif

namespace GameEngine::Editor
{
namespace
{
struct WorkspacePaths
{
    std::filesystem::path Bundle;
    std::filesystem::path Executable;
};

WorkspacePaths GetWorkspacePaths(const std::string& name, const std::string& packageId)
{
    const auto hostRoot =
        ApplicationPaths::InstallContentRootFor(ApplicationPaths::GetExecutableDirectory()) / "Packages" / packageId /
        "Host";
#if defined(__APPLE__)
    const auto bundle = hostRoot / (name + ".app");
    return {bundle, bundle / "Contents" / "MacOS" / name};
#else
    const auto bundle = hostRoot / name;
#if defined(_WIN32)
    return {bundle, bundle / "LuciaMediaWorkspace.dll"};
#else
    return {bundle, bundle / "libLuciaMediaWorkspace.so"};
#endif
#endif
}
}

struct MediaWorkspacePanel::Workspace
{
    using Preview = void (*)(const char*, const uint8_t*, uint32_t, uint32_t, size_t);
    using Create = void* (*)(const char*, const char*, Preview);
    using Place = void (*)(void*, void*, double, double, double, double);
    using Destroy = void (*)(void*);
    using CloseReply = void (*)(void*, int32_t);
    using Confirm = void (*)(void*, void*, CloseReply);
    using Pump = void (*)();
    using DocumentReply = void (*)(void*, const char*);
    using DocumentCommand = void (*)(void*, const char*, void*, DocumentReply);
    using SetOcclusion = void (*)(void*, const float*, uint32_t);
    using ProjectFileDrop = int32_t (*)(void*, const char*, double, double, int32_t);

    void* Image = nullptr;
    void* View = nullptr;
    Create CreateView = nullptr;
    Place PlaceView = nullptr;
    Destroy DestroyView = nullptr;
    Confirm ConfirmViewClose = nullptr;
    Pump PumpEvents = nullptr;
    DocumentCommand RunDocumentCommand = nullptr;
    ProjectFileDrop DropProjectFiles = nullptr;
    ProjectFileDrop PreviewProjectFiles = nullptr;
    SetOcclusion SetViewOcclusion = nullptr;
    SetOcclusion SetViewInputOcclusion = nullptr;
    void* HostedWindow = nullptr;

    static void UpdateTexturePreview(const char* path, const uint8_t* rgba, uint32_t width,
                                     uint32_t height, size_t size)
    {
        auto& engine = EngineCore::GetInstance();
        auto* assets = engine.TryGetAssetManager();
        auto* renderServices = engine.GetRenderServices();
        if (!path || !assets || !renderServices)
            return;

        const auto root = assets->GetRegistry().GetSourceRoot("project");
        const auto source = PathFromUtf8(path);
        auto relative = RelativePathUnderRoot(source, root);
        if (relative.empty() && !root.empty())
        {
            std::error_code error;
            const auto canonicalRoot = std::filesystem::canonical(root, error);
            if (!error)
                relative = RelativePathUnderRoot(source, canonicalRoot);
        }
        if (relative.empty())
            return;

        const auto guid = assets->ResolveAssetGuid(relative, "project");
        renderServices->Textures().QueueEditorTexturePreview(guid, width, height, {rgba, size});
    }

    bool Load(const std::filesystem::path& executable)
    {
#if defined(_WIN32)
        Image = LoadLibraryExW(executable.c_str(), nullptr,
            LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
        if (!Image)
        {
            const auto error = GetLastError();
            Logger::Log::Warning("Media workspace {} failed to load (Windows error {}).",
                                 PathToUtf8(executable), error);
        }
#elif defined(__APPLE__) || defined(__linux__)
        Image = dlopen(executable.c_str(), RTLD_NOW | RTLD_LOCAL | RTLD_NODELETE);
        if (!Image)
        {
            const char* error = dlerror();
            Logger::Log::Warning("Media workspace {} failed to load: {}", PathToUtf8(executable),
                                 error ? error : "unknown error");
        }
#endif
        return Image != nullptr;
    }

    template <typename Function>
    Function Symbol(const char* name)
    {
#if defined(_WIN32)
        return reinterpret_cast<Function>(GetProcAddress(static_cast<HMODULE>(Image), name));
#elif defined(__APPLE__) || defined(__linux__)
        return reinterpret_cast<Function>(dlsym(Image, name));
#else
        return nullptr;
#endif
    }

    bool Bind(const std::filesystem::path& executable)
    {
        std::error_code error;
        if (!std::filesystem::is_regular_file(executable, error) || !Load(executable))
            return false;

        CreateView = Symbol<Create>("LuciaCreateProjectMediaWorkspace");
        PlaceView = Symbol<Place>("LuciaPlaceMediaWorkspace");
        DestroyView = Symbol<Destroy>("LuciaDestroyMediaWorkspace");
        ConfirmViewClose = Symbol<Confirm>("LuciaConfirmMediaWorkspaceClose");
        PumpEvents = Symbol<Pump>("LuciaPumpMediaWorkspaceEvents");
        RunDocumentCommand = Symbol<DocumentCommand>("LuciaRunMediaDocumentCommand");
        DropProjectFiles = Symbol<ProjectFileDrop>("LuciaDropProjectMediaFiles");
        PreviewProjectFiles = Symbol<ProjectFileDrop>("LuciaPreviewProjectMediaFiles");
        SetViewOcclusion = Symbol<SetOcclusion>("LuciaSetMediaWorkspaceOcclusion");
        SetViewInputOcclusion = Symbol<SetOcclusion>("LuciaSetMediaWorkspaceInputOcclusion");
        if (CreateView && PlaceView && DestroyView)
            return true;

        Logger::Log::Warning("Media workspace {} is incompatible with this Editor build.", PathToUtf8(executable));
        return false;
    }

    ~Workspace()
    {
        if (View)
            DestroyView(View);
#if defined(_WIN32)
        if (Image)
            FreeLibrary(static_cast<HMODULE>(Image));
#elif defined(__APPLE__) || defined(__linux__)
        if (Image)
            dlclose(Image);
#endif
    }
};

MediaWorkspacePanel::MediaWorkspacePanel(std::string name, std::string packageId)
    : AssetBoundDockPanel(name, std::string(kAssetSourceAliasEditor), kLayoutAssetPath, kStyleAssetPath),
      m_Name(std::move(name)), m_PackageId(std::move(packageId))
{
}

MediaWorkspacePanel::~MediaWorkspacePanel() = default;

bool MediaWorkspacePanel::IsHostAvailable(const std::string& name, const std::string& packageId)
{
    Workspace workspace;
    return workspace.Bind(GetWorkspacePaths(name, packageId).Executable);
}

bool MediaWorkspacePanel::HasCloseConfirmation() const
{
    return m_Workspace && m_Workspace->ConfirmViewClose;
}

void MediaWorkspacePanel::ConfirmClose(std::function<void(bool)> done)
{
    if (!HasCloseConfirmation())
    {
        done(true);
        return;
    }

    auto reply = std::make_unique<std::function<void(bool)>>(std::move(done));
    m_Workspace->ConfirmViewClose(m_Workspace->View, reply.release(), [](void* context, int32_t approved) {
        std::unique_ptr<std::function<void(bool)>> completion(static_cast<std::function<void(bool)>*>(context));
        (*completion)(approved != 0);
    });
}

void MediaWorkspacePanel::SetStatus(const std::string& status)
{
    if (auto* label = dynamic_cast<Label*>(FindById(HashStringId("WorkspaceStatus"))))
        label->SetText(status);
}

void MediaWorkspacePanel::LoadWorkspace()
{
    m_LoadAttempted = true;
    auto* assets = EngineCore::GetInstance().TryGetAssetManager();
    if (!assets)
    {
        SetStatus("The project assets are unavailable.");
        return;
    }

    const auto paths = GetWorkspacePaths(m_Name, m_PackageId);
    auto workspace = std::make_unique<Workspace>();
    if (!workspace->Bind(paths.Executable))
    {
        SetStatus("This build does not include the " + m_Name + " workspace host.");
        return;
    }

    const auto projectAssets = assets->GetRegistry().GetSourceRoot("project");
    workspace->View = workspace->CreateView(PathToUtf8(paths.Bundle).c_str(), PathToUtf8(projectAssets).c_str(),
                                            Workspace::UpdateTexturePreview);
    if (!workspace->View)
    {
        SetStatus("The workspace could not start.");
        return;
    }
#if defined(_WIN32)
    // Qt keeps process-wide state after the last dock closes.
    HMODULE pinned = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                       static_cast<LPCWSTR>(workspace->Image), &pinned);
#endif
    m_Workspace = std::move(workspace);
    SetStatus("");
}

nlohmann::json MediaWorkspacePanel::RunDocumentCommand(const nlohmann::json& request) const
{
    if (!m_Workspace)
        return {{"error", "Open the workspace and wait for its document to load."}};
    if (!m_Workspace->RunDocumentCommand)
        return {{"error", "This workspace host does not support assistant document editing."}};

    nlohmann::json result;
    m_Workspace->RunDocumentCommand(m_Workspace->View, request.dump().c_str(), &result,
        [](void* context, const char* reply) {
            if (reply)
                *static_cast<nlohmann::json*>(context) = nlohmann::json::parse(reply, nullptr, false);
        });
    if (!result.is_object())
        return {{"error", "The workspace did not return a document result."}};
    return result;
}

bool MediaWorkspacePanel::AcceptsPayload(UI::Interaction::PayloadTypeId typeId) const
{
    return m_Mounted && m_Workspace && m_Workspace->DropProjectFiles &&
           typeId == UI::Interaction::GetPayloadTypeId<AssetPathsDragPayload>();
}

bool MediaWorkspacePanel::HitTestDropTarget(float x, float y, UI::Interaction::DropHit& hit) const
{
    if (!ContainsPoint(x, y))
        return false;
    hit.Location = UI::Interaction::DropLocation::OnEmptySpace;
    return true;
}

UI::Interaction::DropFeedback MediaWorkspacePanel::CanDrop(const UI::Interaction::DropRequest& request) const
{
    UI::Interaction::DropFeedback feedback;
    feedback.Allowed = RouteProjectFileDrop(request.payload, DropPhase::Validate);
    return feedback;
}

void MediaWorkspacePanel::PerformDrop(const UI::Interaction::DropRequest& request)
{
    (void)RouteProjectFileDrop(request.payload, DropPhase::Commit);
}

void MediaWorkspacePanel::SetDropPreview(const UI::Interaction::DropPreviewState& state)
{
    if (!m_Workspace || !m_Workspace->PreviewProjectFiles)
        return;

    const auto* owner = GetOwnerManager();
    const auto* drag = owner ? owner->GetDragDropManager() : nullptr;
    if (state.Visible && state.Allowed && drag &&
        RouteProjectFileDrop(drag->GetPayload(), DropPhase::Preview))
        return;

    m_Workspace->PreviewProjectFiles(m_Workspace->View, nullptr, 0, 0, 0);
}

bool MediaWorkspacePanel::RouteProjectFileDrop(const UI::Interaction::DragPayload& dragPayload, DropPhase phase) const
{
    if (!AcceptsPayload(dragPayload.TypeId))
        return false;
    const auto* payload = dragPayload.TryGet<AssetPathsDragPayload>();
    const auto* owner = GetOwnerManager();
    const auto* drag = owner ? owner->GetDragDropManager() : nullptr;
    if (!payload || payload->paths.empty() || !drag)
        return false;

    const auto x = drag->GetLastHoverMouseX();
    const auto y = drag->GetLastHoverMouseY();
    if (!ContainsPoint(x, y))
        return false;
    nlohmann::json paths = nlohmann::json::array();
    for (const auto& path : payload->paths)
        paths.push_back(PathToUtf8(path));
    const auto handler = phase == DropPhase::Preview ? m_Workspace->PreviewProjectFiles : m_Workspace->DropProjectFiles;
    return handler && handler(m_Workspace->View, paths.dump().c_str(), (x - GetLayoutX()) * m_HostScale,
                              (y - GetLayoutY()) * m_HostScale, phase == DropPhase::Commit ? 1 : 0) != 0;
}

// The host ABI takes packed rectangles in panel-local points.
static std::vector<float> PackNativeOcclusion(const std::vector<Mathematics::Rect>& rectangles,
                                             const Mathematics::Rect& panel, float scale)
{
    std::vector<float> packed;
    for (const auto& rect : rectangles)
    {
        const auto overlap = panel.Intersection(rect);
        if (!overlap.IsEmpty())
            packed.insert(packed.end(), {(overlap.X - panel.X) * scale, (overlap.Y - panel.Y) * scale,
                                         overlap.Width * scale, overlap.Height * scale});
    }
    return packed;
}

namespace
{
std::vector<std::string> s_EditroomImport;
}

void MediaWorkspacePanel::OpenInEditroom(const std::vector<std::filesystem::path>& files)
{
    for (const auto& file : files)
        s_EditroomImport.push_back(PathToUtf8(file));
    EditorPanelRegistry::Get().OpenPanel("Editroom");
}

void MediaWorkspacePanel::UpdateEditroomImport()
{
    nlohmann::json result;
    if (!m_ImportRequest.empty())
    {
        result = RunDocumentCommand({{"operation", "poll"}, {"bridgeRequestId", m_ImportRequest}});
    }
    else if (!s_EditroomImport.empty())
    {
        const auto paths = std::move(s_EditroomImport);
        s_EditroomImport.clear();
        const auto document = RunDocumentCommand({{"operation", "inspect"}});
        if (!document.contains("documentId"))
        {
            SetStatus(document.value("error", "Open an Editroom sequence to import media."));
            return;
        }
        m_ImportRequest = GUID::Generate().ToCompactString();
        result = RunDocumentCommand({{"operation", "run_tool"}, {"tool", "import_media"},
                                     {"documentId", document.at("documentId")}, {"bridgeRequestId", m_ImportRequest},
                                     {"arguments", {{"paths", paths}}}});
    }
    else
        return;

    if (result.value("pending", false))
        return;
    m_ImportRequest.clear();
    SetStatus(result.value("error", ""));
}

void MediaWorkspacePanel::SyncHost(const NativePanelHost& host)
{
    if (m_Mounted && IsLayoutBound() && host.Window && !m_LoadAttempted)
        LoadWorkspace();
    if (!m_Workspace)
        return;

    auto* bounds = FindById(HashStringId("WorkspaceHost"));
    if (!m_Mounted || !bounds || bounds->GetLayoutWidth() <= 0.0f || bounds->GetLayoutHeight() <= 0.0f)
    {
        m_Workspace->PlaceView(m_Workspace->View, nullptr, 0, 0, 0, 0);
        if (m_Workspace->PumpEvents)
            m_Workspace->PumpEvents();
        return;
    }
    m_HostScale = host.UiScale;
    const Mathematics::Rect panel{bounds->GetLayoutX(), bounds->GetLayoutY(),
                                  bounds->GetLayoutWidth(), bounds->GetLayoutHeight()};
    std::vector<Mathematics::Rect> foreground;
    std::vector<Mathematics::Rect> foregroundInput;
    if (const auto* manager = GetOwnerManager())
        UI::CollectForegroundOverlayBounds(manager->GetRootElement(), *bounds, foreground, &foregroundInput);

    const auto occlusion = PackNativeOcclusion(foreground, panel, host.UiScale);
    const auto inputOcclusion = PackNativeOcclusion(foregroundInput, panel, host.UiScale);
    // Older hosts yield when a foreground control needs to receive input.
    const bool mustYield = (!occlusion.empty() && !m_Workspace->SetViewOcclusion) ||
                           (!inputOcclusion.empty() && !m_Workspace->SetViewInputOcclusion);
    m_Workspace->PlaceView(m_Workspace->View, mustYield ? nullptr : host.Window,
                           panel.X * m_HostScale, panel.Y * m_HostScale,
                           panel.Width * m_HostScale, panel.Height * m_HostScale);
    if (m_PackageId == "editroom" && !mustYield && host.Window)
        UpdateEditroomImport();
    if (m_Workspace->SetViewOcclusion)
        m_Workspace->SetViewOcclusion(m_Workspace->View, occlusion.data(), static_cast<uint32_t>(occlusion.size() / 4));
    if (m_Workspace->SetViewInputOcclusion)
        m_Workspace->SetViewInputOcclusion(m_Workspace->View, inputOcclusion.data(),
                                           static_cast<uint32_t>(inputOcclusion.size() / 4));
    if (m_Workspace->PumpEvents)
        m_Workspace->PumpEvents();
    if (host.Window && m_Workspace->HostedWindow != host.Window)
    {
        m_Workspace->HostedWindow = host.Window;
        Logger::Log::Info("Editor mounted the {} native workspace.", m_Name);
    }
}

void MediaWorkspacePanel::OnMountVisibilityChanged(bool visible)
{
    if (!visible)
        SetDropPreview({});
    m_Mounted = visible;
    if (!visible && m_Workspace)
        m_Workspace->PlaceView(m_Workspace->View, nullptr, 0, 0, 0, 0);
}
}
