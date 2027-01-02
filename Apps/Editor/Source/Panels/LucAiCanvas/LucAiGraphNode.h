#pragma once

#include "BoardLayout.h"
#include "CanvasWorkflow/CanvasWorkflow.h"
#include "Graph/GraphPortedNode.h"
#include "Mathematics/Vector2.h"

#include <cstdint>
#include <filesystem>
#include <vector>

namespace GameEngine
{
class Button;
class Label;
class VideoPlayerModal;
}

namespace GameEngine::Editor::LucAi
{
class AudioWaveformBar;

inline constexpr char kSubtitleLanguage[] = "subtitleLang";

enum class TextResizePhase
{
    Begin,
    Preview,
    Commit,
    Cancel
};

struct NodeRunState
{
    bool AnyRunning = false;
    bool NodeActive = false;
    bool Paused = false;
    bool Stopping = false;
    bool operator==(const NodeRunState&) const = default;
};

class LucAiGraphNode final : public GraphPortedNode
{
public:
    using NodeEdit = std::function<void(const std::string& id, const std::string& value)>;
    using TextResize = std::function<bool(const std::string& id, TextResizePhase phase, Mathematics::Vector2 delta)>;
    using NodeAction = std::function<void(const std::string& id)>;
    using OpenFullscreen = std::function<void(const std::string& id, const std::filesystem::path& file)>;
    using PlayInlineVideo = std::function<void(const std::string& id, const std::filesystem::path& file,
                                               UIElement* image, Button* play, Label* subtitle,
                                               const std::string& subtitleLang)>;
    using MediaContextMenu = std::function<void(float screenX, float screenY, const std::string& id,
                                                const std::filesystem::path& file)>;
    using QueryRunState = std::function<NodeRunState(const std::string& id)>;
    using RunControl = std::function<void()>;
    LucAiGraphNode(BoardLayout layout, std::filesystem::path projectRoot, NodeEdit editPrompt, NodeEdit editUpscale, NodeEdit selectTake, NodeEdit checkTake,
                   NodeAction generateTake, NodeAction chooseReference, TextResize resizeText, OpenFullscreen openFullscreen = {},
                   QueryRunState queryRunState = {}, RunControl pauseRun = {}, RunControl stopRun = {}, PlayInlineVideo playInlineVideo = {},
                   MediaContextMenu mediaContextMenu = {}, NodeEdit setSubtitleLang = {});
    void SetOnMediaRightPress(std::function<void(const std::string& id, const std::filesystem::path& file, float x, float y)> cb)
    {
        m_OnMediaRightPress = std::move(cb);
    }
    void Reset() override;
    bool DrawsInlinePortEditors(const Graph::Node& node) const override;
    float ReservedBlockHeight(const Graph::Node& node, bool expandedView) const override;
    bool IsOverviewMode() const { return m_OverviewMode; }
    void SetOverviewMode(bool overview) override;
    void RefreshMediaPlayback(const VideoPlayerModal* videoModal);

protected:
    void BindDetailSlot(const Graph::Node& node, GraphPortDropSlot& slot) override;

private:
    BoardLayout m_Layout;
    std::filesystem::path m_ProjectRoot;
    NodeEdit m_EditPrompt;
    NodeEdit m_EditUpscale;
    NodeEdit m_SelectTake;
    NodeEdit m_CheckTake;
    std::vector<std::string> m_Checked;
    NodeAction m_GenerateTake;
    NodeAction m_ChooseReference;
    TextResize m_ResizeText;
    OpenFullscreen m_OpenFullscreen;
    PlayInlineVideo m_PlayInlineVideo;
    MediaContextMenu m_MediaContextMenu;
    std::function<void(const std::string& id, const std::filesystem::path& file, float x, float y)> m_OnMediaRightPress;
    NodeEdit m_SetSubtitleLang;
    QueryRunState m_QueryRunState;
    RunControl m_PauseRun;
    RunControl m_StopRun;
    NodeRunState m_RunState{};
    UIElement* m_ResizeGrip = nullptr;
    UIElement* m_ResizeCorner = nullptr;
    Mathematics::Vector2 m_ResizeStart;
    bool m_Resizing = false;
    bool m_ResizeWidth = false;
    std::string m_PreviewNodeId;
    std::string m_PreviewParameter;
    float m_VideoAspect = 0.0f;
    std::vector<std::string> m_Takes;
    std::string m_AutoUpscale;
    std::string m_SubtitleLang;
    UpscaleComparison m_Comparison;
    std::filesystem::path m_AudioPath;
    bool m_AudioIsVideo = false;
    bool m_AudioWaveformLoaded = false;
    WeakRef<AudioWaveformBar> m_AudioWaveform;
    WeakRef<UIElement> m_AudioBarHost;
    WeakRef<UIElement> m_AudioPlayIcon;
    WeakRef<Label> m_AudioTimeLabel;
    struct MediaFileState
    {
        std::filesystem::path Path;
        bool Exists = false;
        std::uintmax_t Size = 0;
        std::filesystem::file_time_type::rep ModifiedTicks = 0;
        bool operator==(const MediaFileState&) const = default;
    };
    std::vector<MediaFileState> m_MediaFiles;
    std::string m_ResolutionLabel;
    bool m_OverviewMode = false;
    std::vector<WeakRef<UIElement>> m_OverviewHiddenElements;
    bool m_HasSlotLayout = false;
    float m_SlotTopPct = 0.0f;
    float m_SlotLeftPct = 0.0f;
    float m_SlotWidthPct = 0.0f;
    float m_SlotHeightPct = 0.0f;

    MediaFileState InspectMediaFile(const std::string& parameter) const;
    void BindUpscale(const Graph::Node& node, GraphPortDropSlot& slot, bool enabled);

    void BindPrompt(const Graph::Node& node, GraphPortDropSlot& slot);
    void BindResizeGrip(const Graph::Node& node, bool visible);
    void BindOutput(const Graph::Node& node, GraphPortDropSlot& slot);
};
} // namespace GameEngine::Editor::LucAi
