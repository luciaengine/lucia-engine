#include "PromptFiles/PromptFileStrip.h"

#include "PromptFiles/PromptFileItem.h"
#include "PromptFiles/PromptFiles.h"
#include "Providers/IAgentProvider.h"

#include "Image/Decode.h"
#include "Image/Encode.h"
#include "Image/Resample.h"
#include "JobSystem/WorkStealingThreadPool.h"
#include "Logger/Logger.h"
#include "Thumbnails/TextureThumbnailHandler.h"
#include "Types/FormatNumber.h"
#include "Types/PathUtils.h"
#include "UI/Controls/ScrollView.h"
#include "UI/Registration/ElementRegistration.h"
#include "UI/StyleProperties.h"
#include "UI/UIManager.h"
#include "UI/UiPostHandle.h"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <system_error>
#include <utility>

namespace GameEngine
{
namespace
{
constexpr const char* kHiddenClass = "hidden";
constexpr const char* kDropFrameClass = "prompt-file-strip-drop-allowed";
// Every refusal is whole sentences, so a space separates two of them on the status line.
constexpr const char* kRefusalSeparator = " ";
// The detail line of a folder at the top of the project.
constexpr const char* kInTheProject = "In the project";
// The scroller shows at most this many whole rows of items, so that many files never push the
// conversation out of the panel.
constexpr int kShownRows = 3;
// ScrollView hides its vertical scroll bar while either viewport extent is at most this threshold.
constexpr float kMinVisibleExtentPx = 1.0f;

auto s_PromptFileStripRegistration = UIRegistration::RegisterWithFactory<PromptFileStrip>(
    "PromptFileStrip", []() { return std::make_unique<PromptFileStrip>(); });

// What a folder's item shows under its name: the folder it is in, in the project, which tells two
// folders of one name apart. Whole: the item's sheet cuts a long one in its middle to the width it has.
std::string FolderDetail(std::string_view blockPath)
{
    const std::size_t separator = blockPath.rfind('/');
    if (separator == std::string_view::npos)
        return kInTheProject;
    return std::string(blockPath.substr(0, separator));
}

// What the item of a file shows under its name. An image's item shows the picture itself, so its line
// gives the size without the word.
std::string ItemDetail(const std::optional<PromptFile>& file)
{
    if (!file)
        return "Reading...";
    switch (file->Kind)
    {
    case PromptFileKind::Text: return "Text, " + FormatByteSize(file->Bytes.size());
    case PromptFileKind::Folder: return FolderDetail(file->BlockPath);
    case PromptFileKind::Image: break;
    }
    if (!file->FrameTimesMs.empty())
        return "Video · 6 frames · no audio";
    return std::to_string(file->Width) + " x " + std::to_string(file->Height) + ", " +
           FormatByteSize(file->Bytes.size());
}

// Why a paste adds no image although the clipboard holds no text, with the fix.
std::string ClipboardRefusal(Platform::ClipboardImageStatus status)
{
    switch (status)
    {
    case Platform::ClipboardImageStatus::NotSupported:
        return "The clipboard holds no text, and the editor pastes images only on Windows. Save the image as a "
               "file, then add it with + or drag it onto the prompt.";
    case Platform::ClipboardImageStatus::TooLarge:
        return "The image on the clipboard is larger than " + FormatByteSize(PromptFiles::kMaxClipboardImageBytes) +
               ", the most a paste reads. Copy a smaller image, then paste it again.";
    case Platform::ClipboardImageStatus::Unreadable:
        return "The clipboard holds an image in a form the editor does not read. Save it as a PNG or JPEG file, "
               "then add it with +.";
    case Platform::ClipboardImageStatus::None:
    case Platform::ClipboardImageStatus::Image: break;
    }
    return {};
}

// The number in the name of the next picture file of a pasted image, unique in this process, so that two
// strips that share a paste folder never write one file.
std::atomic<uint64_t> s_PictureFiles{0};

// Writes the picture of `image`, a pasted image, to `path`: a PNG at most kThumbLongEdge pixels on its long
// side, which the thumbnail service shows as it is, with no copy of its own. Call it off the UI thread.
void WritePictureFile(const std::filesystem::path& path, const PromptFile& image)
{
    const std::span<const uint8_t> bytes(reinterpret_cast<const uint8_t*>(image.Bytes.data()), image.Bytes.size());
    Image::Image8 picture = Image::Decode8(bytes, image.Name, Image::DecodeChannels::Rgba);
    const auto longEdge = static_cast<uint32_t>(TextureThumbnailHandler::kThumbLongEdge);
    if (picture.Valid && std::max(picture.Width, picture.Height) > longEdge)
        picture = Image::ResampleToLongEdge(picture.Pixels, picture.Width, picture.Height, longEdge,
                                               Image::ResampleColorSpace::Srgb);
    std::error_code error;
    std::filesystem::create_directories(path.parent_path(), error);
    if (!picture.Valid || !Image::WritePngFile(path, picture.Pixels, picture.Width, picture.Height))
        Logger::Log::Warning("AI Assistant: the picture of a pasted image could not be written to {}; its item "
                             "shows the image icon.",
                             PathToUtf8(path));
}

void DeletePictureFile(const std::filesystem::path& path)
{
    std::error_code error;
    std::filesystem::remove(path, error);
}
} // namespace

PromptFileStrip::PromptFileStrip()
{
    SetFocusable(false);
}

PromptFileStrip::~PromptFileStrip()
{
    DeletePastedFiles(m_Entries);
}

void PromptFileStrip::Bind(ScrollView& scroll, JobSystem::WorkStealingThreadPool& jobs,
                           std::filesystem::path projectRoot, std::filesystem::path pasteFolder, PickFiles pick,
                           ReadClipboardImage clipboard, ShowStatus status)
{
    // A ScrollView fills its parent by default; this one takes the height of its content.
    scroll.Style().Set(Style::FlexGrow, 0.0f).Set(Style::FlexShrink, 0.0f);
    m_Scroll = &scroll;
    m_Jobs = &jobs;
    m_ProjectRoot = std::move(projectRoot);
    m_PasteFolder = std::move(pasteFolder);
    m_Pick = std::move(pick);
    m_Clipboard = std::move(clipboard);
    m_Status = std::move(status);
    ShowItems();
}

void PromptFileStrip::Add(std::span<const std::filesystem::path> paths)
{
    if (!m_Jobs)
        return;
    if (!IsLoading())
        m_Refusals.clear();
    std::string refusals;
    for (const std::filesystem::path& picked : paths)
    {
        const std::filesystem::path path = picked.lexically_normal();
        const std::optional<std::string> name = PromptFiles::NameOf(path);
        const std::string refusal = AddRefusal(path, name);
        if (!refusal.empty())
        {
            refusals += (refusals.empty() ? "" : kRefusalSeparator) + refusal;
            continue;
        }
        m_Entries.push_back({path, *name, std::nullopt, false});
        StartRead(path);
        m_ScrollToNewest = true;
        m_FollowedScrollY.reset();
    }
    ShowItems();
    if (!refusals.empty())
        Report(refusals);
}

void PromptFileStrip::Pick()
{
    if (!m_Pick)
        return;
    const std::vector<std::filesystem::path> paths = m_Pick();
    Add(paths);
}

bool PromptFileStrip::PasteImage()
{
    if (!m_Jobs || !m_Clipboard)
        return false;
    Platform::ClipboardImage image = m_Clipboard(PromptFiles::kMaxClipboardImageBytes);
    if (image.Status == Platform::ClipboardImageStatus::None)
        return false;
    if (!IsLoading())
        m_Refusals.clear();
    if (image.Status != Platform::ClipboardImageStatus::Image)
    {
        Report(ClipboardRefusal(image.Status));
        return true;
    }
    const std::string name = "Pasted image " + std::to_string(m_PastedImages + 1) + ".png";
    if (const std::string refusal = CountRefusal(name); !refusal.empty())
    {
        Report(refusal);
        return true;
    }
    ++m_PastedImages;
    AddPicture(name, std::make_shared<const std::vector<uint8_t>>(std::move(image.File)), false);
    return true;
}

bool PromptFileStrip::AddRoomPreview(std::shared_ptr<const std::vector<uint8_t>> image)
{
    if (!m_Jobs || !image)
        return false;
    if (!IsLoading())
        m_Refusals.clear();
    const auto name = "Guest reference " + std::to_string(m_RoomImages + 1) + ".png";
    if (const auto refusal = CountRefusal(name); !refusal.empty())
    {
        Report(refusal);
        return false;
    }
    ++m_RoomImages;
    AddPicture(name, std::move(image), true);
    return true;
}

std::vector<PromptFile> PromptFileStrip::Files() const
{
    std::vector<PromptFile> files;
    for (const Entry& entry : m_Entries)
        if (entry.File)
            files.push_back(*entry.File);
    return files;
}

bool PromptFileStrip::IsLoading() const
{
    return m_Marking || std::any_of(m_Entries.begin(), m_Entries.end(), [](const Entry& entry) { return !entry.File; });
}

void PromptFileStrip::FollowConnection(const ProviderCapabilities& capabilities)
{
    if (capabilities.SendsImages == m_Connection.SendsImages &&
        capabilities.OpensProjectImages == m_Connection.OpensProjectImages &&
        capabilities.ReadsProjectFiles == m_Connection.ReadsProjectFiles &&
        capabilities.RequiresProjectImages == m_Connection.RequiresProjectImages &&
        capabilities.MaxImages == m_Connection.MaxImages)
        return;
    m_Connection = capabilities;
    ShowItems();
}

std::string PromptFileStrip::SendRefusal() const
{
    if (IsLoading())
        return "Wait until the files are read, then send again";
    if (auto refusal = PromptFiles::PictureCountRefusal(CountRead(PromptFileKind::Image), m_Connection);
        !refusal.empty())
        return refusal;
    for (const Entry& entry : m_Entries)
        if (entry.File && entry.File->Kind == PromptFileKind::Image)
            if (std::string refusal = PromptFiles::ImageRefusal(*entry.File, m_Connection); !refusal.empty())
                return refusal;
    return PromptFiles::FoldersSendRefusal(CountRead(PromptFileKind::Folder), m_Connection.ReadsProjectFiles);
}

bool PromptFileStrip::Restore(std::vector<PromptFile> files)
{
    if (!m_Jobs || !Empty() || files.size() > PromptFiles::kMaxFiles)
        return false;
    size_t imageBytes = 0;
    size_t textBytes = 0;
    for (auto& file : files)
    {
        if (file.Kind == PromptFileKind::Folder)
            continue;
        auto& bytes = file.Kind == PromptFileKind::Image ? imageBytes : textBytes;
        if (const auto refusal = PromptFiles::JoinRefusal(bytes, file); !refusal.empty())
        {
            Report(refusal);
            return false;
        }
        bytes += file.Bytes.size();
        // Archived bytes are independent of any file now at the old path.
        // Never allow a path-only provider to substitute newer artwork.
        file.InProject = false;
        file.BlockPath = file.Name;
    }
    m_Refusals.clear();
    for (auto& file : files)
    {
        const auto id = std::to_string(++s_PictureFiles);
        const auto name = file.Name;
        if (file.Kind != PromptFileKind::Image)
        {
            m_Entries.push_back({m_PasteFolder / ("reference-" + id), name, std::move(file), false});
            continue;
        }
        const auto path = m_PasteFolder / ("pasted-image-" + id + ".png");
        m_Entries.push_back({path, name, std::move(file), true});
        // Only the thumbnail is asynchronous. All files join the draft
        // together even if the user switches provider in the meantime.
        m_Jobs->EnqueueWork(
            [path, saved = *m_Entries.back().File, post = GetPostHandle(), this] {
                WritePictureFile(path, saved);
                if (!post.Post([this, path] {
                        if (std::ranges::find(m_Entries, path, &Entry::Path) == m_Entries.end())
                            DeletePictureFile(path);
                        else
                            ShowItems();
                    }))
                    DeletePictureFile(path);
            }, JobSystem::JobPriority::Background);
    }
    m_ScrollToNewest = true;
    m_FollowedScrollY.reset();
    ShowItems();
    return true;
}

void PromptFileStrip::Clear()
{
    ++m_MarkRevision;
    m_Marking = false;
    DeletePastedFiles(m_Entries);
    m_Entries.clear();
    m_Refusals.clear();
    StopFollowingNewest();
    if (m_Scroll && m_ScrollerCap)
    {
        m_ScrollerCap.reset();
        m_Scroll->Style().Reset(Style::MaxHeight);
    }
    ShowItems();
}

void PromptFileStrip::ShowDropFrame(bool shown)
{
    if (shown)
        AddClass(kDropFrameClass);
    else
        RemoveClass(kDropFrameClass);
}

void PromptFileStrip::OnPostLayout()
{
    UIElement::OnPostLayout();
    if (!m_Scroll)
        return;
    const bool capChanged = CapScrollerAtWholeRows();
    if (!m_ScrollToNewest)
        return;
    // A scroll since the last layout is the user's: the strip stops at the place the user chose.
    if (m_FollowedScrollY && m_Scroll->GetScrollY() != *m_FollowedScrollY)
    {
        StopFollowingNewest();
        return;
    }
    // Target the strip's live end rather than GetContentHeight(), which keeps a taller prior extent
    // until ScrollView::OnPostLayout runs later in post-order.
    const float height = GetLayoutHeight();
    const float viewport = m_Scroll->GetViewportHeight();
    m_Scroll->SetScrollY(std::max(0.0f, height - viewport));
    // ScrollView::OnPostLayout runs later in post-order and may show or hide the vertical scroll bar,
    // changing the strip's width and row wrapping. Stop following once the cap, bar and reads settle.
    const UIElement* bar = m_Scroll->GetVerticalScrollbar();
    const bool barVisible = bar && bar->GetResolvedStyle().Layout.DisplayMode != DisplayMode::None;
    const bool expectBar = m_ScrollerCap.has_value() && m_Scroll->GetViewportWidth() > kMinVisibleExtentPx &&
                           viewport > kMinVisibleExtentPx;
    if (!IsLoading() && !capChanged && expectBar == barVisible)
    {
        StopFollowingNewest();
        return;
    }
    m_FollowedScrollY = m_Scroll->GetScrollY();
}

// The scroller's largest height is kShownRows whole rows at the items' current size, with the strip's
// inset under its last row (padding and border, which the drop frame changes) and the scroller's top
// line, so that a scrolled strip shows no part of a row above or below. The items wrap, so a row starts
// where an item's top is at or under the bottom of the row before.
bool PromptFileStrip::CapScrollerAtWholeRows()
{
    int rows = 0;
    float rowBottom = 0.0f;
    float shownBottom = 0.0f;
    for (const auto& child : GetChildren())
    {
        const float top = child->GetLayoutY();
        const float bottom = top + child->GetLayoutHeight();
        if (rows > 0 && top < rowBottom)
        {
            rowBottom = std::max(rowBottom, bottom);
            continue;
        }
        if (rows == kShownRows)
            shownBottom = rowBottom;
        ++rows;
        rowBottom = bottom;
    }
    std::optional<float> cap;
    if (rows > kShownRows)
    {
        const float insetUnder = GetLayoutY() + GetLayoutHeight() - rowBottom;
        const float topLine = m_Scroll->GetClipViewport()->GetLayoutY() - m_Scroll->GetLayoutY();
        cap = shownBottom - GetLayoutY() + insetUnder + topLine;
    }
    if (cap == m_ScrollerCap)
        return false;
    m_ScrollerCap = cap;
    if (cap)
        m_Scroll->Style().Set(Style::MaxHeight, StyleLength::Px(*cap));
    else
        m_Scroll->Style().Reset(Style::MaxHeight);
    return true;
}

void PromptFileStrip::StopFollowingNewest()
{
    m_ScrollToNewest = false;
    m_FollowedScrollY.reset();
}

std::string PromptFileStrip::AddRefusal(const std::filesystem::path& path,
                                        const std::optional<std::string>& name) const
{
    if (!name)
        return PromptFiles::NameRefusal();
    const bool present =
        std::any_of(m_Entries.begin(), m_Entries.end(), [&path](const Entry& entry) { return entry.Path == path; });
    if (present)
        return *name + " is in the prompt already.";
    return CountRefusal(*name);
}

std::string PromptFileStrip::CountRefusal(const std::string& name) const
{
    if (m_Entries.size() >= PromptFiles::kMaxFiles)
        return name + " was not added: a prompt holds at most " + std::to_string(PromptFiles::kMaxFiles) +
               " files and folders. Remove one, then add it again.";
    return {};
}

void PromptFileStrip::StartRead(const std::filesystem::path& path)
{
    // The posted result runs only while this strip exists (UiPostHandle).
    m_Jobs->EnqueueWork(
        [path, projectRoot = m_ProjectRoot, post = GetPostHandle(), this]()
        {
            auto load = std::make_shared<PromptFileLoad>(PromptFiles::Load(path, projectRoot));
            post.Post([this, path, load]() { Finish(path, std::move(*load), false); });
        },
        JobSystem::JobPriority::Background);
}

void PromptFileStrip::AddPicture(std::string name, std::shared_ptr<const std::vector<uint8_t>> bytes, bool fromRoom)
{
    const std::filesystem::path path = m_PasteFolder / ("pasted-image-" + std::to_string(++s_PictureFiles) + ".png");
    m_Entries.push_back({path, name, std::nullopt, true});
    m_ScrollToNewest = true;
    m_FollowedScrollY.reset();
    ShowItems();
    // Decode away from the editor thread. Only the local thumbnail needs a path.
    m_Jobs->EnqueueWork(
        [path, name = std::move(name), bytes = std::move(bytes), fromRoom, post = GetPostHandle(), this]()
        {
            auto load = std::make_shared<PromptFileLoad>(fromRoom ? PromptFiles::FromRoomPreview(name, *bytes)
                                                                  : PromptFiles::FromClipboard(name, *bytes));
            if (load->File)
                WritePictureFile(path, *load->File);
            post.Post([this, path, load]() { Finish(path, std::move(*load), true); });
        },
        JobSystem::JobPriority::Background);
}

// Replace the draft entry only after the new image is ready. A canceled or
// rejected edit leaves the previous attachment intact, including a video sheet.
void PromptFileStrip::PublishPicture(uint64_t revision, const std::filesystem::path& original, PromptFileLoad load)
{
    if (m_MarkRevision != revision || !m_Marking)
        return;
    m_Marking = false;
    if (!load.File)
    {
        if (!load.Refusal.empty())
            Report(load.Refusal);
        return;
    }
    auto entry = std::ranges::find(m_Entries, original, &Entry::Path);
    if (!original.empty() && (entry == m_Entries.end() || !entry->File))
        return;

    const size_t oldBytes = original.empty() ? 0 : entry->File->Bytes.size();
    auto refusal = original.empty() ? CountRefusal(load.File->Name) : std::string{};
    if (refusal.empty())
        refusal = PromptFiles::JoinRefusal(ReadBytes(PromptFileKind::Image) - oldBytes, *load.File);
    if (refusal.empty() && m_Connection.SendsImages)
        refusal = PromptFiles::ImageRefusal(*load.File, m_Connection);
    if (!refusal.empty())
        return Report(refusal);

    const auto path = m_PasteFolder / ("pasted-image-" + std::to_string(++s_PictureFiles) + ".png");
    const auto name = load.File->Name;
    if (original.empty())
    {
        m_Entries.push_back({path, name, std::nullopt, true});
        m_ScrollToNewest = true;
        m_FollowedScrollY.reset();
    }
    else
    {
        DeletePastedFiles({&*entry, 1});
        *entry = {path, name, std::nullopt, true};
    }
    ShowItems();
    m_Jobs->EnqueueWork(
        [path, result = std::make_shared<PromptFileLoad>(std::move(load)), post = GetPostHandle(), this] {
            WritePictureFile(path, *result->File);
            if (!post.Post([this, path, result] { Finish(path, std::move(*result), true); }))
                DeletePictureFile(path);
        }, JobSystem::JobPriority::Background);
}

void PromptFileStrip::Finish(const std::filesystem::path& path, PromptFileLoad load, bool pasted)
{
    // A file removed while it was read has no entry left, and its result is dropped.
    const auto entry = std::find_if(m_Entries.begin(), m_Entries.end(),
                                    [&path](const Entry& candidate) { return candidate.Path == path; });
    if (entry == m_Entries.end() || entry->File)
    {
        if (pasted)
            DeletePictureFile(path);
        return;
    }
    std::string refusal = std::move(load.Refusal);
    if (load.File)
    {
        refusal = PromptFiles::JoinRefusal(ReadBytes(load.File->Kind), *load.File);
        // An image the followed connection cannot take is refused at once; a connection that sends no
        // images refuses the prompt when it is sent, so an image can wait for another connection.
        if (refusal.empty() && load.File->Kind == PromptFileKind::Image && m_Connection.SendsImages)
            refusal = PromptFiles::ImageRefusal(*load.File, m_Connection);
        if (refusal.empty())
            entry->File = std::move(load.File);
    }
    if (!refusal.empty())
    {
        DeletePastedFiles({&*entry, 1});
        m_Entries.erase(entry);
    }
    ShowItems();
    if (!refusal.empty())
        Report(refusal);
}

std::size_t PromptFileStrip::ReadBytes(PromptFileKind kind) const
{
    std::size_t total = 0;
    for (const Entry& entry : m_Entries)
        if (entry.File && entry.File->Kind == kind)
            total += entry.File->Bytes.size();
    return total;
}

std::size_t PromptFileStrip::CountRead(PromptFileKind kind) const
{
    return static_cast<std::size_t>(std::count_if(m_Entries.begin(), m_Entries.end(), [kind](const Entry& entry)
                                                  { return entry.File && entry.File->Kind == kind; }));
}

PromptFileItemLook PromptFileStrip::LookOf(const Entry& entry) const
{
    PromptFileItemLook look;
    look.Name = entry.Name;
    look.Detail = ItemDetail(entry.File);
    look.Source = entry.Path;
    if (!entry.File)
        return look;
    look.Kind = entry.File->Kind;
    if (entry.File->Kind != PromptFileKind::Folder)
        return look;
    look.Path = entry.File->BlockPath;
    look.Warning = PromptFiles::FoldersSendRefusal(1, m_Connection.ReadsProjectFiles);
    return look;
}

void PromptFileStrip::Remove(const std::filesystem::path& path)
{
    const auto entry = std::find_if(m_Entries.begin(), m_Entries.end(),
                                    [&path](const Entry& candidate) { return candidate.Path == path; });
    if (entry != m_Entries.end())
    {
        DeletePastedFiles({&*entry, 1});
        m_Entries.erase(entry);
    }
    ShowItems();
}

void PromptFileStrip::DeletePastedFiles(std::span<const Entry> entries)
{
    for (const Entry& entry : entries)
        if (entry.Pasted)
            DeletePictureFile(entry.Path);
}

void PromptFileStrip::ShowItems()
{
    RemoveAllChildren();
    if (m_Scroll)
    {
        if (m_Entries.empty())
            m_Scroll->AddClass(kHiddenClass);
        else
            m_Scroll->RemoveClass(kHiddenClass);
    }
    UIManager* ui = GetOwnerManager();
    if (!ui)
        return;
    for (const Entry& entry : m_Entries)
    {
        // The removal waits until the click that asks for it is handled: it destroys the item
        // that holds the button.
        auto remove = [this, path = entry.Path]() { PostSafeAction([this, path]() { Remove(path); }); };
        auto mark = [this, path = entry.Path]() {
            PostSafeAction([this, path] {
                const auto it = std::ranges::find(m_Entries, path, &Entry::Path);
                if (it != m_Entries.end() && it->File)
                    MarkPicture(path, *it->File);
            });
        };
        auto item = std::make_unique<PromptFileItem>(LookOf(entry), std::move(remove), std::move(mark));
        if (!item->Build(*ui))
            return;
        PromptFileItem& added = *item;
        AddChild(std::move(item));
        added.RequestThumbnail();
    }
}

void PromptFileStrip::Report(const std::string& refusal)
{
    m_Refusals += (m_Refusals.empty() ? "" : kRefusalSeparator) + refusal;
    if (m_Status)
        m_Status(m_Refusals);
}

} // namespace GameEngine
