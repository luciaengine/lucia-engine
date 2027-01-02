#include "LucAiGraphNode.h"

#include "BoardAudioMedia.h"
#include "SubtitleTrack.h"
#include "Panels/VideoPlayerModal.h"
#include "Panels/LucAiCanvas/Generation/CanvasImageGenerator.h"
#include "Panels/LucAiCanvas/CanvasWorkflow/CanvasWorkflow.h"
#include "Editor/Assets/EditorAssetActions.h"
#include "Graph/GraphNode/GraphNodeMetrics.h"
#include "Graph/GraphPort/GraphPortDropSlot.h"
#include "Image/ImageHeader.h"
#include "Input/KeyCodes.h"
#include "Platform/SystemMetrics.h"
#include "Types/FlatMap.h"
#include "Types/PathUtils.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/Dropdown.h"
#include "UI/Controls/Checkbox.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/ScrollView.h"
#include "UI/Controls/TextArea.h"
#include "UI/Layout/ElementOverrideHelpers.h"

#include <algorithm>
#include <chrono>
#include <mutex>
#include <utility>

namespace GameEngine::Editor::LucAi
{
namespace
{
constexpr float kPreviewAspect = 16.0f / 9.0f;
constexpr float kResizeFooterHeight = 16.0f;
constexpr float kResolutionLabelHeight = 18.0f;
constexpr float kVideoControlBarHeight = 32.0f;
constexpr float kReferenceDropZoneHeight = 120.0f;
constexpr float kTakeRowHeight = 42.0f;
constexpr size_t kTakesPerRow = 4;

float TakeStripHeight(size_t count)
{
    return static_cast<float>((count + kTakesPerRow - 1) / kTakesPerRow) * kTakeRowHeight;
}

void LoadThumbnailOnAttach(UIElement& element, const std::filesystem::path& file, int size)
{
    if (file.empty())
        return;
    element.RegisterEventHandler(kEventAttachedToPanel, [target = &element, file, size](UIEvent&) {
        if (const auto& show = GetEditorAssetActions().ShowThumbnail)
            show(*target, file, size);
    });
}
} // namespace

LucAiGraphNode::LucAiGraphNode(BoardLayout layout, std::filesystem::path projectRoot, NodeEdit editPrompt, NodeEdit editUpscale, NodeEdit selectTake, NodeEdit checkTake,
                               NodeAction generateTake, NodeAction chooseReference, TextResize resizeText, OpenFullscreen openFullscreen,
                               QueryRunState queryRunState, RunControl pauseRun, RunControl stopRun, PlayInlineVideo playInlineVideo,
                               MediaContextMenu mediaContextMenu, NodeEdit setSubtitleLang)
    : m_Layout(layout), m_ProjectRoot(std::move(projectRoot)), m_EditPrompt(std::move(editPrompt)),
      m_EditUpscale(std::move(editUpscale)), m_SelectTake(std::move(selectTake)), m_CheckTake(std::move(checkTake)),
      m_GenerateTake(std::move(generateTake)), m_ChooseReference(std::move(chooseReference)), m_ResizeText(std::move(resizeText)),
      m_OpenFullscreen(std::move(openFullscreen)), m_PlayInlineVideo(std::move(playInlineVideo)),
      m_MediaContextMenu(std::move(mediaContextMenu)), m_SetSubtitleLang(std::move(setSubtitleLang)),
      m_QueryRunState(std::move(queryRunState)), m_PauseRun(std::move(pauseRun)), m_StopRun(std::move(stopRun))
{
}

void LucAiGraphNode::Reset()
{
    GraphPortedNode::Reset();
    m_Resizing = false;
    if (m_ResizeGrip)
        UI::Layout::SetElementHidden(*m_ResizeGrip, true);
    m_PreviewNodeId.clear();
    m_MediaFiles.clear();
    m_ResolutionLabel.clear();
    m_SubtitleLang.clear();
    m_AudioPath.clear();
    m_AudioIsVideo = false;
    m_AudioWaveformLoaded = false;
    m_AudioWaveform = {};
    m_AudioBarHost = {};
    m_AudioPlayIcon = {};
    m_AudioTimeLabel = {};
    m_RunState = {};
    m_HasSlotLayout = false;
    m_SlotTopPct = 0.0f;
    m_SlotLeftPct = 0.0f;
    m_SlotWidthPct = 0.0f;
    m_SlotHeightPct = 0.0f;
    m_OverviewHiddenElements.clear();
}

void LucAiGraphNode::SetOverviewMode(bool overview)
{
    if (m_OverviewMode == overview)
        return;
    m_OverviewMode = overview;
    for (auto& ref : m_OverviewHiddenElements)
    {
        if (auto* el = ref.Get())
        {
            if (overview)
                el->AddClass("lucai-overview-hidden");
            else
                el->RemoveClass("lucai-overview-hidden");
        }
    }
}

bool LucAiGraphNode::DrawsInlinePortEditors(const Graph::Node&) const
{
    return false;
}

float LucAiGraphNode::ReservedBlockHeight(const Graph::Node& node, bool) const
{
    const float inset = GraphNodeMetrics::kNodeBlockInsetGraph;
    if (node.TypeId == kPrompt || node.TypeId == kNote)
        return TextAreaHeight(node) + kResizeFooterHeight + 2.0f * inset;
    if ((node.TypeId == kAsset || node.TypeId == kReference) &&
        IsAudioFile(PathFromUtf8(node.TypeId == kAsset ? Parameter(node, kFile) : OutputParameter(node))))
        return 92.0f + 2.0f * inset;
    const auto output = OutputParameter(node);
    const bool isEmptyReference = node.TypeId == kReference && output.empty();
    float previewHeight = 0.0f;
    if (isEmptyReference)
        previewHeight = kReferenceDropZoneHeight;
    else if (!output.empty())
    {
        previewHeight = (GraphNodeMetrics::GetNodeWidth(node) - 2.0f * inset) /
                        (node.TypeId == kGenerateVideo ? VideoPreviewAspect(node) : kPreviewAspect);
        if (node.TypeId == kGenerateVideo)
            previewHeight += kVideoControlBarHeight;
        else if (node.TypeId != kGenerate3D)
            previewHeight += kResolutionLabelHeight;
    }
    float takeHeight = 0.0f;
    if (IsGenerator(node))
    {
        const auto takes = OutputTakes(node);
        const bool isModel = node.TypeId == kGenerate3D;
        takeHeight = TakeStripHeight(takes.size() + 1) + 32.0f + (isModel ? 0.0f : 44.0f);
        if (!isModel && !ComparedTakes(node, takes).After.empty())
            takeHeight += 80.0f;
    }
    const float contentHeight = previewHeight + takeHeight;
    return contentHeight == 0.0f ? 0.0f : contentHeight + 2.0f * inset;
}

void LucAiGraphNode::BindDetailSlot(const Graph::Node& node, GraphPortDropSlot& slot)
{
    const bool note = node.TypeId == kNote;
    const bool textNode = node.TypeId == kPrompt || note;
    BindResizeGrip(node, textNode);
    if (note)
        AddClass("lucai-note");
    else
        RemoveClass("lucai-note");

    const float inset = GraphNodeMetrics::kNodeBlockInsetGraph;
    const float block = ReservedBlockHeight(node, false);
    if (block == 0.0f)
    {
        GraphPortedNode::BindDetailSlot(node, slot);
        return;
    }

    if (textNode)
        BindPrompt(node, slot);
    else
        BindOutput(node, slot);

    slot.AddClass("lucai-node-preview");
    if (textNode)
        slot.RemoveClass("lucai-media-preview");
    else
        slot.AddClass("lucai-media-preview");
    const float height = RectHeightGraph(node);
    const float width = GraphNodeMetrics::GetNodeWidth(node);
    const float top = (note ? GraphNodeMetrics::kNodeTitleRowHeightGraph : DetailBlockTopGraph(node)) + inset;
    const float footer = textNode ? kResizeFooterHeight : 0.0f;
    const float contentHeight = (note ? height - top - inset : block - 2.0f * inset) - footer;
    const float topPct = top / height * 100.0f;
    const float leftPct = inset / width * 100.0f;
    const float widthPct = (width - 2.0f * inset) / width * 100.0f;
    const float heightPct = contentHeight / height * 100.0f;
    const bool rectChanged = !m_HasSlotLayout ||
        std::abs(topPct - m_SlotTopPct) > 0.001f ||
        std::abs(leftPct - m_SlotLeftPct) > 0.001f ||
        std::abs(widthPct - m_SlotWidthPct) > 0.001f ||
        std::abs(heightPct - m_SlotHeightPct) > 0.001f;
    if (rectChanged || slot.HasClass("hidden"))
    {
        slot.Style()
            .Set(Style::PositionTop, StyleLength::Percent(topPct))
            .Set(Style::PositionLeft, StyleLength::Percent(leftPct))
            .Set(Style::Width, StyleLength::Percent(widthPct))
            .Set(Style::Height, StyleLength::Percent(heightPct));
        UI::Layout::SetElementHidden(slot, false);
        slot.MarkDirty(StyleDirty | LayoutDirty | VisualDirty);
        m_HasSlotLayout = true;
        m_SlotTopPct = topPct;
        m_SlotLeftPct = leftPct;
        m_SlotWidthPct = widthPct;
        m_SlotHeightPct = heightPct;
    }
}

void LucAiGraphNode::BindResizeGrip(const Graph::Node& node, bool visible)
{
    if (!m_ResizeGrip && visible)
    {
        auto grip = m_Layout.Create("NodeResize");
        if (!grip)
            return;
        m_ResizeCorner = grip->FindById("ResizeCorner"_sid);
        if (!m_ResizeCorner)
            return;
        grip->SetTooltip("Drag to resize height");
        grip->RegisterEventHandler(kEventMouseDown, [this](UIEvent& event) {
            if (event.Button != Input::kMouseButton_Left || !m_ResizeText(GetModelNodeId(), TextResizePhase::Begin, {}))
                return;
            m_ResizeStart = {event.X, event.Y};
            m_ResizeWidth = event.Target == m_ResizeCorner;
            m_Resizing = true;
            event.Capture(event.Target);
            event.Stop();
        });
        grip->RegisterEventHandler(kEventMouseMove, [this](UIEvent& event) {
            if (!m_Resizing)
                return;
            const Mathematics::Vector2 delta{m_ResizeWidth ? event.X - m_ResizeStart.x : 0.0f,
                                             event.Y - m_ResizeStart.y};
            m_ResizeText(GetModelNodeId(), TextResizePhase::Preview, delta);
            event.Stop();
        });
        grip->RegisterEventHandler(kEventMouseUp, [this](UIEvent& event) {
            if (!m_Resizing || event.Button != Input::kMouseButton_Left)
                return;
            m_Resizing = false;
            const Mathematics::Vector2 delta{m_ResizeWidth ? event.X - m_ResizeStart.x : 0.0f,
                                             event.Y - m_ResizeStart.y};
            m_ResizeText(GetModelNodeId(), TextResizePhase::Commit, delta);
            event.Stop();
        });
        grip->RegisterEventHandler(kEventMouseCancel, [this](UIEvent&) {
            if (!m_Resizing)
                return;
            m_Resizing = false;
            m_ResizeText(GetModelNodeId(), TextResizePhase::Cancel, {});
        });
        m_ResizeGrip = grip.get();
        InsertBelowChrome(std::move(grip));
    }

    if (m_ResizeGrip)
    {
        if (visible)
        {
            m_ResizeGrip->SetId("LucAiTextResize:" + node.Id);
            m_ResizeCorner->SetId("LucAiTextResizeCorner:" + node.Id);
            const NodeRunState runState = m_QueryRunState ? m_QueryRunState(node.Id) : NodeRunState{};
            m_ResizeGrip->SetEnabled(!runState.AnyRunning);
        }
        UI::Layout::SetElementHidden(*m_ResizeGrip, !visible);
    }
}

void LucAiGraphNode::BindPrompt(const Graph::Node& node, GraphPortDropSlot& slot)
{
    auto* scroll = slot.GetChildren().empty() ? nullptr : dynamic_cast<ScrollView*>(slot.GetChildren().front().get());
    UIElement* viewport = scroll ? scroll->GetViewport() : nullptr;
    auto* field = (viewport && !viewport->GetChildren().empty())
        ? dynamic_cast<TextArea*>(viewport->GetChildren().front().get())
        : nullptr;
    if (!scroll || !field)
    {
        slot.RemoveAllChildren();
        m_PreviewParameter.clear();
        m_Takes.clear();
        m_MediaFiles.clear();
        auto scrollOwned = m_Layout.Create<ScrollView>("NodePrompt");
        if (!scrollOwned)
            return;
        auto* promptPtr = scrollOwned->FindById<TextArea>("PromptField"_sid).Get();
        if (!promptPtr)
            return;
        if (promptPtr->GetParent() == scrollOwned.get())
            scrollOwned->AddContent(scrollOwned->TakeChild(promptPtr));
        promptPtr->SetOnValueChanged([this, promptPtr](const std::string& value) {
            promptPtr->Style().Set(Style::Height, StyleLength::Auto());
            promptPtr->MarkDirty(StyleDirty | LayoutDirty);
            m_EditPrompt(GetModelNodeId(), value);
        });
        scrollOwned->RegisterEventHandler(kEventScroll, [](UIEvent& event) {
            event.Stop();
        });
        scroll = BoardLayout::Mount(slot, std::move(scrollOwned));
        field = promptPtr;
    }
    const bool note = node.TypeId == kNote;
    scroll->SetId((note ? "LucAiNoteScroll:" : "LucAiNodePromptScroll:") + node.Id);
    field->SetId((note ? "LucAiNote:" : "LucAiNodePrompt:") + node.Id);
    field->SetTooltip(note ? "Edit note" : "Type a prompt");
    const NodeRunState runState = m_QueryRunState ? m_QueryRunState(node.Id) : NodeRunState{};
    field->SetEnabled(!runState.AnyRunning);
    const std::string text = Parameter(node, kText);
    if (field->GetValue() != text)
    {
        field->Style().Set(Style::Height, StyleLength::Auto());
        field->MarkDirty(StyleDirty | LayoutDirty);
        field->SetValueWithoutNotify(text);
    }
}

void LucAiGraphNode::BindUpscale(const Graph::Node& node, GraphPortDropSlot& slot, bool enabled)
{
    auto picker = m_Layout.Create<Dropdown>("NodeUpscale");
    if (!picker)
        return;
    picker->SetId("LucAiAutoUpscale:" + node.Id);
    std::vector<Dropdown::Option> options;
    options.push_back({.value = "Off", .label = "Upscale · Off"});
    int selected = 0;
    for (const auto& preset : kUpscalers)
    {
        if (m_AutoUpscale == preset.Label)
            selected = static_cast<int>(options.size());
        options.push_back({.value = preset.Label, .label = std::string("Upscale · ") + preset.Label});
    }
    picker->SetOptions(options, selected);
    picker->SetEnabled(enabled);
    picker->SetOnValueChanged([this, id = node.Id](const std::string& value) { m_EditUpscale(id, value); });
    auto* mounted = BoardLayout::Mount(slot, std::move(picker));
    if (m_OverviewMode && mounted)
        mounted->AddClass("lucai-overview-hidden");
    m_OverviewHiddenElements.push_back(MakeWeakRef<UIElement>(mounted));
}

LucAiGraphNode::MediaFileState LucAiGraphNode::InspectMediaFile(const std::string& parameter) const
{
    if (parameter.empty())
        return {};
    auto path = ResolveCanvasOutput(m_ProjectRoot, PathFromUtf8(parameter));
    if (path.empty())
        return {};
    std::error_code error;
    if (!std::filesystem::is_regular_file(path, error) || error)
        return {.Path = std::move(path)};
    const auto size = std::filesystem::file_size(path, error);
    const auto safeSize = error ? std::uintmax_t{0} : size;
    error.clear();
    const auto modified = std::filesystem::last_write_time(path, error);
    const auto ticks = error ? std::filesystem::file_time_type::rep{0} : modified.time_since_epoch().count();
    return {.Path = std::move(path), .Exists = true, .Size = safeSize, .ModifiedTicks = ticks};
}

std::string CachedImageResolutionLabel(const std::filesystem::path& path, std::uintmax_t size,
                                       std::filesystem::file_time_type::rep modifiedTicks)
{
    struct CacheEntry
    {
        std::uintmax_t Size = 0;
        std::filesystem::file_time_type::rep ModifiedTicks = 0;
        std::string Label;
    };
    static std::mutex s_Mutex;
    static FlatMap<std::string, CacheEntry> s_Cache;

    const std::string key = PathToUtf8(path);
    {
        std::lock_guard<std::mutex> lock(s_Mutex);
        if (const CacheEntry* entry = s_Cache.Find(key);
            entry && entry->Size == size && entry->ModifiedTicks == modifiedTicks)
            return entry->Label;
    }
    const auto header = Image::ReadImageHeader(path);
    std::string label;
    if (header.Width > 0 && header.Height > 0)
        label = std::to_string(header.Width) + " × " + std::to_string(header.Height);
    std::lock_guard<std::mutex> lock(s_Mutex);
    if (s_Cache.Size() > 8192)
        s_Cache.Clear();
    s_Cache.InsertOrAssign(key, CacheEntry{.Size = size, .ModifiedTicks = modifiedTicks, .Label = label});
    return label;
}

void LucAiGraphNode::BindOutput(const Graph::Node& node, GraphPortDropSlot& slot)
{
    const auto imageParameter = OutputParameter(node);
    auto takes = OutputTakes(node);
    std::vector<std::string> checked;
    for (const auto& file : takes)
    {
        if (TakeChecked(node, file))
            checked.push_back(file);
    }
    const auto preset = Parameter(node, kAutoUpscale);
    const auto subtitleLang = Parameter(node, kSubtitleLanguage);
    const auto comparison = ComparedTakes(node, takes);
    const float videoAspect = node.TypeId == kGenerateVideo ? VideoPreviewAspect(node) : 0.0f;
    const bool isGenerator = IsGenerator(node);
    const bool isModel = node.TypeId == kGenerate3D;
    const bool isAsset = node.TypeId == kAsset;
    const auto assetParam = isAsset ? Parameter(node, kFile) : std::string{};
    std::vector<MediaFileState> mediaFiles;
    size_t primaryMediaIndex = static_cast<size_t>(-1);
    size_t comparisonBeforeIndex = static_cast<size_t>(-1);
    size_t comparisonAfterIndex = static_cast<size_t>(-1);
    size_t firstTakeMediaIndex = static_cast<size_t>(-1);
    if (!imageParameter.empty())
    {
        primaryMediaIndex = mediaFiles.size();
        mediaFiles.push_back(InspectMediaFile(imageParameter));
    }
    else if (!assetParam.empty())
    {
        primaryMediaIndex = mediaFiles.size();
        mediaFiles.push_back(InspectMediaFile(assetParam));
    }
    if (isGenerator)
    {
        if (!isModel && !comparison.After.empty())
        {
            comparisonBeforeIndex = mediaFiles.size();
            mediaFiles.push_back(InspectMediaFile(comparison.Before));
            comparisonAfterIndex = mediaFiles.size();
            mediaFiles.push_back(InspectMediaFile(comparison.After));
        }
        firstTakeMediaIndex = mediaFiles.size();
        for (const auto& file : takes)
            mediaFiles.push_back(InspectMediaFile(file));
    }
    std::string resolutionLabel;
    if (!imageParameter.empty() && node.TypeId != kGenerateVideo && !isModel &&
        primaryMediaIndex < mediaFiles.size() && mediaFiles[primaryMediaIndex].Exists)
    {
        const auto& primary = mediaFiles[primaryMediaIndex];
        resolutionLabel = CachedImageResolutionLabel(primary.Path, primary.Size, primary.ModifiedTicks);
    }
    const NodeRunState runState = m_QueryRunState ? m_QueryRunState(node.Id) : NodeRunState{};
    if (videoAspect == m_VideoAspect && preset == m_AutoUpscale && subtitleLang == m_SubtitleLang &&
        comparison == m_Comparison && node.Id == m_PreviewNodeId &&
        (isAsset ? assetParam : imageParameter) == m_PreviewParameter && takes == m_Takes &&
        checked == m_Checked && mediaFiles == m_MediaFiles && resolutionLabel == m_ResolutionLabel &&
        runState == m_RunState)
        return;

    m_PreviewNodeId = node.Id;
    m_PreviewParameter = isAsset ? assetParam : imageParameter;
    m_VideoAspect = videoAspect;
    m_AutoUpscale = preset;
    m_SubtitleLang = subtitleLang;
    m_Comparison = comparison;
    m_Takes = std::move(takes);
    m_Checked = std::move(checked);
    m_MediaFiles = std::move(mediaFiles);
    m_ResolutionLabel = resolutionLabel;
    m_RunState = runState;
    m_AudioPath.clear();
    m_AudioIsVideo = false;
    m_AudioWaveformLoaded = false;
    m_AudioWaveform = {};
    m_AudioBarHost = {};
    m_AudioPlayIcon = {};
    m_AudioTimeLabel = {};
    m_OverviewHiddenElements.clear();
    slot.RemoveAllChildren();
    auto trackOverviewHide = [this](UIElement* el) {
        if (!el)
            return;
        m_OverviewHiddenElements.push_back(MakeWeakRef(el));
        if (m_OverviewMode)
            el->AddClass("lucai-overview-hidden");
    };
    auto attachMediaContextMenu = [this, nodeId = node.Id](UIElement& el, const std::filesystem::path& file) {
        if ((!m_OnMediaRightPress && !m_MediaContextMenu) || file.empty())
            return;
        struct RightPress
        {
            bool Down = false;
            float X = 0.0f;
            float Y = 0.0f;
        };
        auto press = std::make_shared<RightPress>();
        el.RegisterEventHandler(kEventMouseDown, [this, nodeId, file, press](UIEvent& event) {
            if (event.Button != Input::kMouseButton_Right)
                return;
            // Let GraphCanvas own right-drag panning, Alt+RMB zoom, and the 4 px click threshold.
            if (m_OnMediaRightPress)
            {
                m_OnMediaRightPress(nodeId, file, event.X, event.Y);
                return;
            }
            press->Down = true;
            press->X = event.X;
            press->Y = event.Y;
            event.Stop();
        });
        el.RegisterEventHandler(kEventMouseUp, [this, nodeId, file, press](UIEvent& event) {
            if (event.Button != Input::kMouseButton_Right || !press->Down)
                return;
            press->Down = false;
            const float dx = event.X - press->X;
            const float dy = event.Y - press->Y;
            if (dx * dx + dy * dy >= 16.0f)
                return;
            if (m_MediaContextMenu)
                m_MediaContextMenu(event.WindowX, event.WindowY, nodeId, file);
            event.Stop();
        });
    };
    if ((isAsset || node.TypeId == kReference) && primaryMediaIndex < m_MediaFiles.size() &&
        IsAudioFile(m_MediaFiles[primaryMediaIndex].Path))
    {
        const auto resolved = m_MediaFiles[primaryMediaIndex].Path;
        auto card = m_Layout.Create("NodeAudio");
        if (!card)
            return;
        m_AudioPath = resolved;
        m_AudioIsVideo = false;
        if (auto* playBtn = card->FindById<Button>("PlayAudio"_sid).Get())
        {
            playBtn->SetId("LucAiAudioPlay:" + node.Id);
            auto* icon = card->FindById("PlayAudioIcon"_sid);
            if (icon)
                icon->SetId({});
            m_AudioPlayIcon = MakeWeakRef(icon);
            playBtn->SetOnClick([this, resolved](UIEvent& event) {
                event.Stop();
                const bool playing = BoardAudioPreviewPlayer::Get().TogglePlay(resolved);
                if (auto* iconEl = m_AudioPlayIcon.Get())
                {
                    if (playing)
                    {
                        iconEl->RemoveClass("lucai-icon-play");
                        iconEl->AddClass("lucai-icon-pause");
                    }
                    else
                    {
                        iconEl->RemoveClass("lucai-icon-pause");
                        iconEl->AddClass("lucai-icon-play");
                    }
                }
            });
        }
        if (auto* timeLabel = card->FindById<Label>("AudioTime"_sid).Get())
        {
            timeLabel->SetId({});
            m_AudioTimeLabel = MakeWeakRef(timeLabel);
        }
        if (auto* waveHost = card->FindById("WaveformHost"_sid))
        {
            waveHost->SetId({});
            auto wave = std::make_unique<AudioWaveformBar>([resolved](float ratio, bool isMove) {
                auto& player = BoardAudioPreviewPlayer::Get();
                if (!isMove && player.IsPlaying(resolved))
                {
                    player.Pause();
                    player.StopScrubAudio();
                }
                const float dur = player.IsLoaded(resolved)
                    ? player.GetDuration()
                    : BoardAudioWaveformCache::Get().QueryOrRequest(resolved, 96).DurationSeconds;
                if (dur > 0.0f)
                {
                    const float target = ratio * dur;
                    if (player.IsLoaded(resolved))
                        player.Seek(target);
                    if (isMove)
                        player.ScrubAudio(resolved, target);
                }
            });
            wave->SetOnDragEnd([] {
                BoardAudioPreviewPlayer::Get().StopScrubAudio();
            });
            wave->Style().Set(Style::FlexGrow, 1.0f);
            wave->Style().Set(Style::Width, StyleLength::Percent(100.0f));
            wave->Style().Set(Style::Height, StyleLength::Percent(100.0f));
            m_AudioWaveform = MakeWeakRef(wave.get());
            BoardLayout::Mount(*waveHost, std::move(wave));
            const auto cached = BoardAudioWaveformCache::Get().QueryOrRequest(resolved, 96);
            if (cached.Ready && cached.HasAudio)
            {
                m_AudioWaveformLoaded = true;
                if (auto* bar = m_AudioWaveform.Get())
                    bar->SetPeaks(cached.Peaks);
                if (auto* timeEl = m_AudioTimeLabel.Get())
                    timeEl->SetText("0:00 / " + FormatMediaTime(cached.DurationSeconds));
            }
        }
        attachMediaContextMenu(*card, resolved);
        BoardLayout::Mount(slot, std::move(card));
        return;
    }
    if (node.TypeId == kReference && imageParameter.empty())
    {
        auto zone = m_Layout.Create("NodeReference");
        if (!zone)
            return;
        zone->SetId("LucAiReferenceDropZone:" + node.Id);
        if (auto* browse = BoardLayout::Part<Button>(*zone, "Browse"_sid))
        {
            browse->SetId("LucAiBrowseReference:" + node.Id);
            browse->SetEnabled(!runState.AnyRunning);
            browse->SetOnClick([this, id = node.Id](UIEvent&) { m_ChooseReference(id); });
        }
        BoardLayout::Mount(slot, std::move(zone));
    }
    else if (!imageParameter.empty())
    {
        auto preview = m_Layout.Create("NodePicture");
        if (!preview || preview->GetChildren().empty())
            return;
        const float width = GraphNodeMetrics::GetNodeWidth(node) - 2.0f * GraphNodeMetrics::kNodeBlockInsetGraph;
        auto* pictureEl = preview->FindById("Picture"_sid);
        if (pictureEl)
            pictureEl->SetId({});
        else
            pictureEl = preview->GetChildren().front().get();
        if (videoAspect > 0.0f)
        {
            preview->AddClass("lucai-video-frame");
            preview->GetChildren().front()->Style().Set(Style::AspectRatio, videoAspect);
            pictureEl->AddClass(kThumbnailCssSizeClass);
            pictureEl->AddClass("lucai-video-picture");
        }
        else
            preview->Style().Set(Style::FlexGrow, width / kPreviewAspect);
        const auto resolved = primaryMediaIndex < m_MediaFiles.size()
            ? m_MediaFiles[primaryMediaIndex].Path
            : ResolveCanvasOutput(m_ProjectRoot, PathFromUtf8(imageParameter));
        LoadThumbnailOnAttach(*pictureEl, resolved, 256);
        auto* controlsRow = preview->FindById("VideoControls"_sid);
        if (controlsRow)
            controlsRow->SetId({});
        auto* ratingsRow = preview->FindById("VideoRatings"_sid);
        Button* rateGoodBtn = preview->FindById<Button>("RateGood"_sid).Get();
        Button* rateBadBtn = preview->FindById<Button>("RateBad"_sid).Get();
        if (ratingsRow)
        {
            ratingsRow->SetId({});
            trackOverviewHide(ratingsRow);
        }
        if (rateGoodBtn)
            rateGoodBtn->SetId({});
        if (rateBadBtn)
            rateBadBtn->SetId({});
        auto* subtitleLabel = preview->FindById<Label>("Subtitle"_sid).Get();
        if (subtitleLabel)
            subtitleLabel->SetId({});
        auto* subtitleLangDrop = preview->FindById<Dropdown>("SubtitleLang"_sid).Get();
        const bool isVideo = LowerCaseExtension(resolved) == ".mp4";
        if (ratingsRow)
        {
            if (isVideo && rateGoodBtn && rateBadBtn)
            {
                ratingsRow->RemoveClass("hidden");
                auto syncRatingClasses = [goodRef = MakeWeakRef(rateGoodBtn), badRef = MakeWeakRef(rateBadBtn)](const std::string& rating) {
                    if (auto* g = goodRef.Get())
                    {
                        if (rating == "good") g->AddClass("active");
                        else g->RemoveClass("active");
                    }
                    if (auto* b = badRef.Get())
                    {
                        if (rating == "bad") b->AddClass("active");
                        else b->RemoveClass("active");
                    }
                };
                syncRatingClasses(VideoPlayerModal::LoadReviewData(resolved).Rating);
                auto bindRate = [resolved, syncRatingClasses](Button* btn, const char* targetRating) {
                    btn->RegisterEventHandler(kEventMouseDown, [](UIEvent& event) { event.Stop(); });
                    btn->SetOnClick([resolved, targetRating, syncRatingClasses](UIEvent& event) {
                        event.Stop();
                        auto data = VideoPlayerModal::LoadReviewData(resolved);
                        data.Rating = (data.Rating == targetRating) ? std::string{} : std::string(targetRating);
                        (void)VideoPlayerModal::SaveReviewData(resolved, data);
                        syncRatingClasses(data.Rating);
                    });
                };
                bindRate(rateGoodBtn, "good");
                bindRate(rateBadBtn, "bad");
            }
            else
            {
                ratingsRow->AddClass("hidden");
            }
        }
        bool hasSubtitles = false;
        if (subtitleLangDrop)
        {
            subtitleLangDrop->SetId({});
            if (isVideo)
            {
                const auto tracks = LoadSubtitlesForMedia(resolved, /*includeEmbedded=*/false);
                if (!tracks.Empty())
                {
                    hasSubtitles = true;
                    std::vector<Dropdown::Option> opts;
                    opts.push_back({.value = "off", .label = "CC Off"});
                    int sel = 0;
                    const std::string chosen = m_SubtitleLang.empty() ? tracks.Tracks.front().Language : m_SubtitleLang;
                    for (const auto& tr : tracks.Tracks)
                    {
                        if (tr.Language == chosen)
                            sel = static_cast<int>(opts.size());
                        opts.push_back({.value = tr.Language, .label = tr.Label});
                    }
                    subtitleLangDrop->SetAutoWidthPopup(true);
                    subtitleLangDrop->SetOptions(opts, sel);
                    subtitleLangDrop->RemoveClass("hidden");
                    subtitleLangDrop->SetOnValueChanged([this, id = node.Id](const std::string& lang) {
                        m_SubtitleLang = lang;
                        if (m_SetSubtitleLang)
                            m_SetSubtitleLang(id, lang);
                    });
                }
                else
                    subtitleLangDrop->AddClass("hidden");
            }
            else
                subtitleLangDrop->AddClass("hidden");
        }
        Button* playBtn = preview->FindById<Button>("PlayVideo"_sid).Get();
        const bool showPlayBtn = isVideo && static_cast<bool>(m_PlayInlineVideo);
        if (playBtn)
        {
            if (showPlayBtn)
            {
                playBtn->SetId("LucAiNodePlay:" + node.Id);
                playBtn->RemoveClass("hidden");
                playBtn->SetOnClick([this, id = node.Id, resolved, pictureRef = MakeWeakRef(pictureEl),
                                     playRef = MakeWeakRef(playBtn), subRef = MakeWeakRef(subtitleLabel)](UIEvent& event) {
                    event.Stop();
                    if (auto* target = pictureRef.Get())
                        m_PlayInlineVideo(id, resolved, target, playRef.Get(), subRef.Get(), m_SubtitleLang);
                });
            }
            else
                playBtn->AddClass("hidden");
        }
        if (controlsRow)
        {
            trackOverviewHide(controlsRow);
            if (isVideo && (showPlayBtn || hasSubtitles))
                controlsRow->RemoveClass("hidden");
            else
                controlsRow->AddClass("hidden");
        }
        if (auto* videoAudioHost = preview->FindById("VideoAudioHost"_sid))
        {
            videoAudioHost->SetId({});
            if (isVideo)
            {
                m_AudioPath = resolved;
                m_AudioIsVideo = true;
                m_AudioBarHost = MakeWeakRef(videoAudioHost);
                auto wave = std::make_unique<AudioWaveformBar>(
                    [this, resolved, pictureRef = MakeWeakRef(pictureEl), playRef = MakeWeakRef(playBtn),
                     subRef = MakeWeakRef(subtitleLabel), controlsRef = MakeWeakRef(controlsRow)](float ratio, bool isMove) {
                        if (auto* bar = m_AudioWaveform.Get())
                            bar->SetProgress(ratio);
                        auto* manager = GetOwnerManager();
                        auto* root = manager ? manager->GetRootElement() : nullptr;
                        auto* modal = root ? dynamic_cast<VideoPlayerModal*>(root->FindById("EditorVideoPlayer"_sid)) : nullptr;
                        if (modal)
                        {
                            if (auto* target = pictureRef.Get())
                                modal->ScrubPreview(PathToUtf8(resolved), target, playRef.Get(), ratio, subRef.Get(), m_SubtitleLang, isMove);
                            else if (modal->IsLoadedPath(PathToUtf8(resolved)))
                                modal->Seek(ratio * modal->GetDuration());
                            if (!isMove && BoardAudioPreviewPlayer::Get().IsPlaying(resolved))
                                BoardAudioPreviewPlayer::Get().Pause();
                            else if (BoardAudioPreviewPlayer::Get().IsPlaying(resolved) && modal->GetDuration() > 0.0f)
                                BoardAudioPreviewPlayer::Get().Seek(ratio * modal->GetDuration());
                        }
                        if (auto* row = controlsRef.Get())
                            row->RemoveClass("hidden");
                    });
                wave->SetOnDragEnd([] {
                    BoardAudioPreviewPlayer::Get().StopScrubAudio();
                });
                wave->SetDrawBackground(false);
                wave->Style().Set(Style::Width, StyleLength::Percent(100.0f));
                wave->Style().Set(Style::Height, StyleLength::Percent(100.0f));
                m_AudioWaveform = MakeWeakRef(wave.get());
                BoardLayout::Mount(*videoAudioHost, std::move(wave));
                const auto cached = BoardAudioWaveformCache::Get().QueryOrRequest(resolved, 96);
                if (cached.Ready && cached.HasAudio)
                {
                    m_AudioWaveformLoaded = true;
                    if (auto* bar = m_AudioWaveform.Get())
                        bar->SetPeaks(cached.Peaks);
                    videoAudioHost->RemoveClass("hidden");
                    if (controlsRow)
                        controlsRow->RemoveClass("hidden");
                }
                else
                    videoAudioHost->AddClass("hidden");
            }
            else
                videoAudioHost->AddClass("hidden");
        }
        if (auto* resLabel = preview->FindById<Label>("Resolution"_sid).Get())
        {
            trackOverviewHide(resLabel);
            if (!m_ResolutionLabel.empty())
            {
                resLabel->SetText(m_ResolutionLabel);
                resLabel->RemoveClass("hidden");
            }
            else
                resLabel->AddClass("hidden");
        }
        attachMediaContextMenu(*preview, resolved);
        if (m_OpenFullscreen && !isModel)
        {
            preview->RegisterEventHandler(
                kEventMouseDown,
                [this, id = node.Id, resolved, last = std::chrono::steady_clock::time_point{}](UIEvent& event) mutable {
                    if (event.Button != 0)
                        return;
                    const auto now = std::chrono::steady_clock::now();
                    if (now - last < Platform::GetDoubleClickInterval())
                    {
                        last = {};
                        m_OpenFullscreen(id, resolved);
                        event.Stop();
                    }
                    else
                        last = now;
                });
        }
        BoardLayout::Mount(slot, std::move(preview));
    }
    if (!isGenerator)
        return;

    if (!isModel && !m_Comparison.After.empty())
    {
        auto row = m_Layout.Create("NodeComparison");
        if (!row)
            return;
        auto bind = [&](StringId part, size_t mediaIndex, const std::string& file) {
            if (auto* tile = BoardLayout::Part<Button>(*row, part))
            {
                if (file == m_PreviewParameter)
                    tile->AddClass("lucai-result-selected");
                tile->SetOnClick([this, id = node.Id, file](UIEvent&) { m_SelectTake(id, file); });
                const auto resolved = mediaIndex < m_MediaFiles.size()
                    ? m_MediaFiles[mediaIndex].Path
                    : ResolveCanvasOutput(m_ProjectRoot, PathFromUtf8(file));
                LoadThumbnailOnAttach(*tile, resolved, 128);
            }
        };
        bind("Before"_sid, comparisonBeforeIndex, m_Comparison.Before);
        bind("After"_sid, comparisonAfterIndex, m_Comparison.After);
        trackOverviewHide(row.get());
        BoardLayout::Mount(slot, std::move(row));
    }

    UIElement* row = nullptr;
    for (size_t index = 0; index <= m_Takes.size(); ++index)
    {
        if (index % kTakesPerRow == 0)
        {
            row = BoardLayout::Mount(slot, m_Layout.Create("TakeRow"));
            if (!row)
                return;
            trackOverviewHide(row);
        }
        if (index == m_Takes.size())
        {
            auto add = m_Layout.Create<Button>("NewTake");
            if (!add)
                return;
            add->SetId("LucAiNewTake:" + node.Id);
            add->SetTooltip("Generate new take");
            add->SetEnabled(!m_RunState.AnyRunning);
            add->SetOnClick([this, id = node.Id](UIEvent&) { m_GenerateTake(id); });
            BoardLayout::Mount(*row, std::move(add));
            continue;
        }

        const auto& file = m_Takes[index];
        auto tile = m_Layout.Create<Button>("Take");
        if (!tile)
            return;
        tile->SetId("LucAiNodeTake:" + node.Id + ":" + std::to_string(index + 1));
        if (auto* check = tile->FindById<Checkbox>("Check"_sid).Get())
        {
            if (isModel)
                UI::Layout::SetElementHidden(*check, true);
            else
            {
                check->SetId("LucAiCheckTake:" + node.Id + ":" + std::to_string(index + 1));
                check->SetChecked(TakeChecked(node, file));
                check->SetEnabled(!m_RunState.AnyRunning);
                check->SetOnValueChanged([this, id = node.Id, file](const bool&) {
                    m_CheckTake(id, file);
                });
            }
        }
        tile->SetTooltip("Take " + std::to_string(index + 1));
        if (file == imageParameter)
            tile->AddClass("lucai-result-selected");
        tile->SetEnabled(!m_RunState.AnyRunning);
        tile->SetOnClick([this, id = node.Id, file](UIEvent&) { m_SelectTake(id, file); });
        const size_t takeMediaIndex = firstTakeMediaIndex + index;
        const auto resolvedTake = takeMediaIndex < m_MediaFiles.size()
            ? m_MediaFiles[takeMediaIndex].Path
            : ResolveCanvasOutput(m_ProjectRoot, PathFromUtf8(file));
        attachMediaContextMenu(*tile, resolvedTake);
        LoadThumbnailOnAttach(*tile, resolvedTake, 128);
        BoardLayout::Mount(*row, std::move(tile));
    }

    if (auto renderRow = m_Layout.Create("NodeRender"))
    {
        auto* render = BoardLayout::Part<Button>(*renderRow, "Render"_sid);
        auto* pause = BoardLayout::Part<Button>(*renderRow, "Pause"_sid);
        auto* pauseIcon = BoardLayout::Part(*renderRow, "PauseIcon"_sid);
        auto* stop = BoardLayout::Part<Button>(*renderRow, "Stop"_sid);
        if (render && pause && stop)
        {
            render->SetId("LucAiRender:" + node.Id);
            pause->SetId("LucAiNodePause:" + node.Id);
            stop->SetId("LucAiNodeStop:" + node.Id);
            const bool active = m_RunState.AnyRunning && m_RunState.NodeActive;
            auto setHidden = [](UIElement& element, bool hidden) {
                if (hidden)
                    element.AddClass("hidden");
                else
                    element.RemoveClass("hidden");
            };
            setHidden(*render, active);
            setHidden(*pause, !active || m_RunState.Stopping);
            setHidden(*stop, !active);
            if (active)
            {
                pause->SetText(m_RunState.Paused ? "Resume" : "Pause");
                pause->SetTooltip(m_RunState.Paused ? "Resume the paused queue"
                                                    : "Pause the queue after the current task");
                if (pauseIcon)
                {
                    if (m_RunState.Paused)
                    {
                        pauseIcon->RemoveClass("lucai-icon-pause");
                        pauseIcon->AddClass("lucai-icon-play");
                    }
                    else
                    {
                        pauseIcon->RemoveClass("lucai-icon-play");
                        pauseIcon->AddClass("lucai-icon-pause");
                    }
                }
                pause->SetOnClick([this](UIEvent&) {
                    if (m_PauseRun)
                        m_PauseRun();
                });
                stop->SetText(m_RunState.Stopping ? "Stopping…" : "Stop");
                stop->SetEnabled(!m_RunState.Stopping);
                stop->SetOnClick([this](UIEvent&) {
                    if (m_StopRun)
                        m_StopRun();
                });
            }
            else
            {
                render->SetEnabled(!m_RunState.AnyRunning);
                render->SetOnClick([this, id = node.Id](UIEvent&) { m_GenerateTake(id); });
            }
            trackOverviewHide(renderRow.get());
            BoardLayout::Mount(slot, std::move(renderRow));
        }
    }
    if (!isModel)
        BindUpscale(node, slot, !m_RunState.AnyRunning);
}

void LucAiGraphNode::RefreshMediaPlayback(const VideoPlayerModal* videoModal)
{
    if (m_AudioPath.empty())
        return;
    auto* bar = m_AudioWaveform.Get();
    if (!m_AudioWaveformLoaded && bar)
    {
        const auto cached = BoardAudioWaveformCache::Get().QueryOrRequest(m_AudioPath, 96);
        if (cached.Ready)
        {
            m_AudioWaveformLoaded = true;
            if (cached.HasAudio)
            {
                bar->SetPeaks(cached.Peaks);
                if (auto* host = m_AudioBarHost.Get())
                    host->RemoveClass("hidden");
                if (!m_AudioIsVideo)
                {
                    if (auto* timeEl = m_AudioTimeLabel.Get())
                        timeEl->SetText("0:00 / " + FormatMediaTime(cached.DurationSeconds));
                }
            }
            else if (auto* host = m_AudioBarHost.Get())
                host->AddClass("hidden");
        }
    }
    if (!m_AudioIsVideo)
    {
        const auto& player = BoardAudioPreviewPlayer::Get();
        const bool loaded = player.IsLoaded(m_AudioPath);
        const bool playing = player.IsPlaying(m_AudioPath);
        if (auto* icon = m_AudioPlayIcon.Get())
        {
            if (playing)
            {
                icon->RemoveClass("lucai-icon-play");
                icon->AddClass("lucai-icon-pause");
            }
            else
            {
                icon->RemoveClass("lucai-icon-pause");
                icon->AddClass("lucai-icon-play");
            }
        }
        if (loaded)
        {
            const float cur = player.GetCurrentTime();
            const float dur = player.GetDuration();
            if (bar && dur > 0.0f)
                bar->SetProgress(cur / dur);
            if (auto* timeEl = m_AudioTimeLabel.Get())
                timeEl->SetText(FormatMediaTime(cur) + " / " + FormatMediaTime(dur));
        }
    }
    else if (bar && videoModal)
    {
        const std::string utf8 = PathToUtf8(m_AudioPath);
        if (videoModal->IsLoadedPath(utf8))
        {
            const float dur = videoModal->GetDuration();
            bar->SetProgress(dur > 0.0f ? videoModal->GetCurrentTime() / dur : 0.0f);
        }
    }
}
} // namespace GameEngine::Editor::LucAi
