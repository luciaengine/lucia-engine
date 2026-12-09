#pragma once

#include "PromptFiles.h"

#include "Platform/Clipboard.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace JobSystem
{
class WorkStealingThreadPool;
}

namespace GameEngine
{

class UIElement;

/// The files picked for the next prompt and the strip above the prompt input that shows them:
/// the + button, a drop and a paste of an image add files, an item's x removes its file, and a
/// sent prompt takes them all. Each file is read (PromptFiles::Load, which can decode and scale a large image) on
/// a background job; its item shows "loading" until the read lands on the UI thread, then the
/// file's name and, for an image, its thumbnail.
class PromptFileTray
{
public:
    /// Reads the image on the clipboard, at most `maxBytes` of it: Platform::ReadClipboardImage in the
    /// panel, a stand-in in tests.
    using ReadClipboardImage = std::function<Platform::ClipboardImage(std::size_t maxBytes)>;

    /// `strip` is hidden while the tray is empty; `items` holds one item per file and posts the
    /// reads' results back to the UI thread. `jobs` runs the reads. `pasteFolder` takes the PNG
    /// file of each pasted image, which `clipboard` reads. `status` shows why a picked file was
    /// not added.
    PromptFileTray(UIElement& strip, UIElement& items, JobSystem::WorkStealingThreadPool& jobs,
                   std::filesystem::path pasteFolder, ReadClipboardImage clipboard,
                   std::function<void(const std::string&)> status);
    /// Deletes the files of the pasted images still in the tray.
    ~PromptFileTray();

    /// Starts reading each path that is not in the tray yet. A path past PromptFiles::kMaxFiles
    /// and every read that is refused are named in the status line, joined in one message once
    /// the call's reads have all landed.
    void Add(std::span<const std::filesystem::path> paths);

    /// Opens the file dialog in the project folder and adds the files the user picks.
    void Pick();

    /// Adds the image on the clipboard as "Pasted image N.png": a job writes it as a PNG file in
    /// the paste folder and reads that file as a picked file is read (PromptFiles::FromClipboard).
    /// Shows why when it cannot. False when the clipboard holds no image, so that the paste does
    /// what it does without one.
    bool PasteImage();

    /// The files read so far, in the order they were added.
    std::vector<PromptFile> Files() const;

    /// A file is still being read; the prompt waits for it.
    bool IsLoading() const;

    /// Empties the tray after the prompt that carried its files was sent. The files of pasted
    /// images stay until the tray is destroyed: a turn that waits its turn sends them by path.
    void Clear();

private:
    /// One file in the tray: being read while File is empty. A pasted image's Path is the PNG
    /// file the tray writes, which it deletes when the entry leaves before a send.
    struct Entry
    {
        std::filesystem::path Path;
        std::optional<PromptFile> File;
        bool Pasted = false;
    };

    /// The refusals of one Add call, in the order of its paths, shown together once its last
    /// read lands. A read's slot stays empty when it is not refused.
    struct Batch
    {
        std::vector<std::string> Refusals;
        std::size_t Pending = 0;
    };

    /// Runs `read` for `path` on a job and posts its result to Finish.
    void StartRead(const std::filesystem::path& path, std::function<PromptFileLoad()> read,
                   std::shared_ptr<Batch> batch, std::size_t slot);
    void Finish(const std::filesystem::path& path, PromptFileLoad load, Batch& batch, std::size_t slot);
    static void DeletePastedFile(const Entry& entry);
    void ShowRefusals(const Batch& batch);
    void Remove(const std::filesystem::path& path);
    void ShowItems();

    UIElement& m_Strip;
    UIElement& m_Items;
    JobSystem::WorkStealingThreadPool& m_Jobs;
    std::filesystem::path m_PasteFolder;
    ReadClipboardImage m_Clipboard;
    std::function<void(const std::string&)> m_Status;
    std::vector<Entry> m_Entries;
    /// The pasted images of sent prompts, deleted with the tray.
    std::vector<Entry> m_SentPastes;
    /// The images pasted into this tray so far: the N of the next one's name is one more.
    uint32_t m_PastedImages = 0;
    /// Expires with the tray, so a read that lands after it is gone is dropped.
    std::shared_ptr<int> m_Alive = std::make_shared<int>(0);
};

} // namespace GameEngine
