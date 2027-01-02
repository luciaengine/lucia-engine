#include "AjianMotionVirtualLibrary.h"

#include "AjianExport.h"
#include "AjianMotionLibrary.h"
#include "AjianMotionPreview.h"
#include "Assets/AssetManager.h"
#include "Assets/AssetRegistry.h"
#include "Core/Engine.h"
#include "Editor/Registries/EditorSceneCommands.h"
#include "FileSystem/FileSystem.h"
#include "Image/Encode.h"
#include "Platform/Clipboard.h"
#include "Platform/HttpClient.h"
#include "Types/StringUtils.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <set>
#include <system_error>

namespace GameEngine::AjianMotion
{
namespace
{

constexpr std::uint32_t kThumbnailSizePx = 256u;
constexpr std::size_t kMaxThumbWorkers = 2u;

std::string SanitizeIdForFilename(std::string_view motionId)
{
    std::string out;
    out.reserve(motionId.size());
    for (unsigned char c : motionId)
    {
        if (std::isalnum(c) || c == '-' || c == '_')
            out.push_back(static_cast<char>(c));
        else
            out.push_back('_');
    }
    return out;
}

std::string CapitalizeLabel(std::string_view text)
{
    std::string out(text);
    if (!out.empty() && out[0] >= 'a' && out[0] <= 'z')
        out[0] = static_cast<char>(out[0] - 'a' + 'A');
    return out;
}

std::string StripScheme(std::string_view uri)
{
    const std::string_view scheme(AjianMotionVirtualLibrary::kScheme);
    if (uri.size() >= scheme.size() && uri.substr(0, scheme.size()) == scheme)
        return std::string(uri.substr(scheme.size()));
    return {};
}

const AjianCatalogMotion* FindCatalogMotion(std::string_view motionId)
{
    const auto& catalog = GetAjianCatalogMotions();
    for (const AjianCatalogMotion& item : catalog)
    {
        if (item.Id == motionId)
            return &item;
    }
    return nullptr;
}

bool WriteBinaryFileAtomic(const std::filesystem::path& dest, const std::vector<std::uint8_t>& bytes)
{
    if (dest.empty() || bytes.empty())
        return false;
    std::error_code ec;
    std::filesystem::create_directories(dest.parent_path(), ec);
    const std::filesystem::path temp = dest.string() + ".tmp";
    {
        std::ofstream out(temp, std::ios::binary | std::ios::trunc);
        if (!out.is_open())
            return false;
        out.write(reinterpret_cast<const char*>(bytes.data()),
                  static_cast<std::streamsize>(bytes.size()));
        if (!out.good())
            return false;
    }
    if (!FileSystem::PublishFile(temp, dest))
    {
        std::filesystem::remove(temp, ec);
        return false;
    }
    return true;
}

bool IsNonEmptyFile(const std::filesystem::path& p)
{
    std::error_code ec;
    return !p.empty() && std::filesystem::is_regular_file(p, ec) && !ec &&
           std::filesystem::file_size(p, ec) > 0u;
}

} // namespace

AjianMotionVirtualLibrary::AjianMotionVirtualLibrary() = default;

AjianMotionVirtualLibrary::~AjianMotionVirtualLibrary()
{
    Shutdown();
}

void AjianMotionVirtualLibrary::Shutdown()
{
    std::vector<std::thread> thumbToJoin;
    std::thread previewToJoin;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        m_Stop = true;
        m_ThumbQueue.clear();
        m_PreviewQueue.clear();
        m_InFlightThumbs.clear();
        thumbToJoin = std::move(m_ThumbWorkers);
        previewToJoin = std::move(m_PreviewWorker);
    }
    m_Cv.notify_all();
    for (std::thread& t : thumbToJoin)
    {
        if (t.joinable())
            t.join();
    }
    if (previewToJoin.joinable())
        previewToJoin.join();
}

std::filesystem::path AjianMotionVirtualLibrary::ResolveCacheRoot() const
{
    const auto dir = std::filesystem::temp_directory_path() / "lucia-ajian-motion-preview-v1";
    std::error_code ec;
    std::filesystem::create_directories(dir / "thumbs", ec);
    std::filesystem::create_directories(dir / "previews", ec);
    return dir;
}

std::filesystem::path AjianMotionVirtualLibrary::ResolveThumbPath(std::string_view motionId) const
{
    return ResolveCacheRoot() / "thumbs" / (SanitizeIdForFilename(motionId) + ".png");
}

std::filesystem::path AjianMotionVirtualLibrary::ResolvePreviewGlbPath(std::string_view motionId) const
{
    return ResolveCacheRoot() / "previews" / (SanitizeIdForFilename(motionId) + ".glb");
}

void AjianMotionVirtualLibrary::EnsurePreviewSourceRegistered() const
{
    auto& assets = EngineCore::GetInstance().GetAssetManager();
    if (assets.GetSourceRoot(kPreviewSourceAlias).empty())
    {
        AssetSourceDesc source{};
        source.Alias = kPreviewSourceAlias;
        source.Root = ResolveCacheRoot() / "previews";
        source.DerivedIdentity = true;
        source.RequiresScan = false;
        source.RegisterFileWatcher = false;
        source.TracksTombstones = false;
        source.CooksDerivedArtifactsOnMiss = false;
        source.AutoGenerateModelLods = false;
        (void)assets.RegisterSource(source);
    }
}

void AjianMotionVirtualLibrary::StartWorkersLocked() const
{
    if (m_Stop)
        return;
    while (m_ThumbWorkers.size() < kMaxThumbWorkers)
        m_ThumbWorkers.emplace_back([this]() { WorkerLoop(false); });
    if (!m_PreviewWorker.joinable())
        m_PreviewWorker = std::thread([this]() { WorkerLoop(true); });
}

bool AjianMotionVirtualLibrary::EnsureBvhDownloaded(const std::string& motionId,
                                                    std::filesystem::path& outBvhPath) const
{
    const AjianCatalogMotion* item = FindCatalogMotion(motionId);
    if (!item)
        return false;

    const std::filesystem::path dest = GetAjianLibraryCachePath(*item);
    if (IsNonEmptyFile(dest))
    {
        outBvhPath = dest;
        return true;
    }

    const std::string url = BuildAjianUpstreamRawUrl(item->BvhRelPath);
    if (dest.empty() || url.empty())
        return false;

    auto resp = HttpClient::Get(url, {}, {});
    if (!resp.success || resp.body.empty())
        return false;

    std::error_code ec;
    std::filesystem::create_directories(dest.parent_path(), ec);
    const std::filesystem::path temp = dest.string() + ".tmp";
    if (!FileSystem::ReplaceFileContents(temp, resp.body) || !FileSystem::PublishFile(temp, dest))
    {
        std::filesystem::remove(temp, ec);
        return false;
    }
    outBvhPath = dest;
    return true;
}

void AjianMotionVirtualLibrary::WorkerLoop(bool isPreviewWorker) const
{
    for (;;)
    {
        WorkItem work;
        {
            std::unique_lock<std::mutex> lock(m_Mutex);
            m_Cv.wait(lock, [this, isPreviewWorker]() {
                return m_Stop || (isPreviewWorker ? !m_PreviewQueue.empty() : !m_ThumbQueue.empty());
            });
            if (m_Stop)
                return;

            auto& queue = isPreviewWorker ? m_PreviewQueue : m_ThumbQueue;
            work = std::move(queue.front());
            queue.pop_front();
        }

        if (work.Type == WorkItem::Kind::Preview)
        {
            if (work.PreviewSeq != m_PreviewSeq.load(std::memory_order_acquire))
                continue;

            const AjianCatalogMotion* item = FindCatalogMotion(work.MotionId);
            if (!item)
                continue;

            const std::filesystem::path glbPath = ResolvePreviewGlbPath(work.MotionId);
            bool ready = IsNonEmptyFile(glbPath);
            if (!ready)
            {
                std::filesystem::path bvhPath;
                if (EnsureBvhDownloaded(work.MotionId, bvhPath))
                {
                    AjianMotionClip clip;
                    if (LoadAjianClipFromFile(bvhPath, clip))
                    {
                        const std::vector<std::uint8_t> glb =
                            Preview::BuildAjianAnimatedHumanoidGlb(clip, item->Title);
                        ready = WriteBinaryFileAtomic(glbPath, glb);
                    }
                }
            }

            if (ready && work.PreviewSeq == m_PreviewSeq.load(std::memory_order_acquire) && work.OnReady)
                work.OnReady(glbPath);
        }
        else
        {
            const std::filesystem::path thumbPath = ResolveThumbPath(work.MotionId);
            bool ready = IsNonEmptyFile(thumbPath);
            if (!ready)
            {
                std::filesystem::path bvhPath;
                if (EnsureBvhDownloaded(work.MotionId, bvhPath))
                {
                    AjianMotionClip clip;
                    if (LoadAjianClipFromFile(bvhPath, clip))
                    {
                        std::vector<std::uint8_t> rgba;
                        if (Preview::RenderAjianMotionThumbnail(clip, kThumbnailSizePx, rgba))
                        {
                            const std::filesystem::path temp = thumbPath.string() + ".tmp.png";
                            std::error_code ec;
                            std::filesystem::create_directories(thumbPath.parent_path(), ec);
                            if (Image::WritePngFile(temp, rgba, kThumbnailSizePx, kThumbnailSizePx) &&
                                FileSystem::PublishFile(temp, thumbPath))
                            {
                                ready = true;
                            }
                            else
                            {
                                std::filesystem::remove(temp, ec);
                            }
                        }
                    }
                }
            }

            {
                std::lock_guard<std::mutex> lock(m_Mutex);
                m_InFlightThumbs.erase(work.MotionId);
            }

            if (ready && work.OnReady)
                work.OnReady(thumbPath);
        }
    }
}

std::vector<Editor::VirtualLibraryFolder> AjianMotionVirtualLibrary::GetFolders() const
{
    std::vector<Editor::VirtualLibraryFolder> folders;
    int featuredCount = 0;
    std::set<std::string> categories;
    for (const AjianCatalogMotion& item : GetAjianCatalogMotions())
    {
        if (item.FeaturedRank > 0)
            ++featuredCount;
        if (!item.Category.empty())
            categories.insert(item.Category);
    }

    folders.push_back({"all", "All", {}});
    folders.push_back({
        "featured",
        featuredCount > 0 ? ("Featured (" + std::to_string(featuredCount) + ")") : "Featured",
        {},
    });
    for (const std::string& cat : categories)
        folders.push_back({cat, CapitalizeLabel(cat), {}});
    return folders;
}

std::vector<Editor::VirtualLibraryItem> AjianMotionVirtualLibrary::ListItems(
    std::string_view folderPath,
    std::string_view searchQuery) const
{
    std::vector<Editor::VirtualLibraryItem> out;
    const std::string_view trimmedQuery = TrimWhitespaceView(searchQuery);

    if (folderPath.empty() && trimmedQuery.empty())
    {
        for (const Editor::VirtualLibraryFolder& f : GetFolders())
        {
            Editor::VirtualLibraryItem entry{};
            entry.VirtualUri = std::string(kScheme) + f.Path;
            entry.Label = f.Label;
            entry.TypeKey = "Folder";
            entry.IsFolder = true;
            out.push_back(std::move(entry));
        }
        return out;
    }

    const std::string_view catFilter = folderPath.empty() ? std::string_view("all") : folderPath;
    for (const AjianCatalogMotion& item : GetAjianCatalogMotions())
    {
        if (!MatchesAjianCatalogFilter(item, trimmedQuery, catFilter))
            continue;

        Editor::VirtualLibraryItem entry{};
        entry.VirtualUri = std::string(kScheme) + item.Id;
        entry.Label = item.Title;
        entry.TypeKey = "Animation Clip";
        const std::filesystem::path thumbPath = ResolveThumbPath(item.Id);
        if (IsNonEmptyFile(thumbPath))
            entry.ThumbnailPath = thumbPath;
        const std::filesystem::path bvhPath = GetAjianLibraryCachePath(item);
        if (IsNonEmptyFile(bvhPath))
            entry.ProjectAssetPath = bvhPath;
        entry.SearchTags = item.Id + " " + item.Category + " " + item.Description +
                           (item.FeaturedRank > 0 ? " featured" : "");
        out.push_back(std::move(entry));
    }
    return out;
}

bool AjianMotionVirtualLibrary::TryGetItem(std::string_view virtualUri,
                                           Editor::VirtualLibraryItem& outItem) const
{
    const std::string motionId = StripScheme(virtualUri);
    const AjianCatalogMotion* item = FindCatalogMotion(motionId);
    if (!item)
        return false;

    outItem = {};
    outItem.VirtualUri = std::string(kScheme) + item->Id;
    outItem.Label = item->Title;
    outItem.TypeKey = "Animation Clip";
    const std::filesystem::path thumbPath = ResolveThumbPath(item->Id);
    if (IsNonEmptyFile(thumbPath))
        outItem.ThumbnailPath = thumbPath;
    const std::filesystem::path bvhPath = GetAjianLibraryCachePath(*item);
    if (IsNonEmptyFile(bvhPath))
        outItem.ProjectAssetPath = bvhPath;
    outItem.SearchTags = item->Id + " " + item->Category + " " + item->Description +
                         (item->FeaturedRank > 0 ? " featured" : "");
    return true;
}

void AjianMotionVirtualLibrary::RequestThumbnailAsync(
    std::string_view virtualUri,
    std::function<void(const std::filesystem::path& thumbPath)> onReady) const
{
    const std::string motionId = StripScheme(virtualUri);
    if (motionId.empty() || !FindCatalogMotion(motionId))
        return;

    const std::filesystem::path thumbPath = ResolveThumbPath(motionId);
    if (IsNonEmptyFile(thumbPath))
    {
        if (onReady)
            onReady(thumbPath);
        return;
    }

    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        if (m_Stop || !m_InFlightThumbs.insert(motionId).second)
            return;
        StartWorkersLocked();
        WorkItem work{};
        work.Type = WorkItem::Kind::Thumbnail;
        work.MotionId = motionId;
        work.Priority = static_cast<int>(Editor::VirtualThumbnailPriority::Visible);
        work.OnReady = std::move(onReady);
        m_ThumbQueue.push_back(std::move(work));
    }
    m_Cv.notify_one();
}

void AjianMotionVirtualLibrary::PrioritizeThumbnail(std::string_view virtualUri,
                                                    Editor::VirtualThumbnailPriority priority) const
{
    const std::string motionId = StripScheme(virtualUri);
    if (motionId.empty())
        return;
    const int prio = static_cast<int>(priority);
    std::lock_guard<std::mutex> lock(m_Mutex);
    for (auto it = m_ThumbQueue.begin(); it != m_ThumbQueue.end(); ++it)
    {
        if (it->MotionId == motionId)
        {
            if (prio > it->Priority)
            {
                WorkItem moved = std::move(*it);
                moved.Priority = prio;
                m_ThumbQueue.erase(it);
                m_ThumbQueue.push_front(std::move(moved));
            }
            break;
        }
    }
}

void AjianMotionVirtualLibrary::OnSelectItem(
    std::string_view virtualUri,
    std::function<void(const std::filesystem::path& previewPath)> onPreviewReady)
{
    const std::string motionId = StripScheme(virtualUri);
    if (motionId.empty() || !FindCatalogMotion(motionId))
        return;

    PrioritizeThumbnail(virtualUri, Editor::VirtualThumbnailPriority::Urgent);
    if (!onPreviewReady)
        return;

    EnsurePreviewSourceRegistered();
    const std::filesystem::path glbPath = ResolvePreviewGlbPath(motionId);
    if (IsNonEmptyFile(glbPath))
    {
        ++m_PreviewSeq;
        onPreviewReady(glbPath);
        return;
    }

    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        if (m_Stop)
            return;
        StartWorkersLocked();
        m_PreviewQueue.clear();
        WorkItem work{};
        work.Type = WorkItem::Kind::Preview;
        work.MotionId = motionId;
        work.PreviewSeq = ++m_PreviewSeq;
        work.OnReady = std::move(onPreviewReady);
        m_PreviewQueue.push_front(std::move(work));
    }
    m_Cv.notify_all();
}

void AjianMotionVirtualLibrary::OnActivateItem(std::string_view virtualUri,
                                               const std::filesystem::path& /*projectAssetsRoot*/)
{
    const std::string motionId = StripScheme(virtualUri);
    const AjianCatalogMotion* item = FindCatalogMotion(motionId);
    if (!item)
        return;

    FetchAjianLibraryMotionAsync(
        *item,
        [](bool ok, const std::filesystem::path& localPath, const std::string&) {
            if (ok && !localPath.empty())
                Editor::EditorSceneCommands::Get().RegisterImportedAssets({localPath});
        });
}

std::vector<Editor::VirtualLibraryContextAction> AjianMotionVirtualLibrary::GetContextActions(
    std::string_view virtualUri,
    const std::filesystem::path& /*projectAssetsRoot*/)
{
    const std::string motionId = StripScheme(virtualUri);
    const AjianCatalogMotion* item = FindCatalogMotion(motionId);
    if (!item)
        return {};

    std::vector<Editor::VirtualLibraryContextAction> actions;
    const AjianCatalogMotion copy = *item;
    actions.push_back({
        "Preview in Asset View",
        false,
        [this, uri = std::string(virtualUri)]() {
            OnSelectItem(uri, [](const std::filesystem::path& previewPath) {
                Editor::EditorSceneCommands::Get().RegisterImportedAssets({previewPath});
                Editor::EditorSceneCommands::Get().SetAssetPreview(previewPath, true);
            });
        },
    });
    if (!IsAjianLibraryMotionCached(copy))
    {
        actions.push_back({
            "Download & Cache BVH",
            false,
            [copy]() {
                FetchAjianLibraryMotionAsync(
                    copy,
                    [](bool ok, const std::filesystem::path& localPath, const std::string&) {
                        if (ok && !localPath.empty())
                            Editor::EditorSceneCommands::Get().RegisterImportedAssets({localPath});
                    });
            },
        });
    }
    actions.push_back({
        "Copy Motion ID",
        true,
        [id = copy.Id]() { Platform::SetClipboardText(id.c_str()); },
    });
    return actions;
}

} // namespace GameEngine::AjianMotion
