#include "LucAiGraphNode.h"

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
                               QueryRunState queryRunState, RunControl pauseRun, RunControl stopRun, PlayInlineVideo playInlineVideo)
    : m_Layout(layout), m_ProjectRoot(std::move(projectRoot)), m_EditPrompt(std::move(editPrompt)),
      m_EditUpscale(std::move(editUpscale)), m_SelectTake(std::move(selectTake)), m_CheckTake(std::move(checkTake)),
      m_GenerateTake(std::move(generateTake)), m_ChooseReference(std::move(chooseReference)), m_ResizeText(std::move(resizeText)),
      m_OpenFullscreen(std::move(openFullscreen)), m_PlayInlineVideo(std::move(playInlineVideo)),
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
    m_RunState = {};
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
    const auto output = OutputParameter(node);
    const bool isEmptyReference = node.TypeId == kReference && output.empty();
    float previewHeight = 0.0f;
    if (isEmptyReference)
        previewHeight = kReferenceDropZoneHeight;
    else if (!output.empty())
    {
        previewHeight = (GraphNodeMetrics::GetNodeWidth(node) - 2.0f * inset) /
                        (node.TypeId == kGenerateVideo ? VideoPreviewAspect(node) : kPreviewAspect);
        if (node.TypeId != kGenerateVideo && node.TypeId != kGenerate3D)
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
    slot.Style()
        .Set(Style::PositionTop, StyleLength::Percent(top / height * 100.0f))
        .Set(Style::PositionLeft, StyleLength::Percent(inset / width * 100.0f))
        .Set(Style::Width, StyleLength::Percent((width - 2.0f * inset) / width * 100.0f))
        .Set(Style::Height, StyleLength::Percent(contentHeight / height * 100.0f));
    UI::Layout::SetElementHidden(slot, false);
    slot.MarkDirty(StyleDirty | LayoutDirty | VisualDirty);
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
    BoardLayout::Mount(slot, std::move(picker));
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
    const auto comparison = ComparedTakes(node, takes);
    const float videoAspect = node.TypeId == kGenerateVideo ? VideoPreviewAspect(node) : 0.0f;
    const bool isGenerator = IsGenerator(node);
    const bool isModel = node.TypeId == kGenerate3D;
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
    if (videoAspect == m_VideoAspect && preset == m_AutoUpscale && comparison == m_Comparison &&
        node.Id == m_PreviewNodeId && imageParameter == m_PreviewParameter && takes == m_Takes &&
        checked == m_Checked && mediaFiles == m_MediaFiles && resolutionLabel == m_ResolutionLabel &&
        runState == m_RunState)
        return;

    m_PreviewNodeId = node.Id;
    m_PreviewParameter = imageParameter;
    m_VideoAspect = videoAspect;
    m_AutoUpscale = preset;
    m_Comparison = comparison;
    m_Takes = std::move(takes);
    m_Checked = std::move(checked);
    m_MediaFiles = std::move(mediaFiles);
    m_ResolutionLabel = resolutionLabel;
    m_RunState = runState;
    slot.RemoveAllChildren();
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
        if (videoAspect > 0.0f)
        {
            preview->AddClass("lucai-video-frame");
            preview->Style().Set(Style::AspectRatio, videoAspect);
            preview->GetChildren().front()->AddClass(kThumbnailCssSizeClass);
            preview->GetChildren().front()->AddClass("lucai-video-picture");
        }
        else
            preview->Style().Set(Style::FlexGrow, width / kPreviewAspect);
        const auto resolved = primaryMediaIndex < m_MediaFiles.size()
            ? m_MediaFiles[primaryMediaIndex].Path
            : ResolveCanvasOutput(m_ProjectRoot, PathFromUtf8(imageParameter));
        auto* pictureEl = preview->GetChildren().front().get();
        LoadThumbnailOnAttach(*pictureEl, resolved, 256);
        if (auto* playBtn = preview->FindById<Button>("PlayVideo"_sid).Get())
        {
            const bool isVideo = LowerCaseExtension(resolved) == ".mp4" && static_cast<bool>(m_PlayInlineVideo);
            if (isVideo)
            {
                playBtn->SetId("LucAiNodePlay:" + node.Id);
                playBtn->RemoveClass("hidden");
                playBtn->SetOnClick([this, id = node.Id, resolved, pictureRef = MakeWeakRef(pictureEl),
                                     playRef = MakeWeakRef(playBtn)](UIEvent& event) {
                    event.Stop();
                    if (auto* target = pictureRef.Get())
                        m_PlayInlineVideo(id, resolved, target, playRef.Get());
                });
            }
            else
                playBtn->AddClass("hidden");
        }
        if (auto* resLabel = preview->FindById<Label>("Resolution"_sid).Get())
        {
            if (!m_ResolutionLabel.empty())
            {
                resLabel->SetText(m_ResolutionLabel);
                resLabel->RemoveClass("hidden");
            }
            else
                resLabel->AddClass("hidden");
        }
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
            BoardLayout::Mount(slot, std::move(renderRow));
        }
    }
    if (!isModel)
        BindUpscale(node, slot, !m_RunState.AnyRunning);
}
} // namespace GameEngine::Editor::LucAi
