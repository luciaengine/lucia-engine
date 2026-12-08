#include "PromptFileTray.h"

#include "PromptFileItem.h"

#include "Editor/EditorPaths.h"
#include "JobSystem/WorkStealingThreadPool.h"
#include "Platform/Shell.h"
#include "UI/UIElement.h"
#include "UI/UIManager.h"
#include "UI/UiPostHandle.h"

#include <algorithm>
#include <atomic>
#include <memory>
#include <system_error>
#include <utility>

namespace GameEngine
{
namespace
{
// The number of the folder that takes the next pasted image's file, unique in this process, so that
// two trays that share a paste folder never write one file.
std::atomic<uint64_t> s_PastedFiles{0};

// Why a paste adds no image although the clipboard holds no text, with the fix.
std::string ClipboardRefusal(Platform::ClipboardImageStatus status)
{
    switch (status)
    {
    case Platform::ClipboardImageStatus::NotSupported:
        return "The clipboard holds no text, and the editor pastes images only on Windows and macOS. Save the "
               "image as a file, then add it with + or drag it onto the prompt.";
    case Platform::ClipboardImageStatus::TooLarge:
        return "The image on the clipboard is larger than " +
               std::to_string(PromptFiles::kMaxClipboardImageBytes / (1024 * 1024)) +
               " MB, the most a paste reads. Copy a smaller image, then paste it again.";
    case Platform::ClipboardImageStatus::Unreadable:
        return "The clipboard holds an image in a form the editor does not read. Save it as a PNG or JPEG file, "
               "then add it with +.";
    case Platform::ClipboardImageStatus::None:
    case Platform::ClipboardImageStatus::Image: break;
    }
    return {};
}
} // namespace

PromptFileTray::PromptFileTray(UIElement& strip, UIElement& items, JobSystem::WorkStealingThreadPool& jobs,
                               std::filesystem::path pasteFolder, ReadClipboardImage clipboard,
                               std::function<void(const std::string&)> status)
    : m_Strip(strip)
    , m_Items(items)
    , m_Jobs(jobs)
    , m_PasteFolder(std::move(pasteFolder))
    , m_Clipboard(std::move(clipboard))
    , m_Status(std::move(status))
{
    ShowItems();
}

PromptFileTray::~PromptFileTray()
{
    for (const Entry& entry : m_Entries)
        DeletePastedFile(entry);
    for (const Entry& entry : m_SentPastes)
        DeletePastedFile(entry);
}

void PromptFileTray::Add(std::span<const std::filesystem::path> paths)
{
    auto batch = std::make_shared<Batch>();
    std::vector<std::pair<std::filesystem::path, std::size_t>> reads;
    for (const std::filesystem::path& path : paths)
    {
        const bool present = std::any_of(m_Entries.begin(), m_Entries.end(),
                                         [&path](const Entry& entry) { return entry.Path == path; });
        if (present)
            continue;
        if (m_Entries.size() >= PromptFiles::kMaxFiles)
        {
            batch->Refusals.push_back(PathUtf8(path.filename()) + " was not added: a prompt carries at most " +
                                      std::to_string(PromptFiles::kMaxFiles) + " files");
            continue;
        }
        m_Entries.push_back({path, std::nullopt, false});
        const std::size_t slot = batch->Refusals.size();
        batch->Refusals.emplace_back();
        ++batch->Pending;
        reads.emplace_back(path, slot);
    }
    // Instantiate the staged chip layout before image jobs occupy the pool: its first load
    // can need an asset job, and must not wait behind a large image decode on the UI thread.
    ShowItems();
    for (const auto& [path, slot] : reads)
        StartRead(path, [path]() { return PromptFiles::Load(path); }, batch, slot);
    ShowRefusals(*batch);
}

bool PromptFileTray::PasteImage()
{
    if (!m_Clipboard)
        return false;
    Platform::ClipboardImage image = m_Clipboard(PromptFiles::kMaxClipboardImageBytes);
    if (image.Status == Platform::ClipboardImageStatus::None)
        return false;
    if (image.Status != Platform::ClipboardImageStatus::Image)
    {
        m_Status(ClipboardRefusal(image.Status));
        return true;
    }
    const std::string name = "Pasted image " + std::to_string(m_PastedImages + 1) + ".png";
    if (m_Entries.size() >= PromptFiles::kMaxFiles)
    {
        m_Status(name + " was not added: a prompt carries at most " + std::to_string(PromptFiles::kMaxFiles) +
                 " files");
        return true;
    }
    ++m_PastedImages;
    const std::filesystem::path path = m_PasteFolder / std::to_string(++s_PastedFiles) / name;
    m_Entries.push_back({path, std::nullopt, true});
    auto batch = std::make_shared<Batch>();
    batch->Refusals.emplace_back();
    batch->Pending = 1;
    ShowItems();
    auto file = std::make_shared<std::vector<uint8_t>>(std::move(image.File));
    StartRead(path, [path, file]() { return PromptFiles::FromClipboard(path, *file); }, batch, 0);
    return true;
}

void PromptFileTray::Pick()
{
    const std::vector<std::filesystem::path> paths =
        Platform::SelectFiles(Editor::GetCurrentEditorProjectPaths().projectRoot, "All Files", "*.*");
    Add(paths);
}

std::vector<PromptFile> PromptFileTray::Files() const
{
    std::vector<PromptFile> files;
    for (const Entry& entry : m_Entries)
        if (entry.File)
            files.push_back(*entry.File);
    return files;
}

bool PromptFileTray::IsLoading() const
{
    return std::any_of(m_Entries.begin(), m_Entries.end(), [](const Entry& entry) { return !entry.File; });
}

void PromptFileTray::Clear()
{
    if (m_Entries.empty())
        return;
    for (Entry& entry : m_Entries)
        if (entry.Pasted)
            m_SentPastes.push_back(std::move(entry));
    m_Entries.clear();
    ShowItems();
}

void PromptFileTray::StartRead(const std::filesystem::path& path, std::function<PromptFileLoad()> read,
                               std::shared_ptr<Batch> batch, std::size_t slot)
{
    m_Jobs.EnqueueWork(
        [this, path, read = std::move(read), post = m_Items.GetPostHandle(), batch = std::move(batch), slot,
         alive = std::weak_ptr<int>(m_Alive)]()
        {
            auto load = std::make_shared<PromptFileLoad>(read());
            post.Post([this, path, load, batch, slot, alive]()
            {
                if (!alive.expired())
                    Finish(path, std::move(*load), *batch, slot);
            });
        },
        JobSystem::JobPriority::Background);
}

void PromptFileTray::Finish(const std::filesystem::path& path, PromptFileLoad load, Batch& batch, std::size_t slot)
{
    --batch.Pending;
    // A file removed while it was being read has no entry left, and its result is dropped.
    const auto entry = std::find_if(m_Entries.begin(), m_Entries.end(),
                                    [&path](const Entry& candidate) { return candidate.Path == path && !candidate.File; });
    if (entry != m_Entries.end())
    {
        if (load.File)
            entry->File = std::move(load.File);
        else
        {
            DeletePastedFile(*entry);
            m_Entries.erase(entry);
        }
        ShowItems();
        batch.Refusals[slot] = std::move(load.Refusal);
    }
    ShowRefusals(batch);
}

void PromptFileTray::ShowRefusals(const Batch& batch)
{
    if (batch.Pending != 0)
        return;
    std::string refusals;
    for (const std::string& refusal : batch.Refusals)
        if (!refusal.empty())
            refusals += (refusals.empty() ? "" : "; ") + refusal;
    if (!refusals.empty())
        m_Status(refusals);
}

void PromptFileTray::Remove(const std::filesystem::path& path)
{
    std::erase_if(m_Entries, [&path](const Entry& entry) {
        if (entry.Path != path)
            return false;
        DeletePastedFile(entry);
        return true;
    });
    ShowItems();
}

void PromptFileTray::DeletePastedFile(const Entry& entry)
{
    if (!entry.Pasted)
        return;
    // The file's folder is the tray's own: one numbered folder for each paste.
    std::error_code error;
    std::filesystem::remove_all(entry.Path.parent_path(), error);
}

void PromptFileTray::ShowItems()
{
    m_Items.RemoveAllChildren();
    if (m_Entries.empty())
        m_Strip.AddClass("hidden");
    else
        m_Strip.RemoveClass("hidden");
    UIManager* ui = m_Items.GetOwnerManager();
    if (!ui)
        return;
    for (std::size_t index = 0; index < m_Entries.size(); ++index)
    {
        const Entry& entry = m_Entries[index];
        // The items are rebuilt after the click, not in it: the click runs on the button it removes.
        auto item = std::make_unique<PromptFileItem>(
            index, [this, path = entry.Path]() { m_Items.PostSafeAction([this, path]() { Remove(path); }); });
        if (!item->Build(*ui))
            return;
        item->Show(entry.Path, entry.File);
        m_Items.AddChild(std::move(item));
    }
}

} // namespace GameEngine
