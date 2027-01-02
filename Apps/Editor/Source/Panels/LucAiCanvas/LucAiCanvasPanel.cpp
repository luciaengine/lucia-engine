#include "LucAiCanvasPanel.h"

#include "BoardLayout.h"
#include "Panels/LucAiCanvas/BoardAudioMedia.h"
#include "Image/ImageHeader.h"
#include "Panels/VideoPlayerModal.h"
#include "Panels/ConfirmActionModal.h"
#include "Panels/LucAiCanvas/CanvasBoard/CanvasBoardTransfer.h"
#include "Platform/SystemMetrics.h"
#if !defined(__EMSCRIPTEN__)
#include "MediaWorkspaces/MediaWorkspacePanel.h"
#endif
#include "LucAiGraphNode.h"
#include "Panels/LucAiCanvas/CanvasBoard/CanvasBoardCollaboration.h"
#include "Panels/LucAiCanvas/CanvasBoard/CanvasBoardMerge.h"
#include "Panels/LucAiCanvas/CanvasBoard/OhMyGameBoardBridge.h"
#include "Panels/LucAiCanvas/Generation/CanvasImageGenerator.h"
#include "Editor/OhMyGame/OhMyGameClient.h"

#include "AssetCore/GUID.h"

#include "Assets/AssetCreation.h"
#include "Core/Engine.h"
#include "Editor/Assets/EditorAssetActions.h"
#include "Editor/DragDropPayloads.h"
#include "Editor/EditorPaths.h"
#include "Editor/Registries/EditorPanelRegistry.h"
#include "Editor/Registries/EditorSceneCommands.h"
#include "EditorContextMenu/UIContextMenu.h"
#include "FileSystem/FileSystem.h"
#include "FileSystem/SharedFileRead.h"
#include "Graph/GraphNode/GraphNodeRegistry.h"
#include "Input/KeyCodes.h"
#include "JobSystem/JobChannel.h"
#include "Mathematics/Interpolation.h"
#include "Platform/HttpClient.h"
#include "Platform/Shell.h"
#include "Platform/SpeechInput.h"
#include "Types/PathUtils.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/Dropdown.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/ProgressBar.h"
#include "UI/Controls/ScrollView.h"
#include "UI/Controls/TextArea.h"
#include "UI/Controls/TextField.h"
#include "UI/InspectorSection.h"
#include "UI/Layout/ElementOverrideHelpers.h"
#include "UI/ThemeAccent.h"
#include "UI/UIManager.h"
#include "UI/UIPlatform.h"
#include "UI/UIPrimitive.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <format>
#include <iterator>
#include <utility>

namespace GameEngine::Editor::LucAi
{
namespace
{
constexpr auto kTitle = "AI Board";
constexpr auto kLayoutPath = "UI/panels/LucAiCanvas/LucAiCanvas.uxml";
constexpr auto kStylePath = "UI/panels/LucAiCanvas/LucAiCanvas.css";
constexpr auto kName = "title";
constexpr auto kHideWires = "hideWires";
constexpr auto kStraightWires = "straightWires";
constexpr auto kWireStyle = "wireStyle";
constexpr auto kShowGrid = "showGrid";
constexpr auto kSnapToGrid = "snapToGrid";
constexpr auto kShowMinimap = "showMinimap";
constexpr auto kFrameColorPrefix = "frameColor:";
constexpr size_t kMaxHistorySnapshots = 30;
constexpr auto kWorkflowFile = "LucAiCanvas.graph";

struct FrameColorPreset
{
    const char* Name;
    uint32_t Rgb; // 0xRRGGBB
    const char* Hex;
};

constexpr FrameColorPreset kFrameColors[] = {
    {"Default", 0x397BD4u, "#397bd4"},
    {"Slate",   0x64748Bu, "#64748b"},
    {"Blue",    0x3B82F6u, "#3b82f6"},
    {"Teal",    0x14B8A6u, "#14b8a6"},
    {"Green",   0x22C55Eu, "#22c55e"},
    {"Amber",   0xF59E0Bu, "#f59e0b"},
    {"Rose",    0xF43F5Eu, "#f43f5e"},
    {"Violet",  0x8B5CF6u, "#8b5cf6"},
};

const FrameColorPreset& LookupFrameColor(std::string_view name)
{
    for (const auto& preset : kFrameColors)
    {
        if (name == preset.Name)
            return preset;
    }
    return kFrameColors[0];
}

struct MinimapFrameEntry
{
    Mathematics::Rect Area;
    uint32_t Rgb = 0x397BD4u;
};
constexpr float kNodeGap = GraphCanvas::kNodeWidth + 4.0f * GraphCanvas::kGridSizeGraph;
constexpr float kFramePadding = 12.0f;
constexpr float kFrameHeaderHeight = 32.0f;
constexpr auto kAssetSource = "editor";
const std::vector<std::string> kRatios{kDefaultRatio, "3:2", "2:3", "4:3", "3:4", "16:9", "9:16"};
const std::vector<std::string> kImageBackends{kCloudImageBackend, kLocalImageBackend, kOhMyGameImageBackend};
const std::vector<std::string> kImageResolutionOptions(kImageResolutions.begin(), kImageResolutions.end());
const std::vector<std::string> kImageLoraScaleOptions(kImageLoraScales.begin(), kImageLoraScales.end());
constexpr const char* kBrowseImageLoraAction = "__browse_image_lora__";

const std::vector<std::string> kVideoRatioOptions(kVideoRatios.begin(), kVideoRatios.end());
const std::vector<std::string> kVideoResolutionOptions(kVideoResolutions.begin(), kVideoResolutions.end());
const std::vector<std::string> kLocalVideoResolutionOptions{"768P", "480P", "Max"};
const std::vector<std::string> kVideoBackends{kCloudVideoBackend, kLocalVideoBackend, kOhMyGameVideoBackend};
const std::vector<std::string> kModelBackends{kDefaultModelBackend, kOhMyGameModelBackend};
const std::vector<std::string> kModelTopologyOptions(kModelTopologies.begin(), kModelTopologies.end());
const std::vector<std::string> kModelRiggingOptions(kModelRiggings.begin(), kModelRiggings.end());
const std::vector<std::string> kModelAnimationOptions(kModelAnimations.begin(), kModelAnimations.end());
const std::vector<std::string> kModelFormatOptions(kModelFormats.begin(), kModelFormats.end());

using Graph::PortDirection;

struct WireStyleOption
{
    GraphCanvas::WireStyle Style;
    const char* Value;
    const char* Label;
};

class MinimapOverlay final : public UIElement
{
public:
    using JumpCallback = std::function<void(float graphX, float graphY, bool dragging)>;
    explicit MinimapOverlay(WeakRef<GraphCanvas> canvas, JumpCallback onJump)
        : m_Canvas(std::move(canvas)), m_OnJump(std::move(onJump))
    {
        Style().Set(Style::Width, StyleLength::Percent(100.f));
        Style().Set(Style::Height, StyleLength::Percent(100.f));
        SetFocusable(false);
        auto queueTarget = [this](float screenX, float screenY, bool immediate) {
            if (!m_HasBounds || !m_OnJump)
                return;
            if (!immediate && m_HasLastJump && screenX == m_LastJumpX && screenY == m_LastJumpY)
                return;
            const float w = GetLayoutWidth();
            const float h = GetLayoutHeight();
            float scale = 1.f, drawW = 0.f, drawH = 0.f, ox = 0.f, oy = 0.f;
            if (!ComputeMapping(GetLayoutX(), GetLayoutY(), w, h, scale, drawW, drawH, ox, oy))
                return;
            const float gx = m_MinX + (screenX - ox) / scale;
            const float gy = m_MinY + (screenY - oy) / scale;
            m_HasLastJump = true;
            m_LastJumpX = screenX;
            m_LastJumpY = screenY;
            m_TargetGx = gx - m_GrabOffsetGx;
            m_TargetGy = gy - m_GrabOffsetGy;
            if (immediate)
            {
                m_HasSmoothTarget = false;
                m_OnJump(m_TargetGx, m_TargetGy, /*dragging=*/true);
            }
            else
            {
                m_HasSmoothTarget = true;
                if (m_LastStepTime.time_since_epoch().count() == 0)
                    m_LastStepTime = std::chrono::steady_clock::now();
            }
        };
        RegisterEventHandler(kEventMouseDown, [this, queueTarget](UIEvent& e) {
            if (e.Button != 0)
                return;
            const float x = GetLayoutX();
            const float y = GetLayoutY();
            const float w = GetLayoutWidth();
            const float h = GetLayoutHeight();
            float scale = 1.f, drawW = 0.f, drawH = 0.f, ox = 0.f, oy = 0.f;
            if (!m_HasBounds || !ComputeMapping(x, y, w, h, scale, drawW, drawH, ox, oy))
                return;
            m_Dragging = true;
            m_HasSmoothTarget = false;
            m_LastStepTime = {};
            m_GrabOffsetGx = 0.f;
            m_GrabOffsetGy = 0.f;
            if (auto* canvas = m_Canvas.Get())
                canvas->SetFastPanning(true);
            e.Capture(this);

            float vx0 = 0.f, vy0 = 0.f, vw = 0.f, vh = 0.f, viewCenterGx = 0.f, viewCenterGy = 0.f;
            if (ComputeViewportRect(x, y, w, h, scale, ox, oy, vx0, vy0, vw, vh, viewCenterGx, viewCenterGy) &&
                e.X >= vx0 && e.X <= vx0 + vw && e.Y >= vy0 && e.Y <= vy0 + vh)
            {
                const float gx = m_MinX + (e.X - ox) / scale;
                const float gy = m_MinY + (e.Y - oy) / scale;
                m_GrabOffsetGx = gx - viewCenterGx;
                m_GrabOffsetGy = gy - viewCenterGy;
                m_HasLastJump = true;
                m_LastJumpX = e.X;
                m_LastJumpY = e.Y;
                e.Stop();
                return;
            }
            m_HasLastJump = false;
            queueTarget(e.X, e.Y, /*immediate=*/true);
            e.Stop();
        });
        RegisterEventHandler(kEventMouseMove, [this, queueTarget](UIEvent& e) {
            if (!m_Dragging)
                return;
            queueTarget(e.X, e.Y, /*immediate=*/false);
            e.Stop();
        });
        RegisterEventHandler(kEventMouseUp, [this](UIEvent& e) {
            if (!m_Dragging)
                return;
            EndDrag();
            e.Stop();
        });
        RegisterEventHandler(kEventMouseCancel, [this](UIEvent&) {
            if (m_Dragging)
                EndDrag();
        });
    }

    bool IsDragging() const { return m_Dragging; }

    void EndDrag()
    {
        if (!m_Dragging)
            return;
        const bool hadTarget = m_HasSmoothTarget;
        const float tx = m_TargetGx;
        const float ty = m_TargetGy;
        m_Dragging = false;
        m_HasSmoothTarget = false;
        m_HasLastJump = false;
        m_GrabOffsetGx = 0.f;
        m_GrabOffsetGy = 0.f;
        m_LastStepTime = {};
        if (hadTarget && m_OnJump)
            m_OnJump(tx, ty, /*dragging=*/false);
        if (auto* canvas = m_Canvas.Get())
            canvas->SetFastPanning(false);
    }

    void StepSmoothPan()
    {
        if (!m_HasSmoothTarget || !m_OnJump)
            return;
        auto* canvas = m_Canvas.Get();
        if (!canvas)
        {
            m_HasSmoothTarget = false;
            return;
        }
        const auto now = std::chrono::steady_clock::now();
        float dt = 1.f / 60.f;
        if (m_LastStepTime.time_since_epoch().count() != 0)
        {
            const float raw = std::chrono::duration<float>(now - m_LastStepTime).count();
            if (raw > 0.f)
                dt = std::clamp(raw, 1.f / 240.f, 1.f / 20.f);
        }
        m_LastStepTime = now;

        float panX = 0.f, panY = 0.f, zoom = 1.f;
        canvas->GetPanZoom(panX, panY, zoom);
        const float cw = canvas->GetLayoutWidth();
        const float ch = canvas->GetLayoutHeight();
        if (zoom <= 0.001f || cw <= 1.f || ch <= 1.f)
        {
            m_HasSmoothTarget = false;
            return;
        }
        const float curGx = (cw * 0.5f - panX) / zoom;
        const float curGy = (ch * 0.5f - panY) / zoom;
        const float dx = m_TargetGx - curGx;
        const float dy = m_TargetGy - curGy;
        if (std::hypot(dx, dy) < 0.5f)
        {
            m_HasSmoothTarget = false;
            m_OnJump(m_TargetGx, m_TargetGy, m_Dragging);
            return;
        }
        const float alpha = 1.0f - std::exp(-dt / 0.028f);
        m_OnJump(curGx + dx * alpha, curGy + dy * alpha, m_Dragging);
    }

    void UpdateData(const Graph::Model& model, const std::vector<MinimapFrameEntry>& frames)
    {
        m_Frames = frames;
        m_Cells.clear();
        m_HasBounds = false;
        m_SelectedFound = false;
        if (model.Nodes.empty())
        {
            MarkDirty(VisualDirty);
            return;
        }
        float minX = model.Nodes.front().PositionX;
        float minY = model.Nodes.front().PositionY;
        float maxX = minX + GraphCanvas::GetNodeWidth(model.Nodes.front());
        float maxY = minY + 240.f;
        for (const auto& n : model.Nodes)
        {
            minX = std::min(minX, n.PositionX);
            minY = std::min(minY, n.PositionY);
            maxX = std::max(maxX, n.PositionX + GraphCanvas::GetNodeWidth(n));
            maxY = std::max(maxY, n.PositionY + 240.f);
        }
        for (const auto& f : m_Frames)
        {
            minX = std::min(minX, f.Area.X);
            minY = std::min(minY, f.Area.Y);
            maxX = std::max(maxX, f.Area.Right());
            maxY = std::max(maxY, f.Area.Bottom());
        }
        m_MinX = minX;
        m_MinY = minY;
        m_MaxX = std::max(minX + 1.f, maxX);
        m_MaxY = std::max(minY + 1.f, maxY);
        m_HasBounds = true;

        // Bucket nodes into a coarse grid so 11k+ boards draw instantaneously.
        constexpr int kGridW = 64;
        constexpr int kGridH = 40;
        std::vector<uint8_t> occupied(static_cast<size_t>(kGridW * kGridH), 0);
        const float invW = 1.f / (m_MaxX - m_MinX);
        const float invH = 1.f / (m_MaxY - m_MinY);
        const std::string selectedId = m_Canvas.Get() ? m_Canvas.Get()->GetSelectedNodeId() : std::string{};
        for (const auto& n : model.Nodes)
        {
            const float nx = (n.PositionX + GraphCanvas::GetNodeWidth(n) * 0.5f - m_MinX) * invW;
            const float ny = (n.PositionY + 120.f - m_MinY) * invH;
            if (!selectedId.empty() && n.Id == selectedId)
            {
                m_SelectedNorm = {Math::Clamp01(nx), Math::Clamp01(ny)};
                m_SelectedFound = true;
            }
            const int gx = std::clamp(static_cast<int>(nx * kGridW), 0, kGridW - 1);
            const int gy = std::clamp(static_cast<int>(ny * kGridH), 0, kGridH - 1);
            auto& cell = occupied[static_cast<size_t>(gy * kGridW + gx)];
            if (!cell)
            {
                cell = 1;
                m_Cells.push_back({(static_cast<float>(gx) + 0.5f) / kGridW,
                                   (static_cast<float>(gy) + 0.5f) / kGridH});
            }
        }
        MarkDirty(VisualDirty);
    }

    void UpdateSelection(const Graph::Node* selected)
    {
        bool found = false;
        Mathematics::Vector2 norm{};
        if (selected && m_HasBounds)
        {
            const float invW = 1.f / (m_MaxX - m_MinX);
            const float invH = 1.f / (m_MaxY - m_MinY);
            const float nx = (selected->PositionX + GraphCanvas::GetNodeWidth(*selected) * 0.5f - m_MinX) * invW;
            const float ny = (selected->PositionY + 120.f - m_MinY) * invH;
            norm = {Math::Clamp01(nx), Math::Clamp01(ny)};
            found = true;
        }
        if (found != m_SelectedFound || (found && (norm.x != m_SelectedNorm.x || norm.y != m_SelectedNorm.y)))
        {
            m_SelectedFound = found;
            m_SelectedNorm = norm;
            MarkDirty(VisualDirty);
        }
    }

    void OnGeneratePrimitives(UI::PrimitiveEmitContext& ctx, const ResolvedStyle& style,
                              float x, float y, float w, float h) override
    {
        float scale = 1.f, drawW = 0.f, drawH = 0.f, ox = 0.f, oy = 0.f;
        if (!m_HasBounds || !ComputeMapping(x, y, w, h, scale, drawW, drawH, ox, oy))
            return;
        const float cs = ctx.ContentScale;
        const uint32_t nodeFill = UI::PackFromARGB(0x88AEB6C4u);
        const uint32_t accent = UI::PackFromARGB(UI::ResolveAccentArgb(style));
        const uint32_t viewFill = UI::PackFromARGB(0x22FFFFFFu);
        const uint32_t viewBorder = UI::PackFromARGB(0xEEFFFFFFu);

        for (const auto& f : m_Frames)
        {
            const float fx = ox + (f.Area.X - m_MinX) * scale;
            const float fy = oy + (f.Area.Y - m_MinY) * scale;
            const float fw = std::max(2.f, f.Area.Width * scale);
            const float fh = std::max(2.f, f.Area.Height * scale);
            const uint32_t frameFill = UI::PackFromARGB(0x2E000000u | (f.Rgb & 0x00FFFFFFu));
            ctx.Emit(UI::MakeRect(fx * cs, fy * cs, fw * cs, fh * cs, frameFill, 1.f * cs, 1.f * cs, 1.f * cs, 1.f * cs));
        }

        const float dotW = std::max(2.f, drawW / 64.f);
        const float dotH = std::max(2.f, drawH / 40.f);
        for (const auto& c : m_Cells)
        {
            const float dx = ox + c.x * drawW - dotW * 0.5f;
            const float dy = oy + c.y * drawH - dotH * 0.5f;
            ctx.Emit(UI::MakeRect(dx * cs, dy * cs, dotW * cs, dotH * cs, nodeFill));
        }

        if (m_SelectedFound)
        {
            const float sx = ox + m_SelectedNorm.x * drawW - 3.f;
            const float sy = oy + m_SelectedNorm.y * drawH - 3.f;
            ctx.Emit(UI::MakeRect(sx * cs, sy * cs, 6.f * cs, 6.f * cs, accent, 3.f * cs, 3.f * cs, 3.f * cs, 3.f * cs));
        }

        float vx0 = 0.f, vy0 = 0.f, vw = 0.f, vh = 0.f, viewCenterGx = 0.f, viewCenterGy = 0.f;
        if (ComputeViewportRect(x, y, w, h, scale, ox, oy, vx0, vy0, vw, vh, viewCenterGx, viewCenterGy))
        {
            // Distinct hollow white rectangle (sharp corners) so zoom-in never mimics the blue selected-node dot.
            auto vp = UI::MakeRect(vx0 * cs, vy0 * cs, vw * cs, vh * cs, viewFill);
            UI::AddBorder(vp, 1.5f * cs, viewBorder);
            ctx.Emit(vp);
        }
    }

private:
    bool ComputeMapping(float x, float y, float w, float h,
                        float& outScale, float& outDrawW, float& outDrawH,
                        float& outOx, float& outOy) const
    {
        if (w <= 4.f || h <= 4.f)
            return false;
        constexpr float kPad = 8.f;
        const float bw = std::max(1.f, m_MaxX - m_MinX);
        const float bh = std::max(1.f, m_MaxY - m_MinY);
        const float scale = std::min((w - kPad * 2.f) / bw, (h - kPad * 2.f) / bh);
        if (scale <= 0.f)
            return false;
        outScale = scale;
        outDrawW = bw * scale;
        outDrawH = bh * scale;
        outOx = x + (w - outDrawW) * 0.5f;
        outOy = y + (h - outDrawH) * 0.5f;
        return true;
    }

    bool ComputeViewportRect(float x, float y, float w, float h, float scale, float ox, float oy,
                             float& outVx0, float& outVy0, float& outVw, float& outVh,
                             float& outCenterGx, float& outCenterGy) const
    {
        auto* canvas = m_Canvas.Get();
        if (!canvas)
            return false;
        float panX = 0.f, panY = 0.f, zoom = 1.f;
        canvas->GetPanZoom(panX, panY, zoom);
        const float cw = canvas->GetLayoutWidth();
        const float ch = canvas->GetLayoutHeight();
        if (zoom <= 0.001f || cw <= 1.f || ch <= 1.f)
            return false;
        const float gx0 = -panX / zoom;
        const float gy0 = -panY / zoom;
        const float gx1 = (cw - panX) / zoom;
        const float gy1 = (ch - panY) / zoom;
        constexpr float kMinViewW = 12.f;
        constexpr float kMinViewH = 8.f;
        float vw = std::max(kMinViewW, (gx1 - gx0) * scale);
        float vh = std::max(kMinViewH, (gy1 - gy0) * scale);
        vw = std::min(vw, w - 4.f);
        vh = std::min(vh, h - 4.f);
        const float centerGx = (gx0 + gx1) * 0.5f;
        const float centerGy = (gy0 + gy1) * 0.5f;
        const float vcx = ox + (centerGx - m_MinX) * scale;
        const float vcy = oy + (centerGy - m_MinY) * scale;
        outVx0 = std::clamp(vcx - vw * 0.5f, x + 2.f, x + w - 2.f - vw);
        outVy0 = std::clamp(vcy - vh * 0.5f, y + 2.f, y + h - 2.f - vh);
        outVw = vw;
        outVh = vh;
        outCenterGx = centerGx;
        outCenterGy = centerGy;
        return true;
    }

    WeakRef<GraphCanvas> m_Canvas;
    JumpCallback m_OnJump;
    std::vector<MinimapFrameEntry> m_Frames;
    std::vector<Mathematics::Vector2> m_Cells;
    Mathematics::Vector2 m_SelectedNorm{};
    float m_MinX = 0.f, m_MinY = 0.f, m_MaxX = 1.f, m_MaxY = 1.f;
    bool m_HasBounds = false;
    bool m_SelectedFound = false;
    bool m_Dragging = false;
    bool m_HasLastJump = false;
    float m_LastJumpX = 0.f;
    float m_LastJumpY = 0.f;
    float m_GrabOffsetGx = 0.f;
    float m_GrabOffsetGy = 0.f;
    bool m_HasSmoothTarget = false;
    float m_TargetGx = 0.f;
    float m_TargetGy = 0.f;
    std::chrono::steady_clock::time_point m_LastStepTime{};
};

constexpr WireStyleOption kWireStyles[] = {
    {GraphCanvas::WireStyle::Curved, "Curved", "Curved"},
    {GraphCanvas::WireStyle::Straight, "Straight", "Straight"},
    {GraphCanvas::WireStyle::Orthogonal, "Orthogonal", "Right Angle"}
};

int WireStyleIndex(const Graph::Model& graph)
{
    const auto fallback = graph.Extensions.GetBool(kStraightWires) ? "Straight" : "Curved";
    const auto value = graph.Extensions.GetString(kWireStyle, fallback);
    const auto option = std::ranges::find(kWireStyles, value, &WireStyleOption::Value);
    return option == std::end(kWireStyles) ? 0 : static_cast<int>(option - std::begin(kWireStyles));
}

void RegisterNodeTypes()
{
    auto& registry = GraphNodeRegistry::Get();
    registry.Register(kGraphKind, {.TypeId = kPrompt, .DisplayName = "Prompt", .Category = "Input",
        .Ports = {{.Id = kPromptPort, .Direction = PortDirection::Out, .DataType = "prompt", .DisplayName = "Prompt"}}, .IconStem = "prompt"});
    registry.Register(kGraphKind, {.TypeId = kReference, .DisplayName = "Reference Image", .Category = "Input",
        .Ports = {{.Id = kImagePort, .Direction = PortDirection::Out, .DataType = "image", .DisplayName = "Image"}}, .IconStem = "image"});
    registry.Register(kGraphKind, {.TypeId = kNote, .DisplayName = "Note", .Category = "Canvas", .IconStem = "note"});
    registry.Register(kGraphKind, {.TypeId = kAsset, .DisplayName = "Asset", .Category = "Input", .IconStem = "asset"});
    registry.Register(kGraphKind, {.TypeId = kGenerate, .DisplayName = "Generate Image", .Category = "Image",
        .Ports = {
            {.Id = kPromptPort, .Direction = PortDirection::In, .DataType = "prompt", .DisplayName = "Prompt"},
            {.Id = kReferencePort, .Direction = PortDirection::In, .DataType = "image", .DisplayName = "Reference"},
            {.Id = kImagePort, .Direction = PortDirection::Out, .DataType = "image", .DisplayName = "Image"}}, .IconStem = "create-image"});
    registry.Register(kGraphKind, {.TypeId = kGenerateVideo, .DisplayName = "Generate Video", .Category = "Video",
        .Ports = {
            {.Id = kPromptPort, .Direction = PortDirection::In, .DataType = "prompt", .DisplayName = "Prompt"},
            {.Id = kReferencePort, .Direction = PortDirection::In, .DataType = "image", .DisplayName = "First frame"},
            {.Id = kVideoPort, .Direction = PortDirection::Out, .DataType = "video", .DisplayName = "Video"}}, .IconStem = "video"});
    registry.Register(kGraphKind, {.TypeId = kGenerate3D, .DisplayName = "Generate 3D", .Category = "3D",
        .Ports = {
            {.Id = kPromptPort, .Direction = PortDirection::In, .DataType = "prompt", .DisplayName = "Prompt"},
            {.Id = kReferencePort, .Direction = PortDirection::In, .DataType = "image", .DisplayName = "Reference"},
            {.Id = kModelPort, .Direction = PortDirection::Out, .DataType = "model", .DisplayName = "Model"}}, .IconStem = "3d"});
}

const bool s_Registered = [] {
    EditorPanelRegistry::Get().RegisterPanelType({
        .TypeKey = "LucAiCanvasPanel",
        .Factory = [] { return std::make_unique<LucAiCanvasPanel>(); },
        .DefaultAnchorPanelId = "SceneView"
    });
    return true;
}();

std::string NodeName(const Graph::Node& node)
{
    const auto name = Parameter(node, kName);
    if (!name.empty())
        return name;
    const auto* meta = GraphNodeRegistry::Get().Find(kGraphKind, node.TypeId);
    return meta ? meta->DisplayName : node.TypeId;
}

Graph::Node MakeNode(std::string id, const char* type, float x)
{
    return GraphNodeRegistry::Get().CreateNode(kGraphKind, type, std::move(id), x, 0.0f);
}

std::string InputsSummary(const Graph::Model& graph, const Graph::Node& node)
{
    std::string detail;
    for (const auto& link : graph.Links)
    {
        if (link.TargetNodeId != node.Id)
            continue;
        if (const auto* source = graph.FindNode(link.SourceNodeId))
        {
            if (!detail.empty())
                detail += " · ";
            const auto* label = link.TargetPortId == kPromptPort ? "Prompt from " :
                node.TypeId == kGenerateVideo ? "First frame from " : "Reference from ";
            detail += label + NodeName(*source);
        }
    }
    return detail.empty() ? (node.TypeId == kGenerate3D ? "Connect a prompt or reference image" : "Connect a prompt in Graph view") : detail;
}

void Show(UIElement* element, bool visible)
{
    if (!element)
        return;
    if (visible)
        element->RemoveClass("hidden");
    else
        element->AddClass("hidden");
}

const char* TaskIcon(const Graph::Node& node)
{
    if (node.TypeId == kPrompt)
        return "lucai-icon-prompt";
    if (node.TypeId == kGenerate3D)
        return "lucai-icon-model";
    if (node.TypeId == kGenerateVideo)
        return "lucai-icon-video";
    if (node.TypeId == kReference || node.TypeId == kAsset)
    {
        const auto file = PathFromUtf8(Parameter(node, kFile));
        if (IsAudioFile(file))
            return "lucai-icon-audio";
        const auto ext = LowerCaseExtension(file);
        if (ext == ".mp4" || ext == ".mov" || ext == ".webm" || ext == ".mkv")
            return "lucai-icon-video";
        if (ext == ".glb" || ext == ".gltf" || ext == ".fbx" || ext == ".obj")
            return "lucai-icon-model";
        return "lucai-icon-image";
    }
    return "lucai-icon-generate";
}

const char* TaskStateClass(std::string_view state)
{
    if (state == "Done" || state == "Image saved" || state == "Video saved" || state == "Model saved" || state == "Ready")
        return "state-done";
    if (state == "Running")
        return "state-busy";
    if (state == "Failed")
        return "state-failed";
    if (state == "Needs input" || state == "Blocked")
        return "state-attention";
    return "state-waiting";
}

void SetClass(UIElement* element, const char* name, bool enabled)
{
    if (!element)
        return;
    if (enabled)
        element->AddClass(name);
    else
        element->RemoveClass(name);
}

void ReplacePreview(UIElement& host, const std::filesystem::path& file)
{
    host.RemoveAllChildren();
    const auto& show = GetEditorAssetActions().ShowThumbnail;
    if (!show || file.empty())
        return;
    auto* target = BoardLayout::Mount(host, BoardLayout(host.GetOwnerManager()).Create("PreviewPicture"));
    if (!target)
        return;
    show(*target, file, 512);
}

std::string ReferenceDate(std::string_view timestamp, bool compact = false)
{
    if (timestamp.size() < 16 || timestamp[10] != 'T')
        return "Save time unavailable";
    const auto date = compact ? timestamp.substr(5, 5) : timestamp.substr(0, 10);
    return std::string(date) + " " + std::string(timestamp.substr(11, 5)) + " UTC";
}

std::string ReferenceAuthor(const CanvasBoardCollaboration::ReferenceVersion& version)
{
    return version.Author.empty() ? "Unknown author" : version.Author;
}

std::filesystem::path ExistingImage(const std::filesystem::path& root, const std::filesystem::path& relative)
{
    const auto file = ResolveCanvasReference(root, relative);
    std::error_code error;
    return std::filesystem::is_regular_file(file, error) && !error ? file : std::filesystem::path{};
}

void SetLabel(Label* label, const std::string& text)
{
    if (label)
        label->SetText(text);
}
} // namespace

LucAiCanvasPanel::LucAiCanvasPanel()
    : AssetBoundDockPanel(kTitle, kAssetSource, kLayoutPath, kStylePath)
{
    static const bool registered = [] { RegisterNodeTypes(); return true; }();
    (void)registered;
}

LucAiCanvasPanel::~LucAiCanvasPanel()
{
    StopPromptDictation(/*commit=*/false);
    CloseFullscreenImage();
    m_HistoryChanged.Reset();
    m_TextEdit.Commit();
    m_MoveEdit.Commit();
    if (m_TextResize)
        m_TextResize->Undo.Commit();
    m_ContextMenu.reset();
    if (m_Cancel)
        m_Cancel->store(true);
    if (m_Job.IsValid())
        m_Job.Cancel();
    if (m_OhMyGameSyncCancel)
        m_OhMyGameSyncCancel->store(true);
    if (m_OhMyGameSyncJob.IsValid())
        m_OhMyGameSyncJob.Cancel();
}

void LucAiCanvasPanel::SetUndoRedoService(UndoRedoService* undo)
{
    if (m_Undo == undo)
        return;

    m_HistoryChanged.Reset();
    m_Undo = undo;
    if (m_Undo)
        m_HistoryChanged = m_Undo->HistoryChanged().Subscribe([this] { RefreshHistoryButtons(); });
    RefreshHistoryButtons();
}

UndoRedoService::SnapshotTarget LucAiCanvasPanel::MakeHistoryTarget()
{
    struct Board
    {
        WeakRef<LucAiCanvasPanel> Panel;
        std::filesystem::path Workflow;
    };
    using Snapshot = UndoRedoService::SnapshotTarget::Snapshot;
    return UndoRedoService::SnapshotTarget(Board{MakeWeakRef(this), m_WorkflowPath},
        [](const Board& board, Snapshot& output) {
            const auto* panel = board.Panel.Get();
            if (!panel || panel->m_WorkflowPath != board.Workflow)
                return false;
            auto model = panel->m_Graph;
            model.Viewport = {};
            const auto json = Graph::ToJson(model);
            output.assign(json.begin(), json.end());
            return true;
        },
        [](const Board& board, const Snapshot& input) {
            auto* panel = board.Panel.Get();
            if (!panel || panel->m_WorkflowPath != board.Workflow || panel->m_Cancel)
                return false;
            Graph::Model model;
            if (!Graph::FromJson(std::string(input.begin(), input.end()), model) || model.KindId != kGraphKind)
                return false;

            panel->ApplyBoardModel(std::move(model));
            return true;
        }, nullptr, nullptr, nullptr, nullptr, nullptr,
        [](const Board& board, const Snapshot& expected, const Snapshot& desired) {
            auto* panel = board.Panel.Get();
            if (!panel || panel->m_WorkflowPath != board.Workflow || panel->m_Cancel)
                return false;
            Graph::Model base;
            Graph::Model after;
            if (!Graph::FromJson(std::string(expected.begin(), expected.end()), base) ||
                !Graph::FromJson(std::string(desired.begin(), desired.end()), after))
                return false;
            auto current = panel->m_Graph;
            current.Viewport = {};
            if (Graph::ToJson(current) == Graph::ToJson(base))
            {
                panel->ApplyBoardModel(std::move(after));
                return true;
            }
            // Undo only the original edit. A peer can independently change the same graph.
            bool conflict = false;
            auto merged = MergeBoardChanges(base, after, panel->m_Graph, conflict);
            if (conflict)
            {
                panel->SetStatus("This edit overlaps a collaborator’s update and could not be undone or redone.");
                return false;
            }
            panel->ApplyBoardModel(std::move(merged));
            return true;
        });
}

void LucAiCanvasPanel::ApplyBoardModel(Graph::Model model)
{
    model.Viewport = m_Graph.Viewport;
    m_Graph = std::move(model);
    m_TaskStatus.Clear();
    m_FastPanPreviews.Clear();
    if (auto* canvas = m_Canvas.Get())
    {
        const bool grid = m_Graph.Extensions.GetBool(kShowGrid);
        const bool snap = m_Graph.Extensions.GetBool(kSnapToGrid, true);
        canvas->SetShowGrid(grid);
        canvas->SetSnapToGrid(snap);
        canvas->SetWheelScrollsVertically(m_Graph.Extensions.GetString(kBoardLayout, "Custom") == "Vertical Strip");
        RefreshWireSettings();
        RefreshMinimapVisibility();
        SetClass(FindById("LucAiGrid"_sid), "lucai-view-active", grid);
        SetClass(FindById("LucAiSnap"_sid), "lucai-view-active", snap);
        canvas->ReconcileStateWithModel();
    }
    OnGraphChanged();
}

bool LucAiCanvasPanel::ApplySharedBoard(Graph::Model model, bool conflict)
{
    std::error_code error;
    std::filesystem::create_directories(m_WorkflowPath.parent_path(), error);
    if (error)
        return false;
    std::filesystem::path recovery;
    if (conflict)
    {
        recovery = m_WorkflowPath.parent_path() / ("LucAiCanvas-conflict-" + GUID::Generate().ToCompactString() + ".graph");
        auto previous = m_Graph;
        if (auto* canvas = m_Canvas.Get())
            canvas->GetPanZoom(previous.Viewport.PanX, previous.Viewport.PanY, previous.Viewport.Zoom);
        if (!FileSystem::ReplaceFileContents(recovery, Graph::ToJson(previous)))
            return false;
    }
    model.Viewport = m_Graph.Viewport;
    if (auto* canvas = m_Canvas.Get())
        canvas->GetPanZoom(model.Viewport.PanX, model.Viewport.PanY, model.Viewport.Zoom);
    if (const auto grid = m_Graph.Extensions.find(kShowGrid); grid != m_Graph.Extensions.end())
        model.Extensions[kShowGrid] = grid->second;
    if (const auto snap = m_Graph.Extensions.find(kSnapToGrid); snap != m_Graph.Extensions.end())
        model.Extensions[kSnapToGrid] = snap->second;
    if (!FileSystem::ReplaceFileContents(m_WorkflowPath, Graph::ToJson(model)))
        return false;
    m_Graph.Viewport = model.Viewport;
    ApplyBoardModel(std::move(model));
    m_Dirty = false;
    if (conflict)
        SetStatus("A collaborator changed the same data. Your previous board was saved as " + PathToUtf8(recovery.filename()) + ".");
    else
        SetStatus("AI Board updated from the session.");
    return true;
}

void LucAiCanvasPanel::UpdateCollaboration()
{
    auto* label = FindById<Label>("LucAiCollaborationStatus"_sid).Get();
    auto* original = FindById<Button>("LucAiOriginalVideo"_sid).Get();
    const auto connection = m_Session ? m_Session->GetBoardConnection(m_ProjectRoot) : std::nullopt;
    if (auto* shared = FindById("LucAiSharedBoard"_sid))
        shared->SetEnabled(!m_Cancel && (connection.has_value() || !m_Session || !m_Session->IsStarted()));
    if (!m_SharedBoardId.empty() && ((connection && connection->BoardId != m_SharedBoardId) ||
        (!connection && m_SharedBoardId != "local")) && !m_Cancel)
        SwitchBoard({});
    const bool readOnly = !m_SharedBoardId.empty() && connection && !connection->CanEdit;
    if (readOnly != m_BoardReadOnly)
    {
        m_BoardReadOnly = readOnly;
        RefreshRunControls();
    }
    if (m_SharedBoardId.empty() || !connection || connection->BoardId != m_SharedBoardId || !m_WorkflowReadable)
    {
        m_Collaboration.reset();
        Show(label, false);
        Show(original, false);
        return;
    }
    if (!m_Collaboration)
        m_Collaboration = std::make_unique<CanvasBoardCollaboration>(EngineCore::GetInstance().GetJobSystem());
    const auto* selected = SelectedNode();
    if (selected && selected->TypeId == kReference)
    {
        m_Collaboration->InspectReference(PathFromUtf8(Parameter(*selected, kFile)), m_Comparing ?
            std::vector{ComparedItem(true), ComparedItem(false)} : std::vector<std::string>{});
    }
    else
        m_Collaboration->InspectReference({}, {});

    const auto* manager = GetOwnerManager();
    const bool stable = !m_Cancel && !m_TextEdit && !m_MoveEdit && !m_TextResize &&
                        (!manager || !manager->IsMouseCaptured());
    m_Collaboration->Update(m_ProjectRoot, *connection, m_Graph, stable,
        [this](Graph::Model model, bool conflict) { return ApplySharedBoard(std::move(model), conflict); },
        [this] {
            m_PreviewPath.clear();
            m_ListDirty = m_ResultsDirty = m_SelectionDirty = true;
            if (auto* canvas = m_Canvas.Get())
                canvas->RebuildNodeWidgets();
        });
    if (auto notice = m_Collaboration->TakeMediaNotice(); !notice.empty())
        SetStatus(notice);
    using OriginalAction = CanvasBoardCollaboration::OriginalAction;
    const auto action = !m_Cancel && selected && selected->TypeId == kGenerateVideo ?
        m_Collaboration->GetOriginalAction(m_ProjectRoot, PathFromUtf8(OutputParameter(*selected))) :
        OriginalAction::None;
    Show(original, action != OriginalAction::None && (action != OriginalAction::Share || !m_BoardReadOnly));
    if (original && action != OriginalAction::None)
    {
        const auto* text = action == OriginalAction::Share ? "Share Original" : "Download Original";
        if (original->GetText() != text)
            original->SetText(text);
    }
    Show(label, true);
    if (label)
    {
        const auto status = m_Collaboration->Status();
        if (label->GetText() != status)
            label->SetText(std::string(status));
    }
}

void LucAiCanvasPanel::Edit(std::string title, std::function<void()> mutate)
{
    if (m_BoardReadOnly) return;
    if (!m_Undo)
    {
        mutate();
        return;
    }
    auto edit = m_Undo->BeginInteractiveEdit(std::move(title), MakeHistoryTarget());
    if (edit)
    {
        edit.Preview(std::move(mutate));
        edit.Commit();
    }
}

void LucAiCanvasPanel::EditText(std::string title, std::string key, std::function<void()> mutate)
{
    if (m_BoardReadOnly) return;
    const auto* manager = GetOwnerManager();
    const auto focus = manager ? manager->GetFocusedElementId() : std::string{};
    if (!m_Undo || focus.empty())
    {
        Edit(std::move(title), std::move(mutate));
        return;
    }
    if (!m_TextEdit || m_TextEditKey != key || m_TextEditorFocus != focus)
    {
        m_TextEdit = m_Undo->BeginInteractiveEdit(std::move(title), MakeHistoryTarget());
        m_TextEditKey = std::move(key);
        m_TextEditorFocus = focus;
    }
    if (m_TextEdit)
        m_TextEdit.Preview(std::move(mutate));
}

void LucAiCanvasPanel::OnLayoutBound()
{
    LoadWorkflow();
    BindLayout();
}

void LucAiCanvasPanel::OnLayoutReconciled()
{
    BindLayout();
}

void LucAiCanvasPanel::BindLayout()
{
    if (auto* host = FindById("LucAiGraphHost"_sid); host && !m_Canvas.Get())
    {
        m_FrameWidgets.Clear();
        m_FrameOutlines.Clear();
        m_HighlightedSelectionId.clear();
        auto canvas = std::make_unique<GraphCanvas>(nullptr);
        canvas->SetNodeFactory([this] {
            auto node = std::make_unique<LucAiGraphNode>(BoardLayout(GetOwnerManager()), m_ProjectRoot,
                [this](const std::string& id, const std::string& value) { EditNodePrompt(id, value); },
                [this](const std::string& id, const std::string& value) {
                    PostSafeAction([this, id, value] {
                        auto* active = m_Canvas.Get();
                        if (!active || m_Cancel || m_BoardReadOnly)
                            return;
                        const auto& selected = active->GetSelectedNodeIds();
                        Edit("Change automatic upscaling", [&] {
                            for (auto& node : m_Graph.Nodes)
                            {
                                if (IsGenerator(node) && (node.Id == id || (selected.contains(id) && selected.contains(node.Id))))
                                    node.Parameters[kAutoUpscale] = value;
                            }
                            OnGraphChanged();
                            active->RefreshBoundNodeValues();
                        });
                    });
                },
                [this](const std::string& id, const std::string& file) {
                    PostSafeAction([this, id, file] { SelectNodeTake(id, file); });
                },
                [this](const std::string& id, const std::string& file) {
                    PostSafeAction([this, id, file] {
                        auto* node = m_Graph.FindNode(id);
                        if (!node || m_Cancel)
                            return;
                        Edit("Check take for Editroom", [&] {
                            ToggleTakeCheck(*node, file);
                            if (auto* active = m_Canvas.Get())
                                active->RefreshBoundNodeValues();
                            OnGraphChanged();
                        });
                    });
                },
                [this](const std::string& id) {
                    PostSafeAction([this, id] {
                        const auto* node = m_Graph.FindNode(id);
                        if (!m_Cancel && node && IsGenerator(*node))
                        {
                            SelectTask(id);
                            StartRun(true, false);
                        }
                    });
                },
                [this](const std::string& id) { PostSafeAction([this, id] { ChooseReference(id); }); },
                [this](const std::string& id, TextResizePhase phase, Mathematics::Vector2 delta) {
                    return ResizeTextNode(id, phase, delta);
                },
                [this](const std::string& id, const std::filesystem::path& file) {
                    PostSafeAction([this, id, file] {
                        if (LowerCaseExtension(file) == ".mp4")
                        {
                            SelectTask(id);
                            RefreshSelection();
                            PlayPreview(true, false);
                        }
                        else
                            ShowFullscreenImage(file);
                    });
                },
                [this](const std::string& id) -> NodeRunState {
                    const bool running = m_Cancel != nullptr;
                    bool nodeActive = false;
                    if (running)
                    {
                        for (size_t i = m_NextTask; i < m_Tasks.size(); ++i)
                        {
                            if (m_Tasks[i].NodeId == id)
                            {
                                nodeActive = true;
                                break;
                            }
                        }
                    }
                    return {
                        .AnyRunning = running,
                        .NodeActive = nodeActive,
                        .Paused = m_PauseQueue,
                        .Stopping = running && m_Cancel->load()
                    };
                },
                [this] { PostSafeAction([this] { TogglePauseQueue(); }); },
                [this] { PostSafeAction([this] { StopRun(); }); },
                [this](const std::string& id, const std::filesystem::path& file, UIElement* image, Button* play,
                       Label* subtitle, const std::string& subtitleLang) {
                    PostSafeAction([this, id, file, imageRef = MakeWeakRef(image), playRef = MakeWeakRef(play),
                                    subRef = MakeWeakRef(subtitle), subtitleLang] {
                        auto* manager = GetOwnerManager();
                        auto* root = manager ? manager->GetRootElement() : nullptr;
                        auto* player = root ? dynamic_cast<VideoPlayerModal*>(root->FindById("EditorVideoPlayer"_sid)) : nullptr;
                        auto* target = imageRef.Get();
                        if (!player || !target || LowerCaseExtension(file) != ".mp4")
                            return;
                        SelectTask(id);
                        if (const auto* node = m_Graph.FindNode(id))
                        {
                            std::vector<std::string> revs;
                            const auto primary = TaskOutput(*node);
                            if (LowerCaseExtension(primary) == ".mp4")
                                revs.push_back(PathToUtf8(primary));
                            for (const auto& take : OutputTakes(*node))
                            {
                                const auto p = ResolveCanvasOutput(m_ProjectRoot, PathFromUtf8(take));
                                const auto utf8 = PathToUtf8(p);
                                if (LowerCaseExtension(p) == ".mp4" &&
                                    std::find(revs.begin(), revs.end(), utf8) == revs.end())
                                    revs.push_back(utf8);
                            }
                            player->SetTakeRevisions(revs);
                        }
                        player->Preview(PathToUtf8(file), target, playRef.Get(), false, false, subRef.Get(), subtitleLang);
                    });
                },
                [this](float x, float y, const std::string& id, const std::filesystem::path& file) {
                    PostSafeAction([this, x, y, id, file] { OpenMediaContextMenu({x, y}, id, file); });
                },
                [this](const std::string& id, const std::string& lang) {
                    PostSafeAction([this, id, lang] {
                        if (auto* node = m_Graph.FindNode(id); node && !m_Cancel && !m_BoardReadOnly)
                        {
                            Edit("Change subtitle language", [&] {
                                node->Parameters[kSubtitleLanguage] = lang;
                                OnGraphChanged();
                            });
                            auto* manager = GetOwnerManager();
                            auto* root = manager ? manager->GetRootElement() : nullptr;
                            if (auto* player = root ? dynamic_cast<VideoPlayerModal*>(root->FindById("EditorVideoPlayer"_sid)) : nullptr)
                                player->SetSubtitleLanguage(lang);
                        }
                    });
                });
            node->SetOnMediaRightPress([this](const std::string& id, const std::filesystem::path& file, float x, float y) {
                m_PendingContextMedia = {id, file, x, y};
            });
            m_MountedNodeWidgets.push_back(MakeWeakRef(node.get()));
            return node;
        });
        canvas->SetModel(&m_Graph);
        canvas->SetPanZoom(m_Graph.Viewport.PanX, m_Graph.Viewport.PanY, m_Graph.Viewport.Zoom);
        canvas->SetShowGrid(m_Graph.Extensions.GetBool(kShowGrid));
        canvas->SetSnapToGrid(m_Graph.Extensions.GetBool(kSnapToGrid, true));
        canvas->SetWheelScrollsVertically(m_Graph.Extensions.GetString(kBoardLayout, "Custom") == "Vertical Strip");
        canvas->SetFocusable(true);
        canvas->SetOnRequestContextMenu([this](float x, float y, bool, const std::string& id) {
            PostSafeAction([this, x, y, id] { OpenCreateMenu({x, y}, id); });
        });
        canvas->SetOnRequestWireDropMenu([this](const GraphCanvas::WireDrop& drop) { OnWireDrop(drop); });
        canvas->SetOnSelectionChanged([this](const std::string&) { m_SelectionDirty = m_FramesDirty = true; });
        canvas->SetOnLinkSelected([this](const std::string&) { m_SelectionDirty = true; });
        canvas->SetIdGenerator([] { return GUID::Generate().ToCompactString(); });
        canvas->SetOnGraphChanged([this] { OnGraphChanged(); });
        canvas->SetUndoScope([this](const std::string& title, std::function<void()> mutate) {
            if (!m_Cancel)
                Edit(title, std::move(mutate));
        });
        canvas->SetOnNodeDragStarted([this] { BeginNodeMove(); });
        canvas->SetOnNodeDragEnded([this] { EndNodeMove(); });
        canvas->SetOnGeometryChanged([this] {
            RefreshFrames(false);
            RefreshFloatingZoom();
            if (auto* map = m_Minimap.Get())
                map->MarkDirty(UIElement::VisualDirty);
        });
        canvas->SetFrameSafeInsets(0.f, 0.f, 0.f, 72.f);
        canvas->SetFastPanPreviewProvider([this](const Graph::Node& node) {
            return ResolveFastPanPreviewPath(node);
        });
        const auto initialResult = std::ranges::find_if(m_Graph.Nodes, [this](const Graph::Node& node) {
            return IsGenerator(node) && !TaskOutput(node).empty();
        });
        if (initialResult != m_Graph.Nodes.end())
            canvas->SetSelectedNodeId(initialResult->Id);
        const BoardLayout layout(GetOwnerManager());
        auto frames = layout.Create("FrameLayer");
        auto outlines = layout.Create("FrameLayer");
        if (!frames || !outlines)
            return;
        m_FrameOutlineLayer = MakeWeakRef(BoardLayout::Mount(*canvas, std::move(outlines), true));
        m_FrameLayer = MakeWeakRef(BoardLayout::Mount(*canvas, std::move(frames), true));
        m_FramesDirty = true;
        m_Canvas = MakeWeakRef(canvas.get());
        BoardLayout::Mount(*host, std::move(canvas));
        if (auto* mapHost = FindById("LucAiMinimapHost"_sid))
        {
            mapHost->RemoveAllChildren();
            auto map = std::make_unique<MinimapOverlay>(m_Canvas, [this](float gx, float gy, bool dragging) {
                auto* active = m_Canvas.Get();
                if (!active)
                    return;
                float panX = 0.f, panY = 0.f, zoom = 1.f;
                active->GetPanZoom(panX, panY, zoom);
                const float cw = active->GetLayoutWidth();
                const float ch = active->GetLayoutHeight();
                active->SetPanZoom(cw * 0.5f - gx * zoom, ch * 0.5f - gy * zoom, zoom, dragging);
            });
            m_Minimap = MakeWeakRef(static_cast<UIElement*>(map.get()));
            BoardLayout::Mount(*mapHost, std::move(map));
        }
        RefreshFrames(true);
        RefreshMinimap();
        RefreshMinimapVisibility();
        RefreshRevisionMenu();
        SetCanvasPanTool(m_PanToolActive);
        RefreshFloatingZoom();
    }

    auto bindSidebarResize = [this](StringId handleId, StringId targetId, bool growRight) {
        auto* handle = FindById(handleId);
        auto* target = FindById(targetId);
        if (!handle || !target)
            return;
        struct DragState { bool Active = false; float StartX = 0.f; float StartW = 0.f; };
        auto state = std::make_shared<DragState>();
        handle->RegisterEventHandler(kEventMouseDown, [handle, targetRef = MakeWeakRef(target), state](UIEvent& e) {
            if (e.Button != 0)
                return;
            auto* pane = targetRef.Get();
            if (!pane)
                return;
            state->Active = true;
            state->StartX = e.X;
            state->StartW = pane->GetLayoutWidth();
            e.Capture(handle);
            e.Stop();
        });
        handle->RegisterEventHandler(kEventMouseMove, [this, targetRef = MakeWeakRef(target), state, growRight](UIEvent& e) {
            if (!state->Active)
                return;
            auto* pane = targetRef.Get();
            if (!pane)
                return;
            const float delta = growRight ? (e.X - state->StartX) : (state->StartX - e.X);
            const float nextW = std::clamp(state->StartW + delta, 140.f, 640.f);
            pane->Style().Set(Style::Width, StyleLength::Px(nextW));
            pane->MarkDirty(UIElement::LayoutDirty | UIElement::VisualDirty);
            if (auto* map = m_Minimap.Get())
                map->MarkDirty(UIElement::VisualDirty);
            e.Stop();
        });
        handle->RegisterEventHandler(kEventMouseUp, [state](UIEvent& e) {
            if (!state->Active)
                return;
            state->Active = false;
            e.Stop();
        });
    };
    bindSidebarResize("LucAiListResize"_sid, "LucAiListHost"_sid, true);
    bindSidebarResize("LucAiDetailsResize"_sid, "LucAiDetails"_sid, false);

    auto scroll = FindById<ScrollView>("LucAiInspectorScroll"_sid).Get();
    auto* inspector = FindById("LucAiInspectorContent"_sid);
    if (scroll && inspector && inspector->GetParent() == scroll)
        scroll->AddContent(scroll->TakeChild(inspector));
    if (auto* settings = FindById("LucAiTaskSettings"_sid); inspector && settings && settings->GetParent() == inspector)
    {
        auto section = std::make_unique<InspectorSection>("Task settings");
        section->SetId("LucAiTaskSection");
        section->SetShowEnabledToggle(false);
        section->HideOptions();
        BoardLayout::Mount(*section->GetContentRoot(), inspector->TakeChild(settings));
        BoardLayout::Mount(*inspector, std::move(section));
    }

    auto bind = [this](StringId id, auto action) {
        if (auto button = FindById<Button>(id).Get())
            button->SetOnClick([this, action](UIEvent&) { PostSafeAction(action); });
    };
    bind("LucAiGraphView"_sid, [this] { SelectView(false); });
    bind("LucAiListView"_sid, [this] { SelectView(true); });
    bind("LucAiToggleTasks"_sid, [this] {
        auto* listHost = FindById("LucAiListHost"_sid);
        auto* listResize = FindById("LucAiListResize"_sid);
        const bool show = listHost && listHost->HasClass("hidden");
        SetClass(listHost, "hidden", !show);
        SetClass(listResize, "hidden", !show);
        SetClass(FindById("LucAiToggleTasks"_sid), "lucai-view-active", show);
        if (auto* map = m_Minimap.Get())
            map->MarkDirty(UIElement::VisualDirty);
    });
    bind("LucAiToggleInspector"_sid, [this] {
        auto* details = FindById("LucAiDetails"_sid);
        auto* detailsResize = FindById("LucAiDetailsResize"_sid);
        const bool show = details && details->HasClass("hidden");
        SetClass(details, "hidden", !show);
        SetClass(detailsResize, "hidden", !show);
        SetClass(FindById("LucAiToggleInspector"_sid), "lucai-view-active", show);
        if (auto* map = m_Minimap.Get())
            map->MarkDirty(UIElement::VisualDirty);
    });
    if (auto* picker = FindById<Dropdown>("LucAiLayout"_sid).Get())
    {
        picker->SetOptionsFromLabels({"Custom", "Auto", "Strip", "Vertical Strip"});
        picker->SetOnValueChanged([this](const std::string& value) {
            auto* canvas = m_Canvas.Get();
            if (!canvas || m_Cancel)
                return;
            Edit("Change AI Board layout", [&] {
                ArrangeBoard(m_Graph, value, [canvas](const Graph::Node& node) {
                    return Mathematics::Vector2{GraphCanvas::GetNodeWidth(node), canvas->GetNodeRectHeight(node)};
                });
                canvas->SetWheelScrollsVertically(value == "Vertical Strip");
                canvas->ReconcileStateWithModel();
                if ((value == "Vertical Strip" || value == "Strip" || value == "Auto") && !m_Graph.Nodes.empty())
                {
                    float minX = m_Graph.Nodes.front().PositionX;
                    float minY = m_Graph.Nodes.front().PositionY;
                    for (const auto& n : m_Graph.Nodes)
                    {
                        minX = std::min(minX, n.PositionX);
                        minY = std::min(minY, n.PositionY);
                    }
                    float panX = 0.0f, panY = 0.0f, zoom = 1.0f;
                    canvas->GetPanZoom(panX, panY, zoom);
                    const float targetZoom = std::max(0.585f, zoom);
                    canvas->SetPanZoom(40.0f - minX * targetZoom, 40.0f - minY * targetZoom, targetZoom);
                }
                OnGraphChanged();
            });
        });
    }
    bind("LucAiGroup"_sid, [this] { GroupSelection(); });
    bind("LucAiAddNote"_sid, [this] { SelectView(false); AddNode(kNote); });
    SetClass(FindById("LucAiGrid"_sid), "lucai-view-active", m_Graph.Extensions.GetBool(kShowGrid));
    SetClass(FindById("LucAiSnap"_sid), "lucai-view-active", m_Graph.Extensions.GetBool(kSnapToGrid, true));
    if (auto* style = FindById<Dropdown>("LucAiWireStyle"_sid).Get())
    {
        std::vector<Dropdown::Option> options;
        for (const auto& option : kWireStyles)
            options.push_back({.value = option.Value, .label = option.Label});
        style->SetAutoWidthPopup(true);
        style->SetOptions(options, WireStyleIndex(m_Graph));
        style->SetOnValueChanged([this](const std::string& value) {
            if (value == kWireStyles[WireStyleIndex(m_Graph)].Value)
                return;
            Edit("Change AI Board wire style", [this, value] {
                m_Graph.Extensions.erase(kStraightWires);
                m_Graph.Extensions[kWireStyle] = value;
                RefreshWireSettings();
                OnGraphChanged();
            });
        });
    }
    RefreshWireSettings();
    bind("LucAiWires"_sid, [this] {
        Edit("Toggle AI Board wires", [this] {
            m_Graph.Extensions[kHideWires] = !m_Graph.Extensions.GetBool(kHideWires);
            RefreshWireSettings();
            OnGraphChanged();
        });
    });
    bind("LucAiGrid"_sid, [this] {
        if (auto* canvas = m_Canvas.Get())
        {
            Edit("Toggle AI Board grid", [this, canvas] {
                const bool show = !canvas->GetShowGrid();
                canvas->SetShowGrid(show);
                m_Graph.Extensions[kShowGrid] = show;
                SetClass(FindById("LucAiGrid"_sid), "lucai-view-active", show);
                OnGraphChanged();
            });
        }
    });
    bind("LucAiSnap"_sid, [this] {
        if (auto* canvas = m_Canvas.Get())
        {
            Edit("Toggle AI Board grid snap", [this, canvas] {
                const bool snap = !canvas->GetSnapToGrid();
                canvas->SetSnapToGrid(snap);
                m_Graph.Extensions[kSnapToGrid] = snap;
                SetClass(FindById("LucAiSnap"_sid), "lucai-view-active", snap);
                OnGraphChanged();
            });
        }
    });
    bind("LucAiPrivateBoard"_sid, [this] { SwitchBoard({}); });
    bind("LucAiSharedBoard"_sid, [this] {
        if (!m_Session || !m_Session->IsStarted())
            SwitchBoard("local");
        else if (const auto connection = m_Session->GetBoardConnection(m_ProjectRoot))
            SwitchBoard(connection->BoardId);
    });
    bind("LucAiUndo"_sid, [this] {
        if (m_Undo && !m_Cancel)
            m_Undo->Undo();
    });
    bind("LucAiRedo"_sid, [this] {
        if (m_Undo && !m_Cancel)
            m_Undo->Redo();
    });
    RefreshHistoryButtons();
    bind("LucAiFit"_sid, [this] { if (m_Canvas.Get()) m_Canvas.Get()->FrameNodesToFit(); });
    bind("LucAiAddPrompt"_sid, [this] { AddNode(kPrompt); });
    bind("LucAiAddReference"_sid, [this] { AddNode(kReference); });
    bind("LucAiAddGenerator"_sid, [this] { AddNode(kGenerate); });
    bind("LucAiAddVideo"_sid, [this] { AddNode(kGenerateVideo); });
    bind("LucAiAddModel"_sid, [this] { AddNode(kGenerate3D); });
    bind("LucAiExport"_sid, [this] { ExportBoard(); });
    bind("LucAiImport"_sid, [this] { ChooseBoardToImport(); });
    bind("LucAiPullOhMyGame"_sid, [this] { PullFromOhMyGame(); });
    bind("LucAiPushOhMyGame"_sid, [this] { PushToOhMyGame(); });
    bind("LucAiToolSelect"_sid, [this] { SetCanvasPanTool(false); });
    bind("LucAiToolPan"_sid, [this] { SetCanvasPanTool(true); });
    bind("LucAiFloatingAddPrompt"_sid, [this] { AddNode(kPrompt); });
    bind("LucAiFloatingAddReference"_sid, [this] { AddNode(kReference); });
    bind("LucAiFloatingAddGenerate"_sid, [this] { AddNode(kGenerate); });
    bind("LucAiFloatingZoomOut"_sid, [this] { ZoomAroundCenter(0.85f); });
    bind("LucAiFloatingZoomIn"_sid, [this] { ZoomAroundCenter(1.18f); });
    bind("LucAiFloatingZoom"_sid, [this] {
        auto* canvas = m_Canvas.Get();
        if (!canvas)
            return;
        float panX = 0.f, panY = 0.f, zoom = 1.f;
        canvas->GetPanZoom(panX, panY, zoom);
        if (std::abs(zoom - 1.f) < 0.01f)
            canvas->FrameNodesToFit();
        else
            canvas->SetPanZoom(panX, panY, 1.f);
        RefreshFloatingZoom();
    });
    bind("LucAiFloatingMinimap"_sid, [this] {
        const bool currentlyVisible = !m_Graph.Extensions.contains(kShowMinimap) || m_Graph.Extensions.GetBool(kShowMinimap);
        m_Graph.Extensions[kShowMinimap] = !currentlyVisible;
        RefreshMinimapVisibility();
        if (!m_Dirty)
        {
            m_Dirty = true;
            SetStatus("Workflow has unsaved changes.");
        }
    });
    if (auto* rev = FindById<Dropdown>("LucAiRevisions"_sid).Get())
    {
        rev->SetAutoWidthPopup(true);
        rev->SetOnValueChanged([this](const std::string& value) {
            if (value.empty() || m_Cancel || m_BoardReadOnly)
                return;
            RestoreRevision(PathFromUtf8(value));
        });
    }
    bind("LucAiSave"_sid, [this] { SaveWorkflow(); });
    bind("LucAiRun"_sid, [this] { StartRun(false); });
    bind("LucAiRerun"_sid, [this] { StartRun(true); });
    bind("LucAiCompareTakes"_sid, [this] { OpenComparison(); });
    bind("LucAiCompareReferences"_sid, [this] { OpenComparison(); });
    bind("LucAiUseLeftReference"_sid, [this] { ChooseComparedReference(true); });
    bind("LucAiUseRightReference"_sid, [this] { ChooseComparedReference(false); });
    bind("LucAiCloseCompare"_sid, [this] { SelectView(m_ListExpanded); });
    bind("LucAiPause"_sid, [this] { TogglePauseQueue(); });
    bind("LucAiStripPause"_sid, [this] { TogglePauseQueue(); });
    bind("LucAiStop"_sid, [this] { StopRun(); });
    bind("LucAiStripStop"_sid, [this] { StopRun(); });
    bind("LucAiChooseReference"_sid, [this] { ChooseReference(); });
    if (Platform::SpeechInput::IsAvailable())
    {
        m_SpeechInput = std::make_unique<Platform::SpeechInput>();
        bind("LucAiPromptMic"_sid, [this] { TogglePromptDictation(); });
    }
    if (auto* inspectorDrop = FindById("LucAiInspectorReferenceDropZone"_sid))
    {
        m_InspectorDropZone = MakeWeakRef(inspectorDrop);
        inspectorDrop->RegisterEventHandler(kEventMouseDown, [this](UIEvent& e) {
            if (e.Button != 0 || m_Cancel || m_BoardReadOnly)
                return;
            ChooseReference();
            e.Stop();
        });
    }
    if (auto* field = FindById<Dropdown>("LucAiUpscaler"_sid).Get())
    {
        std::vector<std::string> labels;
        for (const auto& preset : kUpscalers)
            labels.emplace_back(preset.Label);
        field->SetOptionsFromLabels(labels, 0);
    }
    bind("LucAiUpscale"_sid, [this] {
        auto* field = FindById<Dropdown>("LucAiUpscaler"_sid).Get();
        if (const auto* node = SelectedNode())
            StartUpscale(node->Id, field ? static_cast<size_t>(field->GetSelectedIndex()) : 0);
    });
#if !defined(__EMSCRIPTEN__)
    bind("LucAiEditroom"_sid, [this] {
        if (const auto file = SelectedOutput(); !file.empty())
            MediaWorkspacePanel::OpenInEditroom({file});
    });
#endif
    bind("LucAiPlay"_sid, [this] { PlayPreview(false, false); });
    bind("LucAiRewind"_sid, [this] { PlayPreview(false, true); });
    bind("LucAiFull"_sid, [this] { PlayPreview(true, false); });
    if (auto* image = FindById("LucAiPreviewImage"_sid))
        image->RegisterEventHandler(kEventMouseDown, [this, last = std::chrono::steady_clock::time_point{}](UIEvent& e) mutable {
            if (e.Button != 0 || m_PreviewPath.empty())
                return;
            const auto now = std::chrono::steady_clock::now();
            if (now - last < Platform::GetDoubleClickInterval())
            {
                last = {};
                if (LowerCaseExtension(m_PreviewPath) == ".mp4")
                    PlayPreview(true, false);
                else if (!ImageMime(m_PreviewPath).empty())
                    ShowFullscreenImage(m_PreviewPath);
                e.Stop();
            }
            else
                last = now;
        });
    bind("LucAiOpenPreview"_sid, [this] { OpenPreview(); });
    bind("LucAiOriginalVideo"_sid, [this] {
        const auto* node = SelectedNode();
        if (!node || !m_Collaboration || m_Cancel)
            return;
        const auto path = PathFromUtf8(OutputParameter(*node));
        const auto action = m_Collaboration->GetOriginalAction(m_ProjectRoot, path);
        if (m_Collaboration->RequestOriginal(m_ProjectRoot, path))
            SetStatus(action == CanvasBoardCollaboration::OriginalAction::Share ?
                "Sharing original video…" : "Downloading original video…");
    });
    if (auto* reveal = FindById<Button>("LucAiRevealAsset"_sid).Get())
        reveal->SetText(ShowInFileManagerLabel());
    bind("LucAiRevealAsset"_sid, [this] {
        const auto* node = SelectedNode();
        if (const auto& open = GetEditorAssetActions().ShowInFileManager; node && open)
        {
            const auto path = ResolveCanvasAsset(m_ProjectRoot, PathFromUtf8(Parameter(*node, kFile)));
            if (!path.empty())
                open(path);
        }
    });
    bind("LucAiDelete"_sid, [this] { DeleteSelection(); });
    if (auto* name = FindById<TextField>("LucAiTaskName"_sid).Get())
    {
        const auto editName = [this](const std::string& value) { SetParameter(kName, value); };
        name->SetOnValueChanging(editName);
        name->SetOnValueChanged(editName);
    }
    if (auto prompt = FindById<TextArea>("LucAiPrompt"_sid).Get())
        prompt->SetOnValueChanged([this](const std::string& value) { SetParameter(kText, value); });
    if (auto* version = FindById<Dropdown>("LucAiReferenceVersion"_sid).Get())
        version->SetOnValueChanged([this](const std::string& value) { SetParameter(kReferenceVersion, value); });
    if (auto ratio = FindById<Dropdown>("LucAiRatio"_sid).Get())
    {
        ratio->SetOptionsFromLabels(kRatios);
        ratio->SetOnValueChanged([this](const std::string& value) { SetParameter(kRatio, value); });
    }
    const auto bindOptions = [this](StringId id, const char* key, const std::vector<std::string>& options) {
        if (auto* dropdown = FindById<Dropdown>(id).Get())
        {
            dropdown->SetOptionsFromLabels(options);
            dropdown->SetOnValueChanged([this, key](const std::string& value) { SetParameter(key, value); });
        }
    };
    bindOptions("LucAiImageBackend"_sid, kImageBackend, kImageBackends);
    bindOptions("LucAiImageResolution"_sid, kImageResolution, kImageResolutionOptions);
    bindOptions("LucAiImageLoraScale"_sid, kImageLoraScale, kImageLoraScaleOptions);
    if (auto* lora = FindById<Dropdown>("LucAiImageLora"_sid).Get())
    {
        lora->SetOnValueChanged([this](const std::string& value) {
            SetParameter(kImageLoraPath, value);
        });
        lora->SetOnAction([this](const std::string& action) {
            if (action == kBrowseImageLoraAction)
                ChooseImageLora();
        });
    }
    bind("LucAiStartLocalImageServer"_sid, [this] {
        SetStatus("Checking MLX Serve…");
        const auto result = StartLocalImageServer();
        SetStatus(result.Message);
    });
    bindOptions("LucAiVideoBackend"_sid, kVideoBackend, kVideoBackends);
    bindOptions("LucAiLocalVideoResolution"_sid, kVideoResolution, kLocalVideoResolutionOptions);
    bindOptions("LucAiVideoRatio"_sid, kRatio, kVideoRatioOptions);
    bindOptions("LucAiVideoResolution"_sid, kVideoResolution, kVideoResolutionOptions);
    bindOptions("LucAiModelTopology"_sid, kModelTopology, kModelTopologyOptions);
    bindOptions("LucAiModelBackend"_sid, kModelBackend, kModelBackends);
    bindOptions("LucAiModelRigging"_sid, kModelRigging, kModelRiggingOptions);
    bindOptions("LucAiModelAnimation"_sid, kModelAnimation, kModelAnimationOptions);
    bindOptions("LucAiModelFormat"_sid, kModelFormat, kModelFormatOptions);
    std::vector<std::string> durations;
    for (int seconds = kMinVideoDuration; seconds <= kMaxVideoDuration; ++seconds)
        durations.push_back(std::to_string(seconds));
    bindOptions("LucAiVideoDuration"_sid, kVideoDuration, durations);
    std::vector<std::string> steps;
    for (int step = 1; step <= kMaxLocalSteps; ++step)
        steps.push_back(std::to_string(step));
    bindOptions("LucAiImageSteps"_sid, kImageSteps, steps);
    bindOptions("LucAiSteps"_sid, kVideoSteps, steps);
    if (auto* left = FindById<Dropdown>("LucAiTakeLeft"_sid).Get())
        left->SetOnValueChanged([this](const std::string&) { RefreshTakePreview(true); });
    if (auto* right = FindById<Dropdown>("LucAiTakeRight"_sid).Get())
        right->SetOnValueChanged([this](const std::string&) { RefreshTakePreview(false); });
    m_PreviewPath.clear();
    m_CompareNodeId.clear();
    ApplyView();
    SetStatus(m_Status);
    RefreshRunControls();
    RefreshResults();
    RefreshSelection();
}

void LucAiCanvasPanel::SwitchBoard(std::string room)
{
    if (room == m_SharedBoardId || m_Cancel) return;
    if (auto* canvas = m_Canvas.Get()) canvas->FlushDeferredModelMutation();
    m_TextEdit.Commit();
    m_MoveEdit.Commit();
    if (m_TextResize) m_TextResize->Undo.Commit();
    m_TextResize.reset();
    if (m_Dirty && !SaveWorkflow()) return;
    m_Collaboration.reset();
    m_SharedBoardId = std::move(room);
    m_Dirty = false;
    m_TaskStatus.Clear();
    m_FastPanPreviews.Clear();
    m_RunImages.Clear();
    m_PreviewPath.clear();
    m_CompareNodeId.clear();
    m_CompareTakes.clear();
    m_FrameBounds.Clear();
    m_FrameWidgets.Clear();
    m_FrameOutlines.Clear();
    m_HighlightedSelectionId.clear();
    m_FrameMove.reset();
    m_FrameResize.reset();
    m_MovingNodes.clear();
    SelectView(m_ListExpanded);
    LoadWorkflow();
    if (auto* canvas = m_Canvas.Get())
    {
        canvas->SetSelectedNodeId({});
        canvas->SetModel(&m_Graph);
        canvas->ReconcileStateWithModel();
        canvas->SetPanZoom(m_Graph.Viewport.PanX, m_Graph.Viewport.PanY, m_Graph.Viewport.Zoom);
        canvas->SetShowGrid(m_Graph.Extensions.GetBool(kShowGrid));
        canvas->SetSnapToGrid(m_Graph.Extensions.GetBool(kSnapToGrid, true));
        canvas->SetWheelScrollsVertically(m_Graph.Extensions.GetString(kBoardLayout, "Custom") == "Vertical Strip");
        RefreshWireSettings();
        RefreshMinimapVisibility();
        RefreshRevisionMenu();
    }
    SetClass(FindById("LucAiPrivateBoard"_sid), "lucai-view-active", m_SharedBoardId.empty());
    SetClass(FindById("LucAiSharedBoard"_sid), "lucai-view-active", !m_SharedBoardId.empty());
    m_FramesDirty = m_SelectionDirty = m_ListDirty = m_ResultsDirty = true;
}

void LucAiCanvasPanel::LoadWorkflow()
{
    const auto paths = GetCurrentEditorProjectPaths();
    m_ProjectRoot = paths.projectRoot;
    m_WorkflowPath = m_SharedBoardId.empty() ? paths.projectEditorRoot / kWorkflowFile :
        paths.projectEditorRoot / "SharedBoards" / (m_SharedBoardId + ".graph");
    m_Graph = {};
    m_FastPanPreviews.Clear();
    m_WorkflowReadable = true;
    m_Graph.KindId = kGraphKind;

    std::error_code error;
    if (std::filesystem::exists(m_WorkflowPath, error))
    {
        std::string text;
        Graph::Model loaded;
        if (ReadFileTextShared(m_WorkflowPath, text) && Graph::FromJson(text, loaded) && loaded.KindId == kGraphKind)
            m_Graph = std::move(loaded);
        else
            m_WorkflowReadable = false;
    }
    else if (!error)
    {
        m_Graph.Viewport = {32.0f, 64.0f, 1.0f};
        m_Graph.Nodes.push_back(MakeNode("initial-prompt", kPrompt, 0.0f));
        m_Graph.Nodes.push_back(MakeNode("initial-image", kGenerate, kNodeGap));
        m_Graph.Links.push_back({m_Graph.GenerateLinkId(), m_Graph.Nodes.front().Id, kPromptPort,
                                 m_Graph.Nodes.back().Id, kPromptPort, {}});
    }
    m_WorkflowReadable = m_WorkflowReadable && !error;
    if (!m_WorkflowReadable)
        SetStatus("Could not read the project’s saved AI Board workflow.");
    else
        SetStatus("Connect a Prompt or Reference Image to an image, video, or 3D task, then run the workflow.");
}

bool LucAiCanvasPanel::SaveWorkflow()
{
    if (m_ProjectRoot.empty() || !m_WorkflowReadable)
    {
        SetStatus("The project workflow is unavailable. Check the saved file and project permissions.");
        return false;
    }
    m_TextEdit.Commit();
    if (m_Canvas.Get())
        m_Canvas.Get()->GetPanZoom(m_Graph.Viewport.PanX, m_Graph.Viewport.PanY, m_Graph.Viewport.Zoom);
    std::error_code error;
    std::filesystem::create_directories(m_WorkflowPath.parent_path(), error);
    if (error || !FileSystem::ReplaceFileContents(m_WorkflowPath, Graph::ToJson(m_Graph)))
    {
        SetStatus("Could not save the AI Board workflow. Check project permissions.");
        return false;
    }
    m_Dirty = false;
    SaveRevisionSnapshot();
    RefreshRevisionMenu();
    SetStatus("Workflow saved.");
    return true;
}

void LucAiCanvasPanel::RefreshMinimapVisibility()
{
    const bool visible = !m_Graph.Extensions.contains(kShowMinimap) || m_Graph.Extensions.GetBool(kShowMinimap);
    Show(FindById("LucAiMinimapHost"_sid), visible);
    SetClass(FindById("LucAiFloatingMinimap"_sid), "lucai-floating-active", visible);
}

void LucAiCanvasPanel::ZoomAroundCenter(float factor)
{
    auto* canvas = m_Canvas.Get();
    if (!canvas)
        return;
    float panX = 0.f, panY = 0.f, zoom = 1.f;
    canvas->GetPanZoom(panX, panY, zoom);
    const float cw = canvas->GetLayoutWidth() > 1.f ? canvas->GetLayoutWidth() : 800.f;
    const float ch = canvas->GetLayoutHeight() > 1.f ? canvas->GetLayoutHeight() : 600.f;
    const float cx = cw * 0.5f;
    const float cy = ch * 0.5f;
    const float gx = (cx - panX) / std::max(0.01f, zoom);
    const float gy = (cy - panY) / std::max(0.01f, zoom);
    const float newZoom = GraphCanvas::StepZoom(zoom, factor);
    canvas->SetPanZoom(cx - gx * newZoom, cy - gy * newZoom, newZoom);
    RefreshFrames(false);
    RefreshFloatingZoom();
    if (auto* map = m_Minimap.Get())
        map->MarkDirty(UIElement::VisualDirty);
}

void LucAiCanvasPanel::SaveRevisionSnapshot()
{
    if (m_WorkflowPath.empty())
        return;
    const auto historyDir = m_WorkflowPath.parent_path() / "History";
    std::error_code ec;
    std::filesystem::create_directories(historyDir, ec);
    if (ec)
        return;

    const auto now = std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now());
    const auto dayPoint = std::chrono::floor<std::chrono::days>(now);
    const std::chrono::year_month_day ymd{dayPoint};
    const std::chrono::hh_mm_ss hms{now - dayPoint};
    const std::string stamp = std::format("{:04}{:02}{:02}-{:02}{:02}{:02}",
                                          int(ymd.year()), unsigned(ymd.month()), unsigned(ymd.day()),
                                          hms.hours().count(), hms.minutes().count(), hms.seconds().count());
    const std::string stem = PathToUtf8(m_WorkflowPath.stem());
    const auto snapPath = historyDir / (stem + "-" + stamp + ".graph");
    (void)FileSystem::ReplaceFileContents(snapPath, Graph::ToJson(m_Graph));

    std::vector<std::filesystem::path> snaps;
    const std::string prefix = stem + "-";
    for (const auto& entry : std::filesystem::directory_iterator(historyDir, ec))
    {
        if (ec)
            break;
        if (!entry.is_regular_file(ec) || ec)
        {
            ec.clear();
            continue;
        }
        const std::string name = PathToUtf8(entry.path().filename());
        if (name.starts_with(prefix) && entry.path().extension() == ".graph")
            snaps.push_back(entry.path());
    }
    std::sort(snaps.begin(), snaps.end(), std::greater<std::filesystem::path>());
    for (size_t i = kMaxHistorySnapshots; i < snaps.size(); ++i)
    {
        std::error_code rmEc;
        std::filesystem::remove(snaps[i], rmEc);
    }
}

void LucAiCanvasPanel::RefreshRevisionMenu()
{
    auto* picker = FindById<Dropdown>("LucAiRevisions"_sid).Get();
    if (!picker)
        return;
    m_RevisionFiles.clear();
    std::vector<Dropdown::Option> options;
    options.push_back({.value = "", .label = "History"});
    if (!m_WorkflowPath.empty())
    {
        const auto historyDir = m_WorkflowPath.parent_path() / "History";
        std::error_code ec;
        if (std::filesystem::is_directory(historyDir, ec) && !ec)
        {
            const std::string prefix = PathToUtf8(m_WorkflowPath.stem()) + "-";
            for (const auto& entry : std::filesystem::directory_iterator(historyDir, ec))
            {
                if (ec)
                    break;
                if (!entry.is_regular_file(ec) || ec)
                {
                    ec.clear();
                    continue;
                }
                const std::string name = PathToUtf8(entry.path().filename());
                if (name.starts_with(prefix) && entry.path().extension() == ".graph")
                    m_RevisionFiles.push_back(entry.path());
            }
        }
    }
    std::sort(m_RevisionFiles.begin(), m_RevisionFiles.end(), std::greater<std::filesystem::path>());
    for (const auto& file : m_RevisionFiles)
    {
        std::string label = PathToUtf8(file.stem());
        const size_t dash = label.rfind('-');
        if (dash != std::string::npos && dash >= 8 && label.size() - dash - 1 == 6)
        {
            const std::string date = label.substr(dash - 8, 8);
            const std::string time = label.substr(dash + 1, 6);
            label = std::format("{}/{} {}:{}:{}", date.substr(4, 2), date.substr(6, 2),
                                time.substr(0, 2), time.substr(2, 2), time.substr(4, 2));
        }
        options.push_back({.value = PathToUtf8(file), .label = std::move(label)});
    }
    picker->SetOptions(options, 0);
}

void LucAiCanvasPanel::RestoreRevision(const std::filesystem::path& file)
{
    std::string text;
    Graph::Model loaded;
    if (!ReadFileTextShared(file, text) || !Graph::FromJson(text, loaded) || loaded.KindId != kGraphKind)
    {
        SetStatus("Could not load selected board snapshot.");
        RefreshRevisionMenu();
        return;
    }
    Edit("Restore AI Board revision", [&] {
        ApplyBoardModel(std::move(loaded));
    });
    RefreshRevisionMenu();
    SetStatus("Restored board snapshot. Use Undo to go back.");
}

void LucAiCanvasPanel::OpenMediaContextMenu(Mathematics::Vector2 screenPos, const std::string& nodeId,
                                            const std::filesystem::path& file)
{
    if (file.empty())
        return;
    std::vector<CanvasMenuItem> items;
    if (const auto& reveal = GetEditorAssetActions().ShowInFileManager)
    {
        items.push_back({ShowInFileManagerLabel(), "editor:Icons/folder.svg", "--menu-icon-teal"_sid,
            [reveal, file] { reveal(file); }});
    }
#if !defined(__EMSCRIPTEN__)
    const auto ext = LowerCaseExtension(file);
    if (ext == ".mp4" || !ImageMime(file).empty())
    {
        EditorPanelDescriptor descriptor;
        if (EditorPanelRegistry::Get().TryGetPanel("Editroom", descriptor))
        {
            items.push_back({"Open in Editroom", "editor:Icons/film.svg", "--menu-icon-teal"_sid,
                [file] { MediaWorkspacePanel::OpenInEditroom({file}); }});
        }
    }
#endif
    if (!nodeId.empty())
    {
        items.push_back({"Jump to node", "editor:Icons/node.svg", "--menu-icon-blue"_sid,
            [this, nodeId] { JumpToNode(nodeId); }});
    }
    if (!items.empty())
        ShowCanvasMenu(screenPos, std::move(items));
}

void LucAiCanvasPanel::OpenFrameColorMenu(UIElement* anchor, const std::string& frameId)
{
    if (!anchor || m_Cancel || m_BoardReadOnly)
        return;
    std::vector<CanvasMenuItem> items;
    for (const auto& preset : kFrameColors)
    {
        items.push_back({preset.Name, nullptr, {}, [this, frameId, name = std::string(preset.Name)] {
            Edit("Change group color", [&] {
                if (name == "Default")
                    m_Graph.Extensions.erase(std::string(kFrameColorPrefix) + frameId);
                else
                    m_Graph.Extensions[std::string(kFrameColorPrefix) + frameId] = name;
                OnGraphChanged();
                RefreshFrames(true);
            });
        }});
    }
    const auto rect = anchor->GetWindowRect();
    ShowCanvasMenu({rect.X, rect.Y + rect.Height}, std::move(items));
}

void LucAiCanvasPanel::ApplyFrameColorVisuals(const std::string& id, UIElement* frame, UIElement* outlineEl)
{
    if (!frame)
        return;
    const auto colorName = m_Graph.Extensions.GetString(std::string(kFrameColorPrefix) + id, "Default");
    const auto& preset = LookupFrameColor(colorName);
    const bool isDefault = colorName == "Default" || colorName.empty();
    if (isDefault)
    {
        frame->Style().Reset(Style::BackgroundColor);
        if (outlineEl)
            outlineEl->Style().Reset(Style::BorderColor);
    }
    else
    {
        frame->Style().Set(Style::BackgroundColor, static_cast<uint32_t>(0x1A000000u | (preset.Rgb & 0x00FFFFFFu)));
        if (outlineEl)
        {
            const uint32_t bc = static_cast<uint32_t>(0x99000000u | (preset.Rgb & 0x00FFFFFFu));
            outlineEl->Style().Set(Style::BorderColor, BorderColorsTRBL{bc, bc, bc, bc});
        }
    }
    if (auto* swatch = frame->FindById(HashStringId("LucAiColorSwatch:" + id)))
        swatch->Style().Set(Style::BackgroundColor, static_cast<uint32_t>(0xFF000000u | (preset.Rgb & 0x00FFFFFFu)));
}

void LucAiCanvasPanel::RefreshWireSettings()
{
    const bool hide = m_Graph.Extensions.GetBool(kHideWires);
    const int index = WireStyleIndex(m_Graph);
    if (auto* canvas = m_Canvas.Get())
    {
        canvas->SetWireStyle(kWireStyles[index].Style);
        SetClass(canvas, "graph-hide-wires", hide);
        if (hide)
            canvas->SetSelectedLinkId({});
    }
    SetClass(FindById("LucAiWires"_sid), "lucai-view-active", !hide);
    if (auto* style = FindById<Dropdown>("LucAiWireStyle"_sid).Get())
        style->SetSelectedIndexWithoutNotify(index);
}

void LucAiCanvasPanel::SetCanvasPanTool(bool pan)
{
    m_PanToolActive = pan;
    if (auto* canvas = m_Canvas.Get())
        canvas->SetPanToolActive(pan);
    SetClass(FindById("LucAiToolSelect"_sid), "lucai-floating-active", !pan);
    SetClass(FindById("LucAiToolPan"_sid), "lucai-floating-active", pan);
}

void LucAiCanvasPanel::RefreshFloatingZoom()
{
    auto* canvas = m_Canvas.Get();
    if (!canvas)
        return;
    float panX = 0.f, panY = 0.f, zoom = 1.f;
    canvas->GetPanZoom(panX, panY, zoom);
    const std::string text = std::to_string(static_cast<int>(std::lround(zoom * 100.f))) + "%";
    if (text == m_LastZoomText)
        return;
    m_LastZoomText = text;
    if (auto* button = FindById<Button>("LucAiFloatingZoom"_sid).Get())
        button->SetText(text);
}

void LucAiCanvasPanel::PullFromOhMyGame()
{
    if (m_Cancel || m_BoardReadOnly || !m_Undo || !m_WorkflowReadable || m_ProjectRoot.empty())
        return;
    if (m_OhMyGameSyncJob.IsValid())
    {
        SetStatus("An OhMyGame sync is already running.");
        return;
    }
    if (!m_Channel)
        return;
    m_OhMyGameSyncCancel = std::make_shared<std::atomic<bool>>(false);
    SetStatus("Pulling board from OhMyGame…");
    m_OhMyGameSyncJob = m_Channel->Submit([root = m_ProjectRoot, cancel = m_OhMyGameSyncCancel] {
        OhMyGameSyncResult out;
        out.IsPull = true;
        const auto endpoint = Editor::OhMyGame::ResolveRunningEndpoint({}, cancel.get());
        if (!endpoint)
        {
            out.Error = "OhMyGame is not running. Start OhMyGame (`omg open`) first.";
            return out;
        }
        const auto sync = PullOhMyGameBoard(*endpoint, root, {}, out.Board, cancel.get());
        out.Error = sync.Error;
        out.NodeCount = sync.NodeCount;
        out.EdgeCount = sync.EdgeCount;
        return out;
    });
}

void LucAiCanvasPanel::PushToOhMyGame()
{
    if (m_Cancel || m_BoardReadOnly || !m_WorkflowReadable || m_ProjectRoot.empty())
        return;
    if (m_OhMyGameSyncJob.IsValid())
    {
        SetStatus("An OhMyGame sync is already running.");
        return;
    }
    if (!m_Channel)
        return;
    m_TextEdit.Commit();
    if (auto* canvas = m_Canvas.Get())
        canvas->FlushDeferredModelMutation();
    const Graph::Model snapshot = m_Graph;
    m_OhMyGameSyncCancel = std::make_shared<std::atomic<bool>>(false);
    SetStatus("Pushing board to OhMyGame…");
    m_OhMyGameSyncJob = m_Channel->Submit([root = m_ProjectRoot, snapshot, cancel = m_OhMyGameSyncCancel] {
        OhMyGameSyncResult out;
        out.IsPull = false;
        const auto endpoint = Editor::OhMyGame::ResolveRunningEndpoint({}, cancel.get());
        if (!endpoint)
        {
            out.Error = "OhMyGame is not running. Start OhMyGame (`omg open`) first.";
            return out;
        }
        out.Error = PushOhMyGameBoard(*endpoint, root, {}, snapshot, cancel.get());
        out.NodeCount = snapshot.Nodes.size();
        out.EdgeCount = snapshot.Links.size();
        return out;
    });
}

void LucAiCanvasPanel::UpdateOhMyGameSync()
{
    if (!m_OhMyGameSyncJob.IsValid() || !m_OhMyGameSyncJob.IsDone())
        return;
    OhMyGameSyncResult result;
    const bool got = m_OhMyGameSyncJob.TryGetResult(result);
    m_OhMyGameSyncJob = {};
    m_OhMyGameSyncCancel.reset();
    if (!got)
    {
        SetStatus("OhMyGame sync did not return a result.");
        return;
    }
    if (!result.Error.empty())
    {
        SetStatus(result.Error);
        return;
    }
    if (!result.IsPull)
    {
        SetStatus("Pushed " + std::to_string(result.NodeCount) + " nodes and " +
                  std::to_string(result.EdgeCount) + " edges to OhMyGame.");
        return;
    }
    if (!m_Undo || m_Cancel || m_BoardReadOnly)
        return;
    auto edit = m_Undo->BeginInteractiveEdit("Pull OhMyGame board", MakeHistoryTarget());
    if (!edit)
    {
        SetStatus("Finish the current edit before pulling from OhMyGame.");
        return;
    }
    edit.Preview([this, &result] { ApplyBoardModel(std::move(result.Board)); });
    edit.Commit();
    if (auto* canvas = m_Canvas.Get())
        canvas->FrameNodesToFit();
    RefreshFloatingZoom();
    SaveWorkflow();
    SetStatus("Pulled " + std::to_string(result.NodeCount) + " nodes and " +
              std::to_string(result.EdgeCount) + " edges from OhMyGame.");
}

void LucAiCanvasPanel::ExportBoard()
{
    if (!m_WorkflowReadable || m_ProjectRoot.empty())
        return;
    auto file = Platform::SaveFile(m_ProjectRoot / kWorkflowFile, "AI Board", "*.graph");
    if (file.empty())
        return;
    if (file.extension().empty())
        file += ".graph";
    std::error_code error;
    const auto destination = std::filesystem::weakly_canonical(file, error);
    if (error || !RelativePathUnderRoot(destination, GetCurrentEditorProjectPaths().projectEditorRoot).empty())
    {
        SetStatus("Choose an export location outside the project's .Editor folder.");
        return;
    }
    m_TextEdit.Commit();
    if (auto* canvas = m_Canvas.Get())
    {
        canvas->FlushDeferredModelMutation();
        canvas->GetPanZoom(m_Graph.Viewport.PanX, m_Graph.Viewport.PanY, m_Graph.Viewport.Zoom);
    }
    const auto message = ExportCanvasBoard(m_Graph, m_ProjectRoot, file);
    SetStatus(message.empty() ? "Board and images exported to " + PathToUtf8(file) : message);
}

void LucAiCanvasPanel::ChooseBoardToImport()
{
    if (m_Cancel || m_BoardReadOnly || !m_Undo || !m_WorkflowReadable)
        return;
    const auto file = Platform::SelectFile(m_ProjectRoot, "AI Board", "*.graph");
    if (file.empty())
        return;
    auto* manager = GetOwnerManager();
    auto* root = manager ? manager->GetRootElement() : nullptr;
    auto* modal = root ? ConfirmActionModal::FindOrCreate(*root, "LucAiImportConfirm") : nullptr;
    if (!modal)
        return;
    modal->SetOnConfirm([panel = MakeWeakRef(this), workflow = m_WorkflowPath, file] {
        if (auto* current = panel.Get(); current && current->m_WorkflowPath == workflow)
            current->ImportBoard(file);
    });
    const std::string target = m_SharedBoardId.empty() ? "Private" : "Shared";
    modal->Show("Import AI Board", "Replace the " + target + " board with " + PathToUtf8(file.filename()) +
        "? You can undo this import.", "Import");
}

void LucAiCanvasPanel::ImportBoard(const std::filesystem::path& file)
{
    if (m_Cancel || m_BoardReadOnly || !m_Undo || !m_WorkflowReadable)
        return;
    if (auto* canvas = m_Canvas.Get())
        canvas->FlushDeferredModelMutation();
    m_TextEdit.Commit();
    m_MoveEdit.Commit();
    if (m_TextResize)
        m_TextResize->Undo.Commit();
    m_TextResize.reset();

    auto edit = m_Undo->BeginInteractiveEdit("Import AI Board", MakeHistoryTarget());
    if (!edit)
    {
        SetStatus("Finish the current edit before importing a board.");
        return;
    }
    Graph::Model imported;
    const auto message = ImportCanvasBoard(file, m_ProjectRoot, imported);
    if (!message.empty())
    {
        edit.Commit();
        SetStatus(message);
        return;
    }
    const auto viewport = imported.Viewport;
    edit.Preview([this, &imported] { ApplyBoardModel(std::move(imported)); });
    edit.Commit();
    if (m_Collaboration)
        m_Collaboration->ShareImportedBoard(m_Graph);
    if (auto* canvas = m_Canvas.Get())
        canvas->SetPanZoom(viewport.PanX, viewport.PanY, viewport.Zoom);
    if (SaveWorkflow())
        SetStatus("Board imported. Use Undo to restore the previous board.");
}

void LucAiCanvasPanel::AddNode(const char* type, std::optional<Mathematics::Vector2> position)
{
    if (!m_Canvas.Get() || m_Cancel)
        return;
    Edit(type == kNote ? "Add note" : "Add AI Board node", [&] {
        auto node = MakeNode(GUID::Generate().ToCompactString(), type, 0.0f);
        const auto* selected = SelectedNode();
        const float x = position ? position->x : selected ? selected->PositionX + kNodeGap : 0.0f;
        const float y = position ? position->y : selected ? selected->PositionY : 0.0f;
        m_Canvas.Get()->FindNearestNonOverlappingPosition(node, x, y, {}, node.PositionX, node.PositionY,
                                                          /*requireMargin=*/true);
        const auto id = node.Id;
        m_Graph.Nodes.push_back(std::move(node));
        m_Canvas.Get()->RebuildNodeWidgets();
        m_Canvas.Get()->SetSelectedNodeId(id);
        OnGraphChanged();
    });
}

void LucAiCanvasPanel::GroupSelection()
{
    auto* canvas = m_Canvas.Get();
    if (!canvas || m_Cancel || canvas->GetSelectedNodeIds().empty())
        return;

    Edit("Group AI Board nodes", [&] {
        auto& frames = m_Graph.Extensions[kFrames].AsObject();
        int number = 1;
        while (std::ranges::any_of(frames, [number](const auto& frame) {
            return frame.second.EqualsString("Frame " + std::to_string(number));
        }))
            ++number;
        const auto id = GUID::Generate().ToCompactString();
        frames[id] = "Frame " + std::to_string(number);
        for (auto& node : m_Graph.Nodes)
        {
            if (canvas->GetSelectedNodeIds().contains(node.Id))
                node.Parameters[kFrame] = id;
        }
        OnGraphChanged();
        RefreshFrames(true);
    });
}

void LucAiCanvasPanel::SelectFrame(const std::string& id)
{
    auto* canvas = m_Canvas.Get();
    if (!canvas || m_Cancel)
        return;

    std::vector<std::string> selected;
    for (const auto& node : m_Graph.Nodes)
    {
        if (Parameter(node, kFrame) == id)
            selected.push_back(node.Id);
    }
    canvas->SetSelectedNodeIds(selected);
    m_SelectionDirty = m_FramesDirty = true;
}

void LucAiCanvasPanel::RemoveFrame(const std::string& id)
{
    if (m_Cancel)
        return;
    Edit("Remove AI Board frame", [&] {
        m_Graph.Extensions[kFrames].AsObject().erase(id);
        m_Graph.Extensions.erase("frameOrigin:" + id);
        m_Graph.Extensions.erase("customFrameBounds:" + id);
        m_Graph.Extensions.erase("frameWidth:" + id);
        m_Graph.Extensions.erase("frameHeight:" + id);
        m_Graph.Extensions.erase(std::string(kFrameColorPrefix) + id);
        for (auto& node : m_Graph.Nodes)
        {
            if (Parameter(node, kFrame) == id)
                node.Parameters.erase(kFrame);
        }
        OnGraphChanged();
        RefreshFrames(true);
    });
}

std::unique_ptr<UIElement> LucAiCanvasPanel::MakeFrame(const std::string& id, const std::string& name)
{
    auto frame = BoardLayout(GetOwnerManager()).Create("Frame");
    if (!frame)
        return {};
    auto* select = frame->FindById<Button>("Select"_sid).Get();
    auto* title = frame->FindById<TextField>("Title"_sid).Get();
    auto* remove = frame->FindById<Button>("Remove"_sid).Get();
    if (!select || !title || !remove)
        return {};
    frame->SetId(id);
    if (auto* drag = frame->FindById("Drag"_sid))
    {
        drag->SetId("LucAiDragFrame:" + id);
        drag->RegisterEventHandler(kEventMouseDown, [this, id](UIEvent& e) {
            auto* canvas = m_Canvas.Get();
            if (!canvas || m_Cancel || e.Button != 0)
                return;
            SelectFrame(id);
            float x, y, zoom;
            canvas->GetPanZoom(x, y, zoom);
            m_FrameMove = FrameMove{id, e.X, e.Y, zoom, 0.0f, 0.0f};
            if (m_Undo)
                m_MoveEdit = m_Undo->BeginInteractiveEdit("Move AI Board group", MakeHistoryTarget());
            e.Capture(e.Target);
            e.Stop();
        });
        drag->RegisterEventHandler(kEventMouseMove, [this, id](UIEvent& e) {
            auto* canvas = m_Canvas.Get();
            if (!canvas || !m_FrameMove || m_FrameMove->Id != id)
                return;
            auto& move = *m_FrameMove;
            const float rawDx = (e.X - move.StartX) / move.Zoom;
            const float rawDy = (e.Y - move.StartY) / move.Zoom;
            const float targetDx = canvas->GetSnapToGrid() ? GraphCanvas::SnapGraphCoordinate(rawDx) : rawDx;
            const float targetDy = canvas->GetSnapToGrid() ? GraphCanvas::SnapGraphCoordinate(rawDy) : rawDy;
            const float stepX = targetDx - move.AppliedDx;
            const float stepY = targetDy - move.AppliedDy;
            if (stepX == 0.0f && stepY == 0.0f)
            {
                e.Stop();
                return;
            }
            auto origin = m_Graph.Extensions.find("frameOrigin:" + id);
            if (origin != m_Graph.Extensions.end())
            {
                auto& position = origin->second.AsObject();
                position["x"] = position.GetFloat("x") + stepX;
                position["y"] = position.GetFloat("y") + stepY;
            }
            for (auto& node : m_Graph.Nodes)
            {
                if (Parameter(node, kFrame) == id)
                {
                    node.PositionX += stepX;
                    node.PositionY += stepY;
                }
            }
            if (auto* bounds = m_FrameBounds.Find(id))
            {
                bounds->Area.X += stepX;
                bounds->Area.Y += stepY;
            }
            move.AppliedDx = targetDx;
            move.AppliedDy = targetDy;
            canvas->RebuildNodeWidgets();
            RefreshFrames(false);
            if (auto* map = m_Minimap.Get())
                map->MarkDirty(UIElement::VisualDirty);
            e.Stop();
        });
        const auto finishMove = [this, id](UIEvent& e) {
            if (!m_FrameMove || m_FrameMove->Id != id)
                return;
            m_FrameMove.reset();
            if (auto* canvas = m_Canvas.Get(); canvas && canvas->GetSnapToGrid())
            {
                auto origin = m_Graph.Extensions.find("frameOrigin:" + id);
                if (origin != m_Graph.Extensions.end())
                {
                    auto& position = origin->second.AsObject();
                    float ox = position.GetFloat("x");
                    float oy = position.GetFloat("y");
                    GraphCanvas::SnapGraphPosition(ox, oy);
                    position["x"] = ox;
                    position["y"] = oy;
                }
                for (auto& node : m_Graph.Nodes)
                {
                    if (Parameter(node, kFrame) == id)
                        GraphCanvas::SnapGraphPosition(node.PositionX, node.PositionY);
                }
                canvas->RebuildNodeWidgets();
                RefreshFrames(false);
            }
            m_MoveEdit.Commit();
            OnGraphChanged();
            e.Stop();
        };
        drag->RegisterEventHandler(kEventMouseUp, finishMove);
        drag->RegisterEventHandler(kEventMouseCancel, finishMove);
    }
    if (auto* grip = frame->FindById("Resize"_sid))
    {
        grip->SetId("LucAiResizeFrame:" + id);
        grip->RegisterEventHandler(kEventMouseDown, [this, id, box = frame.get()](UIEvent& e) {
            auto* canvas = m_Canvas.Get();
            if (e.Button != 0 || !canvas || m_Cancel)
                return;
            float x, y, zoom;
            canvas->GetPanZoom(x, y, zoom);
            m_FrameResize = FrameResize{id, box->GetLayoutWidth() - e.X, box->GetLayoutHeight() - e.Y, zoom};
            if (m_Undo)
                m_MoveEdit = m_Undo->BeginInteractiveEdit("Resize AI Board group", MakeHistoryTarget());
            e.Capture(e.Target);
            e.Stop();
        });
        grip->RegisterEventHandler(kEventMouseMove, [this, id](UIEvent& e) {
            if (!m_FrameResize || m_FrameResize->Id != id)
                return;
            const auto& drag = *m_FrameResize;
            auto* bounds = m_FrameBounds.Find(id);
            const auto minimum = bounds ? bounds->MinimumSize : Mathematics::Vector2{};
            const float rawW = (drag.Width + e.X - 2.0f * kFramePadding) / drag.Zoom;
            const float rawH = (drag.Height + e.Y - (2.0f * kFramePadding + kFrameHeaderHeight)) / drag.Zoom;
            const bool snap = m_Canvas.Get() && m_Canvas.Get()->GetSnapToGrid();
            const float newW = std::max(minimum.x, snap ? GraphCanvas::SnapGraphCoordinate(rawW) : rawW);
            const float newH = std::max(minimum.y, snap ? GraphCanvas::SnapGraphCoordinate(rawH) : rawH);
            m_Graph.Extensions["frameWidth:" + id] = newW;
            m_Graph.Extensions["frameHeight:" + id] = newH;
            if (bounds)
            {
                bounds->Area.Width = newW;
                bounds->Area.Height = newH;
            }
            RefreshFrames(false);
            if (auto* map = m_Minimap.Get())
                map->MarkDirty(UIElement::VisualDirty);
            e.Stop();
        });
        const auto finish = [this, id](UIEvent& e) {
            if (!m_FrameResize || m_FrameResize->Id != id)
                return;
            m_FrameResize.reset();
            m_MoveEdit.Commit();
            OnGraphChanged();
            e.Stop();
        };
        grip->RegisterEventHandler(kEventMouseUp, finish);
        grip->RegisterEventHandler(kEventMouseCancel, finish);
    }
    if (auto* colorBtn = frame->FindById<Button>("Color"_sid).Get())
    {
        colorBtn->SetId("LucAiColorFrame:" + id);
        if (auto* swatch = colorBtn->FindById("ColorSwatch"_sid))
            swatch->SetId("LucAiColorSwatch:" + id);
        colorBtn->SetOnClick([this, id, btnRef = MakeWeakRef(colorBtn)](UIEvent& e) {
            e.Stop();
            PostSafeAction([this, id, btnRef] {
                if (auto* anchor = btnRef.Get())
                    OpenFrameColorMenu(anchor, id);
            });
        });
    }
    if (auto* send = frame->FindById<Button>("Send"_sid).Get())
    {
        send->SetId("LucAiSendFrame:" + id);
#if !defined(__EMSCRIPTEN__)
        EditorPanelDescriptor descriptor;
        Show(send, EditorPanelRegistry::Get().TryGetPanel("Editroom", descriptor));
        send->SetOnClick([this, id](UIEvent&) {
            PostSafeAction([this, id] {
                std::vector<std::filesystem::path> paths;
                for (const auto& file : CheckedGroupTakes(m_Graph, id))
                {
                    const auto path = ResolveCanvasOutput(m_ProjectRoot, PathFromUtf8(file));
                    std::error_code fileError;
                    if (path.empty() || !std::filesystem::is_regular_file(path, fileError))
                    {
                        SetStatus("A checked take is missing. Restore or uncheck it before importing.");
                        return;
                    }
                    paths.push_back(path);
                }
                if (paths.empty())
                    SetStatus("Check one or more take thumbnails in this group first.");
                else if (SaveWorkflow())
                    MediaWorkspacePanel::OpenInEditroom(paths);
            });
        });
#else
        Show(send, false);
#endif
    }
    if (auto* render = frame->FindById<Button>("Render"_sid).Get())
    {
        render->SetId("LucAiRenderFrame:" + id);
        render->SetOnClick([this, id](UIEvent&) {
            PostSafeAction([this, id] { StartRun(false, false, id); });
        });
    }
    select->SetId("LucAiSelectFrame:" + id);
    select->SetOnClick([this, id](UIEvent&) { PostSafeAction([this, id] { SelectFrame(id); }); });

    title->SetId("LucAiFrameTitle:" + id);
    title->SetValueWithoutNotify(name);
    const auto editTitle = [this, id](const std::string& text) {
        if (m_Cancel || m_Graph.Extensions[kFrames].AsObject().GetString(id, "Frame") == text)
            return;
        EditText("Rename AI Board frame", "frame:" + id, [this, &id, &text] {
            m_Graph.Extensions[kFrames].AsObject()[id] = text;
            OnGraphChanged();
        });
    };
    title->SetOnValueChanging(editTitle);
    title->SetOnValueChanged(editTitle);

    remove->SetId("LucAiRemoveFrame:" + id);
    remove->SetOnClick([this, id](UIEvent&) { PostSafeAction([this, id] { RemoveFrame(id); }); });
    return frame;
}

void LucAiCanvasPanel::BeginNodeMove()
{
    auto* canvas = m_Canvas.Get();
    if (!canvas || m_Cancel || m_BoardReadOnly)
        return;
    if (m_Undo)
        m_MoveEdit = m_Undo->BeginInteractiveEdit("Move AI Board nodes", MakeHistoryTarget());
    if (m_FrameBounds.Empty())
        return;

    for (const auto& id : canvas->GetSelectedNodeIds())
        if (const auto* node = m_Graph.FindNode(id))
            m_MovingNodes.push_back({id, {node->PositionX, node->PositionY}, {}});
}

void LucAiCanvasPanel::PinFrame(const std::string& id)
{
    const auto* frame = m_FrameBounds.Find(id);
    if (!frame || m_Graph.Extensions.contains("frameOrigin:" + id))
        return;

    // Older frames take their origin and minimum size from their members.
    // Remember the displayed bounds before an edge or the last member leaves.
    auto& origin = m_Graph.Extensions["frameOrigin:" + id].AsObject();
    origin["x"] = frame->Area.X;
    origin["y"] = frame->Area.Y;
    m_Graph.Extensions["frameWidth:" + id] = frame->Area.Width;
    m_Graph.Extensions["frameHeight:" + id] = frame->Area.Height;
}

void LucAiCanvasPanel::EndNodeMove()
{
    for (const auto& move : m_MovingNodes)
    {
        auto* node = m_Graph.FindNode(move.Id);
        if (!node || (node->PositionX == move.Start.x && node->PositionY == move.Start.y))
            continue;

        const auto previous = Parameter(*node, kFrame);
        PinFrame(previous);
        if (previous == move.Target)
            continue;
        if (move.Target.empty())
            node->Parameters.erase(kFrame);
        else
        {
            PinFrame(move.Target);
            node->Parameters[kFrame] = move.Target;
        }
    }
    m_MovingNodes.clear();
    m_MoveEdit.Commit();
}

void LucAiCanvasPanel::MeasureFrames(const Graph::GraphObject& frames, const GraphCanvas& canvas)
{
    m_FrameBounds.Clear();
    for (const auto& node : m_Graph.Nodes)
    {
        const auto id = Parameter(node, kFrame);
        if (id.empty() || !frames.contains(id))
            continue;
        auto& frame = m_FrameBounds.GetOrInsert(id);
        frame.Selected = (frame.Area.IsEmpty() || frame.Selected) && canvas.IsNodeSelected(node.Id);
        frame.Area = frame.Area.Union({node.PositionX, node.PositionY,
                                       GraphCanvas::GetNodeWidth(node), canvas.GetNodeRectHeight(node)});
    }

    const auto& data = m_Graph.Extensions;
    for (const auto& [id, name] : frames)
    {
        const float width = static_cast<float>(data.GetFloat("frameWidth:" + id));
        const float height = static_cast<float>(data.GetFloat("frameHeight:" + id));
        const auto entry = data.find("frameOrigin:" + id);
        const auto* origin = entry == data.end() ? nullptr : entry->second.TryObject();
        if (origin && width > 0.f && height > 0.f)
        {
            auto& frame = m_FrameBounds.GetOrInsert(id);
            const float x = static_cast<float>(origin->GetFloat("x"));
            const float y = static_cast<float>(origin->GetFloat("y"));
            // A manual resize still stops at the contents. Dropping a node never grows the frame.
            frame.MinimumSize = frame.Area.IsEmpty()
                ? Mathematics::Vector2{GraphCanvas::kNodeWidth, GraphCanvas::kNodeHeight}
                : Mathematics::Vector2{frame.Area.Right() - x, frame.Area.Bottom() - y};
            frame.MinimumSize.x = std::min(frame.MinimumSize.x, width);
            frame.MinimumSize.y = std::min(frame.MinimumSize.y, height);
            frame.Area = {x, y, width, height};
        }
        else if (auto* frame = m_FrameBounds.Find(id))
        {
            frame->Area.Width = std::max(frame->Area.Width, width);
            frame->Area.Height = std::max(frame->Area.Height, height);
        }
    }
}

void LucAiCanvasPanel::UpdateFrameTargets(const GraphCanvas& canvas, const UIElement& layer)
{
    for (auto& [id, frame] : m_FrameBounds)
        frame.Selected = false;

    // The topmost frame under each node's center wins, including after grid snapping.
    const auto& children = layer.GetChildren();
    for (auto& move : m_MovingNodes)
    {
        move.Target.clear();
        const auto* node = m_Graph.FindNode(move.Id);
        if (!node)
            continue;
        const float x = node->PositionX + 0.5f * GraphCanvas::GetNodeWidth(*node);
        const float y = node->PositionY + 0.5f * canvas.GetNodeRectHeight(*node);
        for (auto it = children.rbegin(); it != children.rend(); ++it)
        {
            const auto& id = (*it)->GetId();
            auto* frame = m_FrameBounds.Find(id);
            if (!frame)
                continue;
            const auto& area = frame->Area;
            if (x >= area.X && x <= area.Right() && y >= area.Y && y <= area.Bottom())
            {
                frame->Selected = true;
                move.Target = id;
                break;
            }
        }
    }
}

void LucAiCanvasPanel::RefreshFrames(bool reconcile)
{
    auto* canvas = m_Canvas.Get();
    auto* layer = m_FrameLayer.Get();
    auto* outlines = m_FrameOutlineLayer.Get();
    const auto extension = m_Graph.Extensions.find(kFrames);
    const auto* frames = extension == m_Graph.Extensions.end() ? nullptr : extension->second.TryObject();
    if (!canvas || !layer || !outlines || m_ListExpanded || m_Comparing ||
        (!reconcile && layer->GetChildren().empty()))
        return;
    if (reconcile)
    {
        m_FramesDirty = false;
        if (!frames)
        {
            m_FrameBounds.Clear();
            m_FrameWidgets.Clear();
            m_FrameOutlines.Clear();
            layer->RemoveAllChildren();
            outlines->RemoveAllChildren();
        }
    }
    if (!frames)
        return;

    if (reconcile || m_FrameBounds.Empty())
    {
        if (m_MovingNodes.empty())
            MeasureFrames(*frames, *canvas);
        else
            UpdateFrameTargets(*canvas, *layer);
    }
    else if (!m_MovingNodes.empty())
    {
        UpdateFrameTargets(*canvas, *layer);
    }

    constexpr std::string_view kFrameOutlinePrefix = "LucAiFrameOutline:";
    if (reconcile)
    {
        for (auto* frameLayer : {layer, outlines})
        {
            for (size_t index = frameLayer->GetChildren().size(); index > 0; --index)
            {
                auto* child = frameLayer->GetChildren()[index - 1].get();
                const auto id = frameLayer == outlines ? child->GetId().substr(kFrameOutlinePrefix.size()) : child->GetId();
                if (!m_FrameBounds.Contains(id))
                {
                    if (frameLayer == outlines)
                        m_FrameOutlines.Erase(id);
                    else
                        m_FrameWidgets.Erase(id);
                    frameLayer->RemoveChild(child);
                }
            }
        }
    }

    float panX, panY, zoom;
    canvas->GetPanZoom(panX, panY, zoom);
    const float viewW = canvas->GetLayoutWidth();
    const float viewH = canvas->GetLayoutHeight();
    const bool cullFrames = viewW > 1.0f && viewH > 1.0f;
    constexpr float kFrameCullMargin = 120.0f;
    for (const auto& [id, bounds] : m_FrameBounds)
    {
        const auto& rect = bounds.Area;
        const Mathematics::Rect rectOnCanvas{
            panX + rect.X * zoom - kFramePadding,
            panY + rect.Y * zoom - kFramePadding - kFrameHeaderHeight,
            rect.Width * zoom + 2.0f * kFramePadding,
            rect.Height * zoom + 2.0f * kFramePadding + kFrameHeaderHeight
        };
        const bool visible = !cullFrames ||
            (rectOnCanvas.Right() >= -kFrameCullMargin &&
             rectOnCanvas.X <= viewW + kFrameCullMargin &&
             rectOnCanvas.Bottom() >= -kFrameCullMargin &&
             rectOnCanvas.Y <= viewH + kFrameCullMargin);

        UIElement* frame = nullptr;
        if (auto* cached = m_FrameWidgets.Find(id))
            frame = *cached;
        UIElement* outlineEl = nullptr;
        if (auto* cached = m_FrameOutlines.Find(id))
            outlineEl = *cached;

        if (!frame)
        {
            if (!reconcile)
                continue;
            auto widget = MakeFrame(id, frames->GetString(id, "Frame"));
            auto outline = BoardLayout(GetOwnerManager()).Create("FrameOutline");
            if (!widget || !outline)
                continue;
            outline->SetId(std::string(kFrameOutlinePrefix) + id);
            frame = BoardLayout::Mount(*layer, std::move(widget));
            outlineEl = BoardLayout::Mount(*outlines, std::move(outline));
            m_FrameWidgets.InsertOrAssign(id, frame);
            m_FrameOutlines.InsertOrAssign(id, outlineEl);
        }

        const bool wasHidden = frame->HasClass("hidden");
        UI::Layout::SetElementHidden(*frame, !visible);
        if (outlineEl)
            UI::Layout::SetElementHidden(*outlineEl, !visible);
        if (!visible)
            continue;

        GraphCanvas::SetDecorationRect(*frame, rectOnCanvas);
        if (reconcile || wasHidden)
            ApplyFrameColorVisuals(id, frame, outlineEl);
        if (reconcile)
        {
            const auto name = frames->GetString(id, "Frame");
            if (auto* title = dynamic_cast<TextField*>(frame->FindById(HashStringId("LucAiFrameTitle:" + id)));
                title && title->GetValue() != name)
                title->SetValueWithoutNotify(name);
        }
        if (outlineEl)
        {
            SetClass(outlineEl, "lucai-frame-selected", bounds.Selected);
            GraphCanvas::SetDecorationRect(*outlineEl, rectOnCanvas);
        }
    }
}

bool LucAiCanvasPanel::AcceptsPayload(UI::Interaction::PayloadTypeId typeId) const
{
    return !m_Cancel && !m_ListExpanded && !m_Comparing &&
        typeId == UI::Interaction::GetPayloadTypeId<AssetPathsDragPayload>();
}

bool LucAiCanvasPanel::HitTestDropTarget(float x, float y, UI::Interaction::DropHit& hit) const
{
    m_DropPosition = {x, y};
    m_DropTargetNodeId.clear();
    if (const auto* inspectorDrop = m_InspectorDropZone.Get();
        inspectorDrop && !inspectorDrop->HasClass("hidden") && inspectorDrop->ContainsPoint(x, y))
    {
        if (const auto* selected = SelectedNode(); selected && selected->TypeId == kReference)
        {
            m_DropTargetNodeId = selected->Id;
            hit.Location = UI::Interaction::DropLocation::OnItem;
            return true;
        }
    }
    const auto* canvas = m_Canvas.Get();
    if (!canvas || !canvas->ContainsPoint(x, y))
        return false;
    const auto graphPos = canvas->WindowToGraphPosition({x, y});
    for (auto it = m_Graph.Nodes.rbegin(); it != m_Graph.Nodes.rend(); ++it)
    {
        if (it->TypeId != kReference)
            continue;
        const float w = GraphCanvas::GetNodeWidth(*it);
        const float h = canvas->GetNodeRectHeight(*it);
        if (graphPos.x >= it->PositionX && graphPos.x <= it->PositionX + w &&
            graphPos.y >= it->PositionY && graphPos.y <= it->PositionY + h)
        {
            m_DropTargetNodeId = it->Id;
            hit.Location = UI::Interaction::DropLocation::OnItem;
            return true;
        }
    }
    hit.Location = UI::Interaction::DropLocation::OnEmptySpace;
    return true;
}

UI::Interaction::DropFeedback LucAiCanvasPanel::CanDrop(const UI::Interaction::DropRequest& request) const
{
    const auto* files = request.payload.TryGet<AssetPathsDragPayload>();
    UI::Interaction::DropFeedback feedback;
    feedback.Allowed = files && !files->paths.empty() && !m_Cancel;
    return feedback;
}

void LucAiCanvasPanel::SetDropPreview(const UI::Interaction::DropPreviewState& state)
{
    auto* canvas = m_Canvas.Get();
    const auto* selected = SelectedNode();
    const bool showCanvas = state.Visible && state.Allowed && m_DropTargetNodeId.empty();
    SetClass(canvas, "lucai-asset-drop", showCanvas);
    if (auto* inspectorDrop = FindById("LucAiInspectorReferenceDropZone"_sid))
        SetClass(inspectorDrop, "lucai-reference-dropzone-active",
                 state.Visible && state.Allowed && selected && selected->TypeId == kReference &&
                     selected->Id == m_DropTargetNodeId);
    for (const auto& node : m_Graph.Nodes)
    {
        if (node.TypeId != kReference || !canvas)
            continue;
        if (auto* zone = canvas->FindById(HashStringId("LucAiReferenceDropZone:" + node.Id)))
        {
            const bool active = state.Visible && state.Allowed && node.Id == m_DropTargetNodeId;
            SetClass(zone->GetParent(), "lucai-asset-drop", active);
            SetClass(zone, "lucai-reference-dropzone-active", active);
        }
    }
}

void LucAiCanvasPanel::PerformDrop(const UI::Interaction::DropRequest& request)
{
    const auto* files = request.payload.TryGet<AssetPathsDragPayload>();
    const auto* canvas = m_Canvas.Get();
    if (!files || !canvas || m_Cancel)
        return;

    const auto destination = ResolveCanvasAsset(m_ProjectRoot, "Assets/LucAI/Imported");
    std::vector<std::filesystem::path> paths;
    std::vector<std::filesystem::path> imported;
    for (const auto& source : files->paths)
    {
        std::error_code error;
        if (!std::filesystem::exists(source, error))
            continue;
        auto relative = RelativePathUnderRoot(source, m_ProjectRoot);
        if (!ResolveCanvasAsset(m_ProjectRoot, relative).empty())
        {
            paths.push_back(std::move(relative));
            continue;
        }
        if (destination.empty() || source.filename().empty())
            continue;
        std::filesystem::create_directories(destination, error);
        if (error)
            continue;
        const auto target = MakeNumberedFilePath(destination, source.filename());
        if (target.empty())
            continue;
        const bool directory = std::filesystem::is_directory(source, error);
        if (error || !(directory ? FileSystem::CopyTree(source, target) : FileSystem::CopyFileContents(source, target)))
            continue;
        imported.push_back(target);
        paths.push_back(RelativePathUnderRoot(target, m_ProjectRoot));
    }
    if (!imported.empty())
        EditorSceneCommands::Get().RegisterImportedAssets(imported);

    const auto location = canvas->WindowToGraphPosition(m_DropPosition);
    const std::string targetNodeId = m_DropTargetNodeId;
    m_DropTargetNodeId.clear();
    PostSafeAction([this, paths = std::move(paths), location, total = files->paths.size(), targetNodeId] {
        AddDroppedAssets(paths, location, total, targetNodeId);
    });
}

void LucAiCanvasPanel::AddDroppedAssets(const std::vector<std::filesystem::path>& paths,
                                       Mathematics::Vector2 location, size_t total,
                                       const std::string& targetReferenceNodeId)
{
    auto* canvas = m_Canvas.Get();
    if (!canvas || m_Cancel)
        return;

    if (!targetReferenceNodeId.empty() && !paths.empty())
    {
        if (auto* target = m_Graph.FindNode(targetReferenceNodeId); target && target->TypeId == kReference)
        {
            for (const auto& path : paths)
            {
                std::error_code error;
                if (ImageMime(path).empty() || !std::filesystem::is_regular_file(m_ProjectRoot / path, error))
                    continue;
                if (m_Collaboration)
                    m_Collaboration->ShareReference(path);
                Edit("Set reference image", [&] {
                    target->Parameters[kFile] = PathToUtf8(path);
                    target->Parameters[kName] = PathToUtf8(path.filename());
                    OnGraphChanged();
                    canvas->RebuildNodeWidgets();
                    canvas->SetSelectedNodeId(target->Id);
                });
                return;
            }
        }
    }

    if (!paths.empty())
    {
        Edit("Add assets to AI Board", [&] {
            std::vector<std::string> selected;
            for (const auto& path : paths)
            {
                std::error_code error;
                const bool image = !ImageMime(path).empty() && std::filesystem::is_regular_file(m_ProjectRoot / path, error);
                if (image && m_Collaboration)
                    m_Collaboration->ShareReference(path);
                auto node = MakeNode(GUID::Generate().ToCompactString(), image ? kReference : kAsset, location.x);
                node.Parameters[kName] = PathToUtf8(path.filename());
                node.Parameters[kFile] = PathToUtf8(path);
                canvas->FindNearestNonOverlappingPosition(node, location.x, location.y, {}, node.PositionX, node.PositionY,
                                                          /*requireMargin=*/true);
                selected.push_back(node.Id);
                m_Graph.Nodes.push_back(std::move(node));
                location.x += kNodeGap;
            }
            if (!selected.empty())
            {
                canvas->RebuildNodeWidgets();
                canvas->SetSelectedNodeIds(selected);
                OnGraphChanged();
            }
        });
    }
    if (paths.size() < total)
        SetStatus(std::to_string(total - paths.size()) + " dropped files could not be added.");
}

void LucAiCanvasPanel::DeleteSelection()
{
    auto* canvas = m_Canvas.Get();
    if (!canvas || m_Cancel)
        return;
    if (!canvas->GetSelectedLinkId().empty())
        canvas->DeleteSelectedLink();
    else
        canvas->DeleteSelectedNodes();
}

void LucAiCanvasPanel::OnWireDrop(const GraphCanvas::WireDrop& drop)
{
    auto* canvas = m_Canvas.Get();
    if (!canvas || m_Cancel)
        return;

    auto choices = canvas->GetWireDropChoices(drop);
    if (choices.empty())
        return;

    if (choices.size() == 1)
    {
        PostSafeAction([this, drop, choice = std::move(choices.front())] {
            if (auto* activeCanvas = m_Canvas.Get(); activeCanvas && !m_Cancel)
                activeCanvas->AddNodeFromWireDrop(drop, choice);
        });
        return;
    }

    canvas->SetWireDropMenuOpen(true);
    std::vector<CanvasMenuItem> items;
    for (const auto& choice : choices)
    {
        const bool generates = choice.TypeId == kGenerate;
        const bool generatesVideo = choice.TypeId == kGenerateVideo;
        const bool generatesModel = choice.TypeId == kGenerate3D;
        const auto* icon = generatesModel ? "editor:Icons/Cube.svg" : generatesVideo ? "editor:Icons/film.svg" :
            generates ? "editor:Icons/sparkles.svg" :
            choice.TypeId == kPrompt ? "editor:Icons/document.svg" : "editor:Icons/image.svg";
        const auto tint = (generates || generatesVideo || generatesModel) ? "--menu-icon-violet"_sid :
            choice.TypeId == kPrompt ? "--menu-icon-blue"_sid : "--menu-icon-teal"_sid;
        items.push_back({choice.DisplayName, icon, tint, [this, drop, choice] {
            if (auto* activeCanvas = m_Canvas.Get(); activeCanvas && !m_Cancel)
                activeCanvas->AddNodeFromWireDrop(drop, choice);
        }});
    }
    if (!PostSafeAction([this, position = drop.Position, items = std::move(items)]() mutable {
        ShowCanvasMenu(position, std::move(items), true);
    }))
        canvas->SetWireDropMenuOpen(false);
}

void LucAiCanvasPanel::OpenCreateMenu(Mathematics::Vector2 position, const std::string& nodeId)
{
    auto* canvas = m_Canvas.Get();
    if (!canvas || m_Cancel)
        return;

    const PendingContextMedia pendingMedia = std::exchange(m_PendingContextMedia, {});
    const float mediaDx = position.x - pendingMedia.X;
    const float mediaDy = position.y - pendingMedia.Y;
    if (!nodeId.empty() && pendingMedia.NodeId == nodeId && !pendingMedia.File.empty() &&
        mediaDx * mediaDx + mediaDy * mediaDy < 16.0f)
    {
        if (m_Graph.FindNode(nodeId) && (!canvas->GetSelectedNodeIds().contains(nodeId)))
            SelectTask(nodeId);
        OpenMediaContextMenu(position, nodeId, pendingMedia.File);
        return;
    }
    const auto* node = m_Graph.FindNode(nodeId);
    if (node && !canvas->GetSelectedNodeIds().contains(nodeId))
        SelectTask(nodeId);
    const auto location = canvas->WindowToGraphPosition(position);
    std::vector<CanvasMenuItem> items{
        {"Add Prompt", "editor:Icons/document.svg", "--menu-icon-blue"_sid, [this, location] { AddNode(kPrompt, location); }},
        {"Add Reference Image", "editor:Icons/image.svg", "--menu-icon-teal"_sid, [this, location] { AddNode(kReference, location); }},
        {"Add Generate Image", "editor:Icons/sparkles.svg", "--menu-icon-violet"_sid, [this, location] { AddNode(kGenerate, location); }},
        {"Add Generate Video", "editor:Icons/film.svg", "--menu-icon-violet"_sid, [this, location] { AddNode(kGenerateVideo, location); }},
        {"Add Generate 3D", "editor:Icons/Cube.svg", "--menu-icon-violet"_sid, [this, location] { AddNode(kGenerate3D, location); }},
        {"Add Note", "editor:Icons/comment.svg", "--menu-icon-gold"_sid, [this, location] { AddNode(kNote, location); }},
        {}
    };
#if !defined(__EMSCRIPTEN__)
    if (node && (node->TypeId == kReference || IsGenerator(*node)))
    {
        const auto file = TaskOutput(*node);
        std::error_code error;
        if (!file.empty() && std::filesystem::is_regular_file(file, error))
        {
            if (node->TypeId == kGenerate3D)
            {
                items.push_back({"Open in Asset View", "editor:Icons/Cube.svg", "--menu-icon-violet"_sid,
                    [this] { OpenPreview(); }});
                if (const auto& reveal = GetEditorAssetActions().ShowInFileManager)
                    items.push_back({ShowInFileManagerLabel(), "editor:Icons/folder.svg", "--menu-icon-teal"_sid,
                        [reveal, file] { reveal(file); }});
            }
            else
            {
                for (size_t i = 0; i < kUpscalers.size(); ++i)
                {
                    items.push_back({std::string("Upscale · ") + kUpscalers[i].Label, "editor:Icons/expand.svg",
                        "--menu-icon-violet"_sid, [this, nodeId, i] { StartUpscale(nodeId, i); }});
                }
                EditorPanelDescriptor descriptor;
                if (EditorPanelRegistry::Get().TryGetPanel("Editroom", descriptor))
                    items.push_back({"Open in Editroom", "editor:Icons/film.svg", "--menu-icon-teal"_sid,
                        [file] { MediaWorkspacePanel::OpenInEditroom({file}); }});
            }
            items.push_back({});
        }
    }
#endif
    if (!canvas->GetSelectedNodeIds().empty())
        items.push_back({"Group selected nodes", "editor:Icons/frame.svg", "--menu-icon-teal"_sid, [this] { GroupSelection(); }});
    if (node)
    {
        const auto frame = Parameter(*node, kFrame);
        if (!frame.empty())
            items.push_back({"Remove frame", nullptr, {}, [this, frame] { RemoveFrame(frame); }});
        items.push_back({"Delete selected", "editor:Icons/trash.svg", "--ui_icon_tint_standard"_sid, [this] { DeleteSelection(); }});
    }
    items.push_back({"Frame all nodes", "editor:Icons/frame_all.svg", "--menu-icon-blue"_sid, [this] {
        if (auto* activeCanvas = m_Canvas.Get())
            activeCanvas->FrameNodesToFit();
    }});
    ShowCanvasMenu(position, std::move(items));
}

void LucAiCanvasPanel::ShowCanvasMenu(Mathematics::Vector2 position, std::vector<CanvasMenuItem> items, bool wireDrop)
{
    auto* canvas = m_Canvas.Get();
    auto* manager = canvas ? canvas->GetOwnerManager() : nullptr;
    auto* platform = manager ? manager->GetPlatform() : nullptr;
    auto* window = platform ? platform->GetNativeWindow() : nullptr;
    if (window && !m_Cancel && !m_ContextMenu)
        m_ContextMenu = CreateContextMenu();
    if (!window || m_Cancel || !m_ContextMenu)
    {
        if (canvas && wireDrop)
            canvas->SetWireDropMenuOpen(false);
        return;
    }

    m_ContextMenu->Clear();
    for (size_t index = 0; index < items.size(); ++index)
    {
        const auto& item = items[index];
        if (!item.Action)
        {
            m_ContextMenu->AddSeparator(0);
            continue;
        }
        const auto command = static_cast<uint32_t>(index + 1);
        m_ContextMenu->AddItem(0, item.Label, command);
        if (item.Icon)
            m_ContextMenu->SetItemIcon(command, item.Icon, ResolveMenuThemeColor(item.Tint, window));
    }
    m_ContextMenu->SetCloseHandler([weakCanvas = m_Canvas, wireDrop] {
        if (wireDrop)
        {
            if (auto* activeCanvas = weakCanvas.Get())
                activeCanvas->SetWireDropMenuOpen(false);
        }
    });
    m_ContextMenu->SetCommandHandler([panel = MakeWeakRef(this), items = std::move(items)](uint32_t selected) {
        auto* owner = panel.Get();
        if (owner && selected > 0 && selected <= items.size() && items[selected - 1].Action)
            owner->PostSafeAction(items[selected - 1].Action);
    });
    m_ContextMenu->Show(window, static_cast<int>(position.x), static_cast<int>(position.y));
    if (wireDrop)
        canvas->SetWireDropMenuOpen(true);
}

void LucAiCanvasPanel::SelectView(bool list)
{
    m_ListExpanded = list;
    m_Comparing = false;
    ApplyView();
}

void LucAiCanvasPanel::ApplyView()
{
    const bool list = m_ListExpanded && !m_Comparing;
    const bool graph = !m_ListExpanded && !m_Comparing;
    Show(FindById("LucAiGraphStage"_sid), graph);
    Show(FindById("LucAiCompare"_sid), m_Comparing);
    Show(FindById("LucAiGrid"_sid), graph);
    Show(FindById("LucAiWires"_sid), graph);
    Show(FindById("LucAiWireStyle"_sid), graph);
    Show(FindById("LucAiFit"_sid), graph);
    Show(FindById("LucAiLayout"_sid), graph);
    Show(FindById("LucAiGroup"_sid), graph);
    SetClass(FindById("LucAiListHost"_sid), "lucai-list-expanded", list);
    SetClass(FindById("LucAiGraphView"_sid), "lucai-view-active", graph);
    SetClass(FindById("LucAiListView"_sid), "lucai-view-active", list);
    RefreshList();
}

std::vector<std::string> LucAiCanvasPanel::ComparisonItems(const Graph::Node& node) const
{
    if (node.TypeId != kReference)
        return OutputTakes(node);
    std::vector<std::string> items;
    if (const auto* history = m_Collaboration ?
        m_Collaboration->GetReferenceVersions(PathFromUtf8(Parameter(node, kFile))) : nullptr)
    {
        for (const auto& version : history->Versions)
            items.push_back(version.Id);
    }
    return items;
}

void LucAiCanvasPanel::OpenComparison(const std::string& reference)
{
    const auto* node = SelectedNode();
    const auto items = node ? ComparisonItems(*node) : std::vector<std::string>{};
    if (items.size() < 2)
        return;
    m_Comparing = true;
    m_CompareNodeId.clear();
    ApplyView();
    RefreshComparison(*node, items, reference);
}

std::string LucAiCanvasPanel::ComparedItem(bool left)
{
    const auto* field = FindById<Dropdown>(left ? "LucAiTakeLeft"_sid : "LucAiTakeRight"_sid).Get();
    const int selected = field ? field->GetSelectedIndex() : -1;
    return selected >= 0 && static_cast<size_t>(selected) < m_CompareTakes.size() ?
        m_CompareTakes[static_cast<size_t>(selected)] : std::string{};
}

void LucAiCanvasPanel::RefreshComparison(const Graph::Node& node, const std::vector<std::string>& items,
                                          const std::string& reference)
{
    const bool isReference = node.TypeId == kReference;
    SetLabel(FindById<Label>("LucAiCompareTitle"_sid).Get(),
             std::string(isReference ? "Compare reference versions" : "Compare takes") + " · " + NodeName(node));
    const bool sameNode = m_CompareNodeId == node.Id;
    if (sameNode && m_CompareTakes == items)
        return;

    const auto oldLeft = sameNode ? ComparedItem(true) : std::string{};
    const auto oldRight = sameNode ? ComparedItem(false) : std::string{};
    m_CompareNodeId = node.Id;
    m_CompareTakes = items;
    std::vector<std::string> labels;
    for (size_t index = 0; index < items.size(); ++index)
    {
        auto label = std::string(isReference ? "Version " : "Take ") + std::to_string(index + 1);
        if (!isReference && index + 1 == items.size())
            label += " (Latest)";
        labels.push_back(std::move(label));
    }
    const auto history = isReference && m_Collaboration ?
        m_Collaboration->GetReferenceVersions(PathFromUtf8(Parameter(node, kFile))) : nullptr;
    auto active = Parameter(node, kReferenceVersion);
    if (history && active.empty())
        active = history->Current;

    const auto latest = static_cast<int>(labels.size()) - 1;
    const auto indexOf = [&items](const std::string& item, int fallback) {
        const auto match = std::ranges::find(items, item);
        return match == items.end() ? fallback : static_cast<int>(match - items.begin());
    };
    int left = indexOf(oldLeft, isReference ? indexOf(active, latest - 1) : latest - 1);
    int right = indexOf(oldRight, indexOf(reference, latest));
    if (left == right && (oldLeft.empty() || oldRight.empty()))
    {
        if (!reference.empty())
            left = right == latest ? latest - 1 : latest;
        else
            right = left == latest ? latest - 1 : latest;
    }
    if (auto* field = FindById<Dropdown>("LucAiTakeLeft"_sid).Get())
        field->SetOptionsFromLabels(labels, left);
    if (auto* field = FindById<Dropdown>("LucAiTakeRight"_sid).Get())
        field->SetOptionsFromLabels(labels, right);
    RefreshTakePreview(true);
    RefreshTakePreview(false);
}

void LucAiCanvasPanel::RefreshTakePreview(bool left)
{
    auto* preview = FindById(left ? "LucAiTakeLeftImage"_sid : "LucAiTakeRightImage"_sid);
    const auto* node = SelectedNode();
    if (!preview || !node)
        return;
    const auto item = ComparedItem(left);
    if (item.empty())
        return;

    const bool reference = node->TypeId == kReference;
    const auto source = PathFromUtf8(Parameter(*node, kFile));
    auto file = ResolveCanvasOutput(m_ProjectRoot, reference ? SharedReferenceVersionPath(source, item) : PathFromUtf8(item));
    std::error_code error;
    if (!std::filesystem::is_regular_file(file, error))
        file.clear();
    ReplacePreview(*preview, file);

    const auto* history = reference && m_Collaboration ? m_Collaboration->GetReferenceVersions(source) : nullptr;
    auto* missing = FindById<Label>(left ? "LucAiTakeLeftMissing"_sid : "LucAiTakeRightMissing"_sid).Get();
    const bool loading = history && std::ranges::find(history->Versions, item,
        &CanvasBoardCollaboration::ReferenceVersion::Id) != history->Versions.end();
    SetLabel(missing, loading ? "Loading reference image…" : "Image unavailable");
    Show(missing, file.empty());
    SetLabel(FindById<Label>(left ? "LucAiTakeLeftLabel"_sid : "LucAiTakeRightLabel"_sid).Get(),
             reference ? (left ? "Left version" : "Right version") : (left ? "Left take" : "Right take"));

    auto* details = FindById<Label>(left ? "LucAiLeftReferenceDetails"_sid : "LucAiRightReferenceDetails"_sid).Get();
    Show(details, reference);
    if (history)
    {
        const auto version = std::ranges::find(history->Versions, item, &CanvasBoardCollaboration::ReferenceVersion::Id);
        if (version != history->Versions.end())
            SetLabel(details, ReferenceAuthor(*version) + " · " + ReferenceDate(version->SavedAt));
    }
    auto* use = FindById<Button>(left ? "LucAiUseLeftReference"_sid : "LucAiUseRightReference"_sid).Get();
    if (use)
    {
        const bool pinned = reference && Parameter(*node, kReferenceVersion) == item;
        Show(use, reference);
        use->SetText(pinned ? "In use" : "Use this version");
        use->SetEnabled(reference && !pinned && !file.empty() && !m_Cancel);
    }
}

void LucAiCanvasPanel::ChooseComparedReference(bool left)
{
    const auto* node = SelectedNode();
    if (!m_Comparing || !node || node->TypeId != kReference || node->Id != m_CompareNodeId || m_Cancel)
        return;
    const auto item = ComparedItem(left);
    const auto path = SharedReferenceVersionPath(PathFromUtf8(Parameter(*node, kFile)), item);
    if (!ExistingImage(m_ProjectRoot, path).empty())
        SetParameter(kReferenceVersion, item);
}

void LucAiCanvasPanel::RefreshList()
{
    auto scroll = FindById<ScrollView>("LucAiTasks"_sid).Get();
    if (!scroll || !scroll->GetViewport())
        return;
    const float offset = scroll->GetScrollY();
    scroll->GetViewport()->RemoveAllChildren();
    const auto count = std::ranges::count_if(m_Graph.Nodes, [](const Graph::Node& node) { return node.TypeId != kNote; });
    constexpr size_t kMaxTaskRows = 200;
    const bool largeBoard = static_cast<size_t>(count) > kMaxTaskRows;
    SetLabel(FindById<Label>("LucAiListHeading"_sid).Get(), "All tasks");
    SetLabel(FindById<Label>("LucAiListCount"_sid).Get(), std::to_string(count));
    if (auto* subtitle = FindById<Label>("LucAiListSubtitle"_sid).Get())
    {
        if (largeBoard)
        {
            subtitle->SetText("Showing " + std::to_string(kMaxTaskRows) + " of " + std::to_string(count));
            subtitle->SetTooltip("Board has " + std::to_string(count) + " tasks; showing first " +
                                 std::to_string(kMaxTaskRows) + " rows in the sidebar");
        }
        Show(subtitle, largeBoard);
    }
    const auto* selected = SelectedNode();
    size_t renderedRows = 0;
    for (const auto& node : m_Graph.Nodes)
    {
        if (node.TypeId == kNote)
            continue;
        if (largeBoard && renderedRows >= kMaxTaskRows && &node != selected)
            continue;
        ++renderedRows;
        const auto* status = m_TaskStatus.Find(node.Id);
        std::string detail;
        std::string label = "Pending";
        if (IsGenerator(node))
        {
            detail = status && !status->Detail.empty() ? status->Detail : InputsSummary(m_Graph, node);
            label = status ? status->Label : Parameter(node, kResult).empty() ? "Pending" :
                node.TypeId == kGenerate3D ? "Model saved" :
                node.TypeId == kGenerateVideo ? "Video saved" : "Image saved";
        }
        else
        {
            detail = Parameter(node, node.TypeId == kPrompt ? kText : kFile);
            const bool missingImage = !largeBoard && node.TypeId == kReference && !detail.empty() &&
                ExistingImage(m_ProjectRoot, PathFromUtf8(OutputParameter(node))).empty();
            label = detail.empty() || missingImage ? "Needs input" : "Ready";
        }
        const auto name = NodeName(node);
        auto row = BoardLayout(GetOwnerManager()).Create<Button>("TaskRow");
        if (!row)
            continue;
        row->SetId("LucAiTask:" + node.Id);
        row->SetTooltip(detail.empty() ? name : name + " · " + detail);
        if (auto* icon = BoardLayout::Part(*row, "Icon"_sid))
            icon->AddClass(TaskIcon(node));
        SetLabel(BoardLayout::Part<Label>(*row, "Name"_sid), name);
        if (auto* state = BoardLayout::Part<Label>(*row, "State"_sid))
        {
            state->AddClass(TaskStateClass(label));
            state->SetText(label);
        }
        if (auto* description = BoardLayout::Part<Label>(*row, "Detail"_sid))
        {
            description->SetText(detail);
            Show(description, m_ListExpanded && !m_Comparing && !detail.empty());
        }
        if (auto* cancelButton = BoardLayout::Part<Button>(*row, "Cancel"_sid))
        {
            const bool isActiveOrQueued = m_Cancel != nullptr && m_NextTask < m_Tasks.size() &&
                std::any_of(m_Tasks.begin() + static_cast<std::ptrdiff_t>(m_NextTask), m_Tasks.end(),
                            [&node](const GenerationTask& task) { return task.NodeId == node.Id; });
            cancelButton->SetId("LucAiTaskCancel:" + node.Id);
            cancelButton->SetTooltip(isActiveOrQueued ? "Cancel task" : "Remove task");
            cancelButton->SetEnabled(isActiveOrQueued || (!m_Cancel && !m_BoardReadOnly));
            cancelButton->RegisterEventHandler(kEventMouseDown, [](UIEvent& e) { e.Stop(); });
            cancelButton->SetOnClick([this, id = node.Id](UIEvent& e) {
                e.Stop();
                PostSafeAction([this, id] { ConfirmCancelTask(id); });
            });
        }
        SetClass(row.get(), "lucai-view-active", selected == &node);
        row->SetOnClick([this, id = node.Id](UIEvent&) { JumpToNode(id); });
        scroll->AddContent(std::move(row));
    }
    scroll->SetScrollY(offset);
    m_ListDirty = false;
}

void LucAiCanvasPanel::ConfirmCancelTask(const std::string& id)
{
    const auto* node = m_Graph.FindNode(id);
    if (!node)
        return;
    const bool isActiveOrQueued = m_Cancel != nullptr && m_NextTask < m_Tasks.size() &&
        std::any_of(m_Tasks.begin() + static_cast<std::ptrdiff_t>(m_NextTask), m_Tasks.end(),
                    [&id](const GenerationTask& task) { return task.NodeId == id; });
    if (!isActiveOrQueued && (m_Cancel || m_BoardReadOnly))
        return;

    auto* manager = GetOwnerManager();
    auto* root = manager ? manager->GetRootElement() : nullptr;
    auto* modal = root ? ConfirmActionModal::FindOrCreate(*root, "LucAiTaskCancelConfirm") : nullptr;
    if (!modal)
        return;

    const std::string name = NodeName(*node);
    modal->SetOnConfirm([panel = MakeWeakRef(this), id] {
        if (auto* current = panel.Get())
            current->CancelOrRemoveTask(id);
    });
    if (isActiveOrQueued)
    {
        modal->Show("Cancel Task",
                    "Cancel \"" + name + "\"? If it is currently running, the active run will be stopped.",
                    "Cancel Task");
    }
    else
    {
        modal->Show("Remove Task",
                    "Remove \"" + name + "\" from this board? You can undo this action.",
                    "Remove");
    }
}

void LucAiCanvasPanel::CancelOrRemoveTask(const std::string& id)
{
    if (m_Cancel != nullptr)
    {
        if (m_NextTask < m_Tasks.size() && m_Tasks[m_NextTask].NodeId == id)
        {
            StopRun();
            return;
        }
        const auto start = m_Tasks.begin() + static_cast<std::ptrdiff_t>(std::min(m_NextTask + 1, m_Tasks.size()));
        const auto it = std::find_if(start, m_Tasks.end(),
                                     [&id](const GenerationTask& task) { return task.NodeId == id; });
        if (it == m_Tasks.end())
            return;
        const std::string name = it->TaskName.empty() ? id : it->TaskName;
        m_Tasks.erase(it);
        m_TaskStatus.InsertOrAssign(id, {"Cancelled", {}});
        m_ListDirty = true;
        RefreshRunControls();
        SetStatus("Cancelled " + name + ".");
        return;
    }

    if (m_BoardReadOnly)
        return;
    const auto* existing = m_Graph.FindNode(id);
    if (!existing)
        return;
    const std::string name = NodeName(*existing);
    Edit("Remove task", [&] {
        std::erase_if(m_Graph.Nodes, [&id](const Graph::Node& node) { return node.Id == id; });
        std::erase_if(m_Graph.Links, [&id](const Graph::Edge& link) {
            return link.SourceNodeId == id || link.TargetNodeId == id;
        });
        m_TaskStatus.Erase(id);
        if (auto* canvas = m_Canvas.Get())
        {
            canvas->RebuildNodeWidgets();
            canvas->ReconcileStateWithModel();
        }
        OnGraphChanged();
    });
    SaveWorkflow();
    SetStatus("Removed " + name + ". Use Undo to restore it.");
}

void LucAiCanvasPanel::RefreshResults()
{
    auto* gallery = FindById("LucAiResults"_sid);
    if (!gallery)
        return;
    gallery->RemoveAllChildren();
    bool hasResults = false;
    constexpr size_t kMaxResultGalleryTiles = 64;
    const auto* selected = SelectedNode();
    size_t addedTiles = 0;
    for (const auto& node : m_Graph.Nodes)
    {
        if (!IsGenerator(node))
            continue;
        if (addedTiles >= kMaxResultGalleryTiles && &node != selected)
            continue;
        const auto image = TaskOutput(node);
        if (image.empty())
            continue;
        ++addedTiles;
        auto button = BoardLayout(GetOwnerManager()).Create<Button>("Result");
        if (!button)
            continue;
        button->SetId("LucAiResult:" + node.Id);
        button->SetTooltip(NodeName(node));
        button->SetOnClick([this, id = node.Id](UIEvent&) { JumpToNode(id); });
        struct TileRightPress
        {
            bool Down = false;
            float X = 0.0f;
            float Y = 0.0f;
        };
        auto rightPress = std::make_shared<TileRightPress>();
        button->RegisterEventHandler(
            kEventMouseDown,
            [this, id = node.Id, image, rightPress, last = std::chrono::steady_clock::time_point{}](UIEvent& e) mutable {
                if (e.Button == Input::kMouseButton_Right)
                {
                    rightPress->Down = true;
                    rightPress->X = e.X;
                    rightPress->Y = e.Y;
                    e.Stop();
                    return;
                }
                if (e.Button != 0)
                    return;
                const auto now = std::chrono::steady_clock::now();
                if (now - last < Platform::GetDoubleClickInterval())
                {
                    last = {};
                    SelectTask(id);
                    if (LowerCaseExtension(image) == ".mp4")
                        PlayPreview(true, false);
                    else if (!ImageMime(image).empty())
                        ShowFullscreenImage(image);
                    e.Stop();
                }
                else
                    last = now;
            });
        button->RegisterEventHandler(kEventMouseUp, [this, id = node.Id, image, rightPress](UIEvent& e) {
            if (e.Button != Input::kMouseButton_Right || !rightPress->Down)
                return;
            rightPress->Down = false;
            const float dx = e.X - rightPress->X;
            const float dy = e.Y - rightPress->Y;
            if (dx * dx + dy * dy >= 16.0f)
                return;
            OpenMediaContextMenu({e.WindowX, e.WindowY}, id, image);
            e.Stop();
        });
        auto* tile = button.get();
        BoardLayout::Mount(*gallery, std::move(button));
        if (const auto& show = GetEditorAssetActions().ShowThumbnail)
            show(*tile, image, 128);
        hasResults = true;
    }
    Show(gallery, hasResults);
    m_ResultsDirty = false;
}

void LucAiCanvasPanel::SelectTask(const std::string& id)
{
    if (auto* canvas = m_Canvas.Get())
        canvas->SetSelectedNodeId(id);
    m_SelectionDirty = true;
    RefreshMinimap();
}

void LucAiCanvasPanel::JumpToNode(const std::string& id)
{
    SelectTask(id);
    auto* canvas = m_Canvas.Get();
    const auto* node = m_Graph.FindNode(id);
    if (!canvas || !node)
        return;
    float panX = 0.f, panY = 0.f, zoom = 1.f;
    canvas->GetPanZoom(panX, panY, zoom);
    const float cw = canvas->GetLayoutWidth();
    const float ch = canvas->GetLayoutHeight();
    const float cx = node->PositionX + GraphCanvas::GetNodeWidth(*node) * 0.5f;
    const float cy = node->PositionY + canvas->GetNodeRectHeight(*node) * 0.5f;
    canvas->SetPanZoom(cw * 0.5f - cx * zoom, ch * 0.5f - cy * zoom, zoom);
    RefreshFrames(false);
    RefreshFloatingZoom();
    RefreshMinimap();
}

void LucAiCanvasPanel::RefreshMinimap()
{
    auto* map = dynamic_cast<MinimapOverlay*>(m_Minimap.Get());
    if (!map)
        return;
    std::vector<MinimapFrameEntry> frames;
    frames.reserve(m_FrameBounds.Size());
    for (const auto& [id, bounds] : m_FrameBounds)
    {
        const auto colorName = m_Graph.Extensions.GetString(std::string(kFrameColorPrefix) + id, "Default");
        frames.push_back({bounds.Area, LookupFrameColor(colorName).Rgb});
    }
    map->UpdateData(m_Graph, frames);
}

void LucAiCanvasPanel::EditNodePrompt(const std::string& id, const std::string& value)
{
    auto* node = m_Graph.FindNode(id);
    if (!node || (node->TypeId != kPrompt && node->TypeId != kNote) || m_Cancel || Parameter(*node, kText) == value)
        return;

    EditText(node->TypeId == kNote ? "Edit AI Board note" : "Edit AI Board prompt", id + ":text", [&] {
        node->Parameters[kText] = value;
        m_ListDirty = true;
        SelectTask(id);
        if (!m_Dirty)
        {
            m_Dirty = true;
            SetStatus("Workflow has unsaved changes.");
        }
    });
}

bool LucAiCanvasPanel::ResizeTextNode(const std::string& id, TextResizePhase phase, Mathematics::Vector2 delta)
{
    auto* canvas = m_Canvas.Get();
    auto* node = m_Graph.FindNode(id);
    if (!canvas || !node || (node->TypeId != kPrompt && node->TypeId != kNote))
    {
        if (m_TextResize && m_TextResize->NodeId == id)
        {
            m_TextResize->Undo.Commit();
            m_TextResize.reset();
        }
        return false;
    }

    if (phase == TextResizePhase::Begin)
    {
        if (m_Cancel || m_BoardReadOnly || m_TextResize)
            return false;

        float panX, panY, zoom;
        canvas->GetPanZoom(panX, panY, zoom);
        TextResize resize{id, {GraphCanvas::GetNodeWidth(*node), TextAreaHeight(*node)}, zoom, {}, {}, {}};
        if (const auto original = node->Parameters.find(kTextHeight); original != node->Parameters.end())
            resize.OriginalHeight = original->second;
        if (const auto original = node->Extensions.find(GraphNodeMetrics::kNodeWidthExtension);
            original != node->Extensions.end())
            resize.OriginalWidth = original->second;
        if (m_Undo)
        {
            resize.Undo = m_Undo->BeginInteractiveEdit(node->TypeId == kNote ? "Resize note" : "Resize prompt",
                                                       MakeHistoryTarget());
            if (!resize.Undo)
                return false;
        }
        m_TextResize.emplace(std::move(resize));
        return true;
    }

    if (!m_TextResize || m_TextResize->NodeId != id)
        return false;
    auto& resize = *m_TextResize;
    if (m_Undo && !resize.Undo)
    {
        m_TextResize.reset();
        return false;
    }

    Mathematics::Vector2 size = resize.StartSize;
    if (phase != TextResizePhase::Cancel)
    {
        size.x = std::clamp(size.x + GraphCanvas::SnapGraphCoordinate(delta.x / resize.Zoom),
                            GraphNodeMetrics::kMinNodeWidthGraph, GraphNodeMetrics::kMaxNodeWidthGraph);
        size.y = std::clamp(size.y + GraphCanvas::SnapGraphCoordinate(delta.y / resize.Zoom),
                            kMinTextHeight, kMaxTextHeight);
    }
    if (size.x != GraphCanvas::GetNodeWidth(*node) || size.y != TextAreaHeight(*node))
    {
        const auto apply = [&] {
            auto setDimension = [](Graph::GraphObject& fields, const char* key, float value, float start,
                                   const std::optional<Graph::GraphValue>& original) {
                if (value != start)
                    fields[key] = static_cast<double>(value);
                else if (original)
                    fields[key] = *original;
                else
                    fields.erase(key);
            };
            setDimension(node->Extensions, GraphNodeMetrics::kNodeWidthExtension, size.x,
                         resize.StartSize.x, resize.OriginalWidth);
            setDimension(node->Parameters, kTextHeight, size.y, resize.StartSize.y, resize.OriginalHeight);
            canvas->RefreshBoundNodeValues();
        };
        if (resize.Undo)
            resize.Undo.Preview(apply);
        else
            apply();
    }

    if (phase == TextResizePhase::Preview)
        return true;

    if (size != resize.StartSize)
    {
        canvas->ResolveAllNodeOverlaps();
        canvas->RefreshBoundNodeValues();
        OnGraphChanged();
    }
    resize.Undo.Commit();
    m_TextResize.reset();
    return true;
}

void LucAiCanvasPanel::SelectNodeTake(const std::string& id, const std::string& file)
{
    auto* node = m_Graph.FindNode(id);
    if (!node || m_Cancel)
        return;
    const auto takes = OutputTakes(*node);
    if (std::ranges::find(takes, file) == takes.end())
        return;

    SelectTask(id);
    if (OutputParameter(*node) == file)
        return;
    Edit("Select take", [&] {
        node->Parameters[kActiveTake] = file;
        if (auto* canvas = m_Canvas.Get())
            canvas->RefreshBoundNodeValues();
        OnGraphChanged();
    });
}

Graph::Node* LucAiCanvasPanel::SelectedNode()
{
    return m_Canvas.Get() ? m_Graph.FindNode(m_Canvas.Get()->GetSelectedNodeId()) : nullptr;
}

const Graph::Node* LucAiCanvasPanel::SelectedNode() const
{
    return m_Canvas.Get() ? m_Graph.FindNode(m_Canvas.Get()->GetSelectedNodeId()) : nullptr;
}

void LucAiCanvasPanel::RefreshReferenceVersions(const Graph::Node* node)
{
    const auto selectedVersion = node ? Parameter(*node, kReferenceVersion) : std::string{};
    const auto source = node ? PathFromUtf8(Parameter(*node, kFile)) : std::filesystem::path{};
    const auto* versions = node && m_Collaboration ? m_Collaboration->GetReferenceVersions(source) : nullptr;
    const bool multiple = versions && versions->Versions.size() > 1;
    Show(FindById("LucAiReferenceVersionGroup"_sid),
         !selectedVersion.empty() || (versions && !versions->Versions.empty()));
    Show(FindById("LucAiCompareReferences"_sid), multiple);
    auto* dropdown = FindById<Dropdown>("LucAiReferenceVersion"_sid).Get();
    Show(dropdown, multiple || !selectedVersion.empty());
    m_ReferenceOptionsPending = node && dropdown && dropdown->IsPopupOpen();
    if (node && dropdown && !m_ReferenceOptionsPending)
    {
        std::vector<Dropdown::Option> options{{.value = "", .label = "Follow shared version"}};
        if (versions)
        {
            for (const auto& item : versions->Versions)
            {
                auto label = "Version " + std::to_string(options.size());
                if (item.Id == versions->Current)
                    label += " (Shared)";
                options.push_back({.value = item.Id, .label = std::move(label)});
            }
        }
        auto selected = std::ranges::find(options, selectedVersion, &Dropdown::Option::value);
        if (selected == options.end())
        {
            options.push_back({.value = selectedVersion, .label = "Saved version"});
            selected = std::prev(options.end());
        }
        dropdown->SetOptions(options, static_cast<int>(selected - options.begin()));
    }

    auto* gallery = FindById("LucAiReferenceGallery"_sid);
    if (!gallery)
        return;
    gallery->RemoveAllChildren();
    if (!versions)
        return;

    const auto active = selectedVersion.empty() ? versions->Current : selectedVersion;
    for (size_t index = 0; index < versions->Versions.size(); ++index)
    {
        const auto& item = versions->Versions[index];
        const auto label = "Version " + std::to_string(index + 1);
        auto row = BoardLayout(GetOwnerManager()).Create<Button>("ReferenceRow");
        if (!row)
            continue;
        auto* thumbnail = BoardLayout::Part(*row, "Thumbnail"_sid);
        if (!thumbnail)
            continue;
        row->SetId("LucAiReferenceThumbnail:" + std::to_string(index + 1));
        row->SetTooltip((multiple ? "Compare " : "") + label + " · " +
                        ReferenceAuthor(item) + " · " + ReferenceDate(item.SavedAt));
        SetClass(row.get(), "lucai-result-selected", item.Id == active);
        SetLabel(BoardLayout::Part<Label>(*row, "Name"_sid), item.Id == active ? label + " · In use" : label);
        SetLabel(BoardLayout::Part<Label>(*row, "Author"_sid), ReferenceAuthor(item));
        SetLabel(BoardLayout::Part<Label>(*row, "Date"_sid), ReferenceDate(item.SavedAt, true));
        row->SetOnClick([this, id = item.Id](UIEvent&) { PostSafeAction([this, id] { OpenComparison(id); }); });
        BoardLayout::Mount(*gallery, std::move(row));
        const auto path = item.Id == versions->Current ? source : SharedReferenceVersionPath(source, item.Id);
        if (const auto file = ExistingImage(m_ProjectRoot, path); !file.empty() && GetEditorAssetActions().ShowThumbnail)
        {
            thumbnail->RemoveAllChildren();
            GetEditorAssetActions().ShowThumbnail(*thumbnail, file, 128);
        }
    }
}

void LucAiCanvasPanel::RefreshSelection()
{
    if (auto* picker = FindById<Dropdown>("LucAiLayout"_sid).Get())
    {
        const auto mode = m_Graph.Extensions.GetString(kBoardLayout, "Custom");
        const int idx = mode == "Vertical Strip" ? 3 : mode == "Strip" ? 2 : mode == "Auto" ? 1 : 0;
        picker->SetSelectedIndexWithoutNotify(idx);
        if (auto* canvas = m_Canvas.Get())
            canvas->SetWheelScrollsVertically(mode == "Vertical Strip");
    }
    const auto* node = SelectedNode();
    if (auto* map = dynamic_cast<MinimapOverlay*>(m_Minimap.Get()))
        map->UpdateSelection(node);
    const bool prompt = node && (node->TypeId == kPrompt || node->TypeId == kNote);
    const bool reference = node && node->TypeId == kReference;
    const bool asset = node && node->TypeId == kAsset;
    const bool generate = node && IsGenerator(*node);
    const auto takes = generate ? OutputTakes(*node) : std::vector<std::string>{};
    const bool video = node && node->TypeId == kGenerateVideo;
    const bool model = node && node->TypeId == kGenerate3D;
    if (auto* compare = FindById<Button>("LucAiCompareTakes"_sid).Get())
    {
        Show(compare, !model && takes.size() > 1);
        if (!model && takes.size() > 1)
            compare->SetText("Compare takes (" + std::to_string(takes.size()) + ")");
    }
    if (m_Comparing)
    {
        const auto items = reference ? ComparisonItems(*node) : takes;
        if (items.size() > 1)
        {
            if (m_CompareNodeId == node->Id && m_CompareTakes == items)
            {
                RefreshTakePreview(true);
                RefreshTakePreview(false);
            }
            else
                RefreshComparison(*node, items);
        }
        else
            SelectView(m_ListExpanded);
    }
    Show(FindById("LucAiRerun"_sid), generate && !m_Cancel && !m_BoardReadOnly);
    Show(FindById("LucAiTaskSection"_sid), node != nullptr);

    const std::string nextSelectionId = node ? node->Id : std::string{};
    if (m_HighlightedSelectionId != nextSelectionId)
    {
        if (!m_HighlightedSelectionId.empty())
        {
            SetClass(FindById(HashStringId("LucAiTask:" + m_HighlightedSelectionId)), "lucai-view-active", false);
            SetClass(FindById(HashStringId("LucAiResult:" + m_HighlightedSelectionId)), "lucai-result-selected", false);
        }
        m_HighlightedSelectionId = nextSelectionId;
    }
    if (!m_HighlightedSelectionId.empty())
    {
        SetClass(FindById(HashStringId("LucAiTask:" + m_HighlightedSelectionId)), "lucai-view-active", true);
        SetClass(FindById(HashStringId("LucAiResult:" + m_HighlightedSelectionId)), "lucai-result-selected", true);
    }
    SetLabel(FindById<Label>("LucAiSelected"_sid).Get(), node ? NodeName(*node) : "Select a task");
    Show(FindById("LucAiNameGroup"_sid), node != nullptr);
    if (m_SpeechInput && m_SpeechInput->IsRunning() && (!prompt || node->Id != m_DictationNodeId))
        StopPromptDictation(/*commit=*/true);
    Show(FindById("LucAiPromptGroup"_sid), prompt);
    Show(FindById("LucAiPromptMic"_sid), prompt && m_SpeechInput != nullptr && !m_Cancel && !m_BoardReadOnly);
    Show(FindById("LucAiReferenceGroup"_sid), reference || asset);
    Show(FindById("LucAiChooseReference"_sid), reference);
    Show(FindById("LucAiRevealAsset"_sid), asset);
    Show(FindById("LucAiGenerationGroup"_sid), generate && !video && !model);
    Show(FindById("LucAiVideoGroup"_sid), video);
    Show(FindById("LucAiModelGroup"_sid), model);
    Show(FindById("LucAiDelete"_sid), node != nullptr || (m_Canvas.Get() && !m_Canvas.Get()->GetSelectedLinkId().empty()));
    if (node)
    {
        const auto value = Parameter(*node, kName);
        if (auto* name = FindById<TextField>("LucAiTaskName"_sid).Get(); name && name->GetValue() != value)
            name->SetValueWithoutNotify(value);
    }
    if (prompt)
    {
        SetLabel(FindById<Label>("LucAiTextLabel"_sid).Get(), node->TypeId == kNote ? "Note" : "Prompt");
        if (auto field = FindById<TextArea>("LucAiPrompt"_sid).Get())
            field->SetValueWithoutNotify(Parameter(*node, kText));
    }
    if (reference || asset)
    {
        const auto file = Parameter(*node, kFile);
        Show(FindById("LucAiInspectorReferenceDropZone"_sid), reference && file.empty());
        SetLabel(FindById<Label>("LucAiReferenceName"_sid).Get(), file.empty() ? "Choose an image under Assets." : file);
    }
    RefreshReferenceVersions(reference ? node : nullptr);
    if (generate && !video && !model)
    {
        if (auto ratio = FindById<Dropdown>("LucAiRatio"_sid).Get())
        {
            const auto value = Parameter(*node, kRatio);
            const auto option = std::ranges::find(kRatios, value);
            ratio->SetSelectedIndexWithoutNotify(option == kRatios.end() ? 0 : static_cast<int>(option - kRatios.begin()));
        }
        if (auto* backend = FindById<Dropdown>("LucAiImageBackend"_sid).Get())
        {
            const auto option = std::ranges::find(kImageBackends, Parameter(*node, kImageBackend));
            backend->SetSelectedIndexWithoutNotify(option == kImageBackends.end() ? 0 : static_cast<int>(option - kImageBackends.begin()));
        }
        const auto resolutionValue = Parameter(*node, kImageResolution);
        if (auto* res = FindById<Dropdown>("LucAiImageResolution"_sid).Get())
        {
            const auto option = std::ranges::find(kImageResolutionOptions, resolutionValue);
            res->SetSelectedIndexWithoutNotify(option == kImageResolutionOptions.end() ? 0 : static_cast<int>(option - kImageResolutionOptions.begin()));
        }
        const bool localImage = Parameter(*node, kImageBackend) == kLocalImageBackend;
        Show(FindById("LucAiImageDimensions"_sid), localImage);
        if (localImage)
        {
            const auto size = PlanLocalImageSize(Parameter(*node, kRatio), resolutionValue);
            if (auto* dims = FindById<Label>("LucAiImageDimensions"_sid).Get())
                dims->SetText(std::to_string(size.Width) + " × " + std::to_string(size.Height));
        }
        Show(FindById("LucAiLocalImageOptions"_sid), localImage);
        if (localImage)
        {
            if (auto* steps = FindById<Dropdown>("LucAiImageSteps"_sid).Get())
                steps->SetSelectedIndexWithoutNotify(ImageSteps(*node) - 1);
            const auto loraPath = Parameter(*node, kImageLoraPath);
            RefreshImageLoraOptions(loraPath);
            Show(FindById("LucAiImageLoraScaleGroup"_sid), !loraPath.empty());
            if (auto* scale = FindById<Dropdown>("LucAiImageLoraScale"_sid).Get())
            {
                const auto stored = Parameter(*node, kImageLoraScale);
                const auto target = stored.empty() ? std::string("1.0") : stored;
                const auto option = std::ranges::find(kImageLoraScaleOptions, target);
                const auto fallback = std::ranges::find(kImageLoraScaleOptions, std::string("1.0"));
                const auto selected = option != kImageLoraScaleOptions.end() ? option : fallback;
                scale->SetSelectedIndexWithoutNotify(selected == kImageLoraScaleOptions.end() ? 0 : static_cast<int>(selected - kImageLoraScaleOptions.begin()));
            }
        }
    }
    if (model)
    {
        const bool ohMyGameModel = Parameter(*node, kModelBackend) == kOhMyGameModelBackend;
        const auto error = ohMyGameModel ? std::string() : ModelBackendConfigurationError();
        SetLabel(FindById<Label>("LucAiModelBackendStatus"_sid).Get(),
                 ohMyGameModel ? "OhMyGame · Local studio"
                               : (error.empty() ? ModelBackendDisplayName() + " · Ready" : error));
        const auto selectOption = [this, node](StringId id, const char* key, const std::vector<std::string>& options) {
            if (auto* dropdown = FindById<Dropdown>(id).Get())
            {
                const auto option = std::ranges::find(options, Parameter(*node, key));
                dropdown->SetSelectedIndexWithoutNotify(option == options.end() ? 0 : static_cast<int>(option - options.begin()));
            }
        };
        selectOption("LucAiModelBackend"_sid, kModelBackend, kModelBackends);
        selectOption("LucAiModelTopology"_sid, kModelTopology, kModelTopologyOptions);
        selectOption("LucAiModelRigging"_sid, kModelRigging, kModelRiggingOptions);
        selectOption("LucAiModelAnimation"_sid, kModelAnimation, kModelAnimationOptions);
        selectOption("LucAiModelFormat"_sid, kModelFormat, kModelFormatOptions);
    }
    if (video)
    {
        const bool hasFirstFrame = std::ranges::any_of(m_Graph.Links, [node](const Graph::Edge& link) {
            return link.TargetNodeId == node->Id && link.TargetPortId == kReferencePort;
        });
        Show(FindById("LucAiVideoRatioGroup"_sid), !hasFirstFrame);
        Show(FindById("LucAiVideoAdaptive"_sid), hasFirstFrame);
        const auto selectOption = [this, node](StringId id, const char* key, const std::vector<std::string>& options) {
            if (auto* dropdown = FindById<Dropdown>(id).Get())
            {
                const auto option = std::ranges::find(options, Parameter(*node, key));
                dropdown->SetSelectedIndexWithoutNotify(option == options.end() ? 0 : static_cast<int>(option - options.begin()));
            }
        };
        selectOption("LucAiVideoRatio"_sid, kRatio, kVideoRatioOptions);
        const bool local = Parameter(*node, kVideoBackend) == kLocalVideoBackend;
        Show(FindById("LucAiVideoResolution"_sid), !local);
        Show(FindById("LucAiLocalVideoResolution"_sid), local);
        selectOption("LucAiVideoBackend"_sid, kVideoBackend, kVideoBackends);
        if (local)
            selectOption("LucAiLocalVideoResolution"_sid, kVideoResolution, kLocalVideoResolutionOptions);
        else
            selectOption("LucAiVideoResolution"_sid, kVideoResolution, kVideoResolutionOptions);
        Show(FindById("LucAiLocalOptions"_sid), local);
        int limit = kMaxVideoDuration;
        if (local)
        {
            GenerationTask task;
            task.Resolution = Parameter(*node, kVideoResolution);
            task.AspectRatio = Parameter(*node, kRatio);
            Image::ImageHeader header{};
            for (const auto& link : m_Graph.Links)
            {
                if (link.TargetNodeId != node->Id || link.TargetPortId != kReferencePort)
                    continue;
                if (const auto* input = m_Graph.FindNode(link.SourceNodeId))
                    header = Image::ReadImageHeader(TaskOutput(*input));
                break;
            }
            limit = LocalDurationLimit(task, header.Width, header.Height);
            task.Duration = std::min(limit, VideoDuration(*node));
            const auto framing = PlanLocalVideoFraming(task, header.Width, header.Height);
            if (auto* label = FindById<Label>("LucAiDimensions"_sid).Get())
                label->SetText(std::to_string(framing.ContentWidth) + " × " + std::to_string(framing.ContentHeight) +
                               "   •   " + std::to_string(limit) + " s max");
            if (auto* steps = FindById<Dropdown>("LucAiSteps"_sid).Get())
                steps->SetSelectedIndexWithoutNotify(VideoSteps(*node) - 1);
        }
        if (auto* duration = FindById<Dropdown>("LucAiVideoDuration"_sid).Get())
        {
            std::vector<std::string> options;
            for (int seconds = kMinVideoDuration; seconds <= limit; ++seconds)
                options.push_back(std::to_string(seconds));
            duration->SetOptionsFromLabels(options, std::min(limit, VideoDuration(*node)) - kMinVideoDuration);
        }
    }
    if (auto* open = FindById<Button>("LucAiOpenPreview"_sid).Get())
        open->SetText(video ? "Play in Asset View" : "Open in Asset View");
    auto* previewIcon = FindById("LucAiPreviewIcon"_sid);
    SetClass(previewIcon, "lucai-icon-play", video);
    SetClass(previewIcon, "lucai-icon-model", model);
    SetClass(previewIcon, "lucai-icon-image", !video && !model);
    const auto preview = SelectedOutput();
#if !defined(__EMSCRIPTEN__)
    EditorPanelDescriptor descriptor;
    Show(FindById("LucAiEditroom"_sid), !model && !preview.empty() && EditorPanelRegistry::Get().TryGetPanel("Editroom", descriptor));
    Show(FindById("LucAiUpscaler"_sid), node && !model && (reference || generate) && !preview.empty() && !m_Cancel && !m_BoardReadOnly);
    Show(FindById("LucAiUpscale"_sid), node && !model && (node->TypeId == kReference || generate) && !preview.empty() && !m_Cancel && !m_BoardReadOnly);
#endif
    Show(FindById("LucAiTransport"_sid), video && !preview.empty());
    Show(FindById("LucAiPreviewGroup"_sid), !preview.empty());
    if (auto* outRes = FindById<Label>("LucAiOutputResolution"_sid).Get())
    {
        std::string resText;
        if (!preview.empty() && !video && !model)
        {
            const auto header = Image::ReadImageHeader(preview);
            if (header.Width > 0 && header.Height > 0)
                resText = "Output: " + std::to_string(header.Width) + " × " + std::to_string(header.Height);
        }
        outRes->SetText(resText);
        Show(outRes, !resText.empty());
    }
    if (preview != m_PreviewPath)
    {
        if (auto* image = FindById("LucAiPreviewImage"_sid))
            ReplacePreview(*image, preview);
        m_PreviewPath = preview;
    }
    m_SelectionDirty = false;
}

void LucAiCanvasPanel::OnGraphChanged()
{
    m_TaskStatus.EraseIf([this](const std::string& id, const TaskStatus&) { return !m_Graph.FindNode(id); });
    m_ListDirty = m_SelectionDirty = m_ResultsDirty = m_FramesDirty = true;
    RefreshMinimap();
    if (!m_Dirty)
    {
        m_Dirty = true;
        SetStatus("Workflow has unsaved changes.");
    }
}

void LucAiCanvasPanel::SetParameter(const char* key, const std::string& value)
{
    if (auto* node = SelectedNode(); node && !m_Cancel)
    {
        if (key == kText)
        {
            EditNodePrompt(node->Id, value);
            if (auto* canvas = m_Canvas.Get())
                canvas->RefreshBoundNodeValues();
            return;
        }
        if (Parameter(*node, key) == value)
            return;
        const auto apply = [this, node, key, &value] {
            if (key == kReferenceVersion)
            {
                const auto file = PathFromUtf8(Parameter(*node, kFile)).lexically_normal();
                for (auto& reference : m_Graph.Nodes)
                {
                    if (reference.TypeId == kReference && PathFromUtf8(Parameter(reference, kFile)).lexically_normal() == file)
                    {
                        if (value.empty())
                            reference.Parameters.erase(kReferenceVersion);
                        else
                            reference.Parameters[kReferenceVersion] = value;
                    }
                }
            }
            else if (key == kImageLoraPath && value.empty())
                node->Parameters.erase(kImageLoraPath);
            else
                node->Parameters[key] = value;
            if (key == kFile)
                node->Parameters.erase(kReferenceVersion);
            OnGraphChanged();
            if (auto* canvas = m_Canvas.Get())
            {
                if (key == kFile)
                    canvas->ResolveAllNodeOverlaps();
                canvas->RefreshBoundNodeValues();
            }
        };
        if (key == kName)
            EditText("Rename AI Board node", node->Id + ":title", apply);
        else
        {
            const char* title = "Change aspect ratio";
            if (key == kFile)
                title = "Choose reference image";
            else if (key == kReferenceVersion)
                title = "Choose reference version";
            else if (key == kVideoResolution)
                title = "Change video resolution";
            else if (key == kVideoBackend)
                title = "Change video backend";
            else if (key == kImageBackend)
                title = "Change image backend";
            else if (key == kImageResolution)
                title = "Change image resolution";
            else if (key == kImageSteps)
                title = "Change image sampling steps";
            else if (key == kImageLoraPath)
                title = value.empty() ? "Clear image LoRA" : "Choose image LoRA";
            else if (key == kImageLoraScale)
                title = "Change LoRA strength";
            else if (key == kVideoSteps)
                title = "Change sampling steps";
            else if (key == kVideoDuration)
                title = "Change video duration";
            else if (key == kModelTopology)
                title = "Change 3D topology";
            else if (key == kModelRigging)
                title = "Change 3D rigging";
            else if (key == kModelAnimation)
                title = "Change 3D animation";
            else if (key == kModelFormat)
                title = "Change 3D export format";
            Edit(title, apply);
        }
    }
}

void LucAiCanvasPanel::TogglePromptDictation()
{
    if (!m_SpeechInput)
        return;
    if (m_SpeechInput->IsRunning())
    {
        m_SpeechInput->Finish();
        return;
    }
    const auto* node = SelectedNode();
    if (!node || (node->TypeId != kPrompt && node->TypeId != kNote) || m_Cancel || m_BoardReadOnly)
        return;
    m_DictationNodeId = node->Id;
    m_DictationBase = Parameter(*node, kText);
    if (!m_DictationBase.empty() && m_DictationBase.back() != ' ' && m_DictationBase.back() != '\n')
        m_DictationBase.push_back(' ');
    m_DictationTranscript.clear();
    if (auto* mic = FindById("LucAiPromptMic"_sid))
        mic->AddClass("lucai-mic-button-listening");
    Platform::SpeechInput::Callbacks callbacks;
    callbacks.Transcript = [this](const std::string& transcript) {
        m_DictationTranscript = transcript;
        const auto* selected = SelectedNode();
        if (!selected || selected->Id != m_DictationNodeId)
            return;
        if (auto* field = FindById<TextArea>("LucAiPrompt"_sid).Get())
            field->SetValueWithoutNotify(m_DictationBase + transcript);
    };
    callbacks.State = [this](bool listening, const std::string& message) {
        if (auto* mic = FindById("LucAiPromptMic"_sid))
            SetClass(mic, "lucai-mic-button-listening", listening);
        if (!message.empty())
            SetStatus(message);
        if (!listening)
        {
            const std::string nodeId = std::move(m_DictationNodeId);
            const std::string finalText = m_DictationBase + m_DictationTranscript;
            m_DictationNodeId.clear();
            m_DictationBase.clear();
            m_DictationTranscript.clear();
            if (!nodeId.empty() && !finalText.empty() && !m_Cancel && !m_BoardReadOnly)
                EditNodePrompt(nodeId, finalText);
        }
    };
    m_SpeechInput->Start(std::move(callbacks));
}

void LucAiCanvasPanel::StopPromptDictation(bool commit)
{
    if (!m_SpeechInput)
        return;
    if (commit)
    {
        if (m_SpeechInput->IsRunning())
            m_SpeechInput->Finish();
        return;
    }
    m_SpeechInput->Cancel();
    m_DictationNodeId.clear();
    m_DictationBase.clear();
    m_DictationTranscript.clear();
    if (auto* mic = FindById("LucAiPromptMic"_sid))
        mic->RemoveClass("lucai-mic-button-listening");
}

void LucAiCanvasPanel::ChooseReference(const std::string& nodeId)
{
    const auto* node = nodeId.empty() ? SelectedNode() : m_Graph.FindNode(nodeId);
    if (!node || node->TypeId != kReference || m_Cancel || m_BoardReadOnly)
        return;
    const auto file = Platform::SelectFile(m_ProjectRoot / "Assets", "Images", "*.png;*.jpg;*.jpeg;*.webp");
    if (file.empty())
        return;
    const auto relative = RelativePathUnderRoot(file, m_ProjectRoot);
    if (ResolveCanvasAsset(m_ProjectRoot, relative).empty() || ImageMime(file).empty())
    {
        SetStatus("Choose a PNG, JPEG, or WebP under this project’s Assets folder.");
        return;
    }
    if (m_Collaboration)
        m_Collaboration->ShareReference(relative);
    if (!nodeId.empty())
    {
        SelectTask(nodeId);
        if (auto* manager = GetOwnerManager())
            manager->FocusElement(m_Canvas.Get());
    }
    SetParameter(kFile, PathToUtf8(relative));
}

void LucAiCanvasPanel::ChooseImageLora()
{
    auto* node = SelectedNode();
    if (!node || node->TypeId != kGenerate || m_Cancel)
        return;
    std::filesystem::path startFolder = m_ProjectRoot / "Assets";
    std::error_code error;
    const auto current = PathFromUtf8(Parameter(*node, kImageLoraPath));
    if (!current.empty() && current.is_absolute() && std::filesystem::is_directory(current.parent_path(), error) && !error)
        startFolder = current.parent_path();
    else if (const char* home = std::getenv("HOME"); home && *home)
    {
        const auto models = PathFromUtf8(home) / "Models";
        if (std::filesystem::is_directory(models, error) && !error)
            startFolder = models;
    }
    const auto file = Platform::SelectFile(startFolder, "LoRA Adapters", "*.safetensors");
    if (file.empty())
        return;
    SetParameter(kImageLoraPath, PathToUtf8(file));
}

void LucAiCanvasPanel::RefreshImageLoraOptions(const std::string& selectedPath)
{
    auto* lora = FindById<Dropdown>("LucAiImageLora"_sid).Get();
    if (!lora || lora->IsMenuOpen())
        return;
    std::vector<Dropdown::Option> options;
    options.push_back({.value = "", .label = "None"});
    const auto discovered = DiscoverLocalImageLoras(m_ProjectRoot);
    options.reserve(options.size() + discovered.size() + 2);
    int selectedIndex = 0;
    for (const auto& entry : discovered)
    {
        if (entry.Path == selectedPath)
            selectedIndex = static_cast<int>(options.size());
        options.push_back({.value = entry.Path, .label = entry.Label});
    }
    if (!selectedPath.empty() && selectedIndex == 0)
    {
        const auto selectedFile = PathFromUtf8(selectedPath);
        auto label = PathToUtf8(selectedFile.stem());
        if (label.empty())
            label = PathToUtf8(selectedFile.filename());
        selectedIndex = static_cast<int>(options.size());
        options.push_back({.value = selectedPath, .label = std::move(label)});
    }
    options.push_back({.value = kBrowseImageLoraAction, .label = "Browse...", .action = true, .separatorBefore = true});
    lora->SetOptions(options, selectedIndex);
}

std::filesystem::path LucAiCanvasPanel::SelectedOutput()
{
    const auto* node = SelectedNode();
    return node ? TaskOutput(*node) : std::filesystem::path{};
}

std::string LucAiCanvasPanel::ResolveFastPanPreviewPath(const Graph::Node& node)
{
    if (node.Id.empty() || node.TypeId == kPrompt || node.TypeId == kNote)
        return {};
    const std::string param = (node.TypeId == kAsset) ? Parameter(node, kFile) : OutputParameter(node);
    if (param.empty() || IsAudioFile(PathFromUtf8(param)))
        return {};

    if (const auto* cached = m_FastPanPreviews.Find(node.Id); cached && cached->MediaParameter == param)
    {
        if (!cached->ThumbnailPath.empty())
            return cached->ThumbnailPath;
        if (cached->Requested)
            return {};
    }

    const auto& requestThumb = GetEditorAssetActions().RequestThumbnailPath;
    if (!requestThumb)
        return {};

    constexpr uint32_t kMaxNewRequestsPerFrame = 8u;
    if (m_FastPanThumbRequestsThisFrame >= kMaxNewRequestsPerFrame)
        return {};

    const std::filesystem::path resolved = ResolveCanvasOutput(m_ProjectRoot, PathFromUtf8(param));
    if (resolved.empty())
        return {};

    m_FastPanPreviews.InsertOrAssign(node.Id, FastPanPreviewCacheEntry{param, {}, true});
    ++m_FastPanThumbRequestsThisFrame;

    const std::string immediate = requestThumb(
        *this, resolved, 128,
        [this, nodeId = node.Id, param](const std::string& thumbPath) {
            auto* entry = m_FastPanPreviews.Find(nodeId);
            if (!entry || entry->MediaParameter != param)
                return;
            entry->ThumbnailPath = thumbPath;
            if (auto* canvas = m_Canvas.Get())
                canvas->MarkDirty(UIElement::VisualDirty);
        });
    if (!immediate.empty())
    {
        if (auto* entry = m_FastPanPreviews.Find(node.Id); entry && entry->MediaParameter == param)
            entry->ThumbnailPath = immediate;
    }
    return immediate;
}

std::filesystem::path LucAiCanvasPanel::TaskOutput(const Graph::Node& node) const
{
    return ResolveCanvasOutput(m_ProjectRoot, PathFromUtf8(OutputParameter(node)));
}

void LucAiCanvasPanel::PlayPreview(bool fullscreen, bool restart)
{
    auto* manager = GetOwnerManager();
    auto* root = manager ? manager->GetRootElement() : nullptr;
    auto* player = root ? dynamic_cast<VideoPlayerModal*>(root->FindById("EditorVideoPlayer"_sid)) : nullptr;
    auto* host = FindById("LucAiPreviewImage"_sid);
    if (!player || !host || host->GetChildren().empty() || LowerCaseExtension(m_PreviewPath) != ".mp4")
        return;
    const std::string selectedId = m_Canvas.Get() ? m_Canvas.Get()->GetSelectedNodeId() : std::string{};
    if (const auto* node = m_Graph.FindNode(selectedId))
    {
        std::vector<std::string> revs;
        if (LowerCaseExtension(m_PreviewPath) == ".mp4")
            revs.push_back(PathToUtf8(m_PreviewPath));
        for (const auto& take : OutputTakes(*node))
        {
            const auto p = ResolveCanvasOutput(m_ProjectRoot, PathFromUtf8(take));
            const auto utf8 = PathToUtf8(p);
            if (LowerCaseExtension(p) == ".mp4" &&
                std::find(revs.begin(), revs.end(), utf8) == revs.end())
                revs.push_back(utf8);
        }
        player->SetTakeRevisions(revs);
    }
    player->Preview(PathToUtf8(m_PreviewPath), host->GetChildren().front().get(),
                    FindById<Button>("LucAiPlay"_sid).Get(), fullscreen, restart);
}

void LucAiCanvasPanel::ShowFullscreenImage(const std::filesystem::path& file)
{
    auto* manager = GetOwnerManager();
    auto* root = manager ? manager->GetRootElement() : nullptr;
    if (!root || file.empty() || ImageMime(file).empty())
        return;
    CloseFullscreenImage();

    auto overlay = std::make_unique<UIElement>();
    overlay->SetId("LucAiFullscreenOverlay");
    overlay->AddClass("lucai-fullscreen-overlay");
    overlay->SetFocusable(true);
    auto picture = std::make_unique<UIElement>();
    picture->AddClass("lucai-fullscreen-image");
    auto* picturePtr = picture.get();
    overlay->AddChild(std::move(picture));
    overlay->RegisterEventHandler(
        kEventMouseDown,
        [this, last = std::chrono::steady_clock::time_point{}](UIEvent& e) mutable {
            if (e.Button != 0)
                return;
            const auto now = std::chrono::steady_clock::now();
            if (now - last < Platform::GetDoubleClickInterval())
            {
                last = {};
                PostSafeAction([this] { CloseFullscreenImage(); });
            }
            else
                last = now;
            e.Stop();
        });
    overlay->RegisterEventHandler(kEventKeyDown, [this](UIEvent& e) {
        if (e.Key == Input::kKeyCode_Escape)
        {
            PostSafeAction([this] { CloseFullscreenImage(); });
            e.Stop();
        }
    });
    auto* mounted = overlay.get();
    root->AddChild(std::move(overlay));
    m_FullscreenOverlay = MakeWeakRef(mounted);
    m_FullscreenPath = file;
    manager->FocusElement(mounted);
    if (const auto& show = GetEditorAssetActions().ShowImage)
        show(*picturePtr, file);
    else if (const auto& thumb = GetEditorAssetActions().ShowThumbnail)
        thumb(*picturePtr, file, 2048);
}

void LucAiCanvasPanel::CloseFullscreenImage()
{
    if (auto* overlay = m_FullscreenOverlay.Get())
    {
        if (auto* parent = overlay->GetParent())
            parent->RemoveChild(overlay);
    }
    m_FullscreenOverlay = {};
    m_FullscreenPath.clear();
}

void LucAiCanvasPanel::OpenPreview()
{
    const auto file = SelectedOutput();
    if (const auto& preview = GetEditorAssetActions().Preview; preview && !file.empty())
        preview(file);
}

void LucAiCanvasPanel::SetStatus(const std::string& status)
{
    m_Status = status;
    SetLabel(FindById<Label>("LucAiStatus"_sid).Get(), m_Status);
}

void LucAiCanvasPanel::RefreshHistoryButtons()
{
    const bool ready = m_Undo && !m_Cancel && !m_BoardReadOnly;
    if (auto* button = FindById("LucAiUndo"_sid))
        button->SetEnabled(ready && m_Undo->CanUndo());
    if (auto* button = FindById("LucAiRedo"_sid))
        button->SetEnabled(ready && m_Undo->CanRedo());
}

void LucAiCanvasPanel::RefreshRunControls()
{
    RefreshHistoryButtons();
    const bool running = m_Cancel != nullptr;
    const bool stopping = running && m_Cancel->load();
    auto updatePauseControl = [&](StringId buttonId, StringId iconId) {
        auto* pause = FindById<Button>(buttonId).Get();
        Show(pause, running && !stopping);
        if (pause)
        {
            pause->SetText(m_PauseQueue ? "Resume" : "Pause");
            pause->SetTooltip(m_PauseQueue ? "Resume the paused queue"
                                           : "Pause the queue after the current task");
        }
        if (auto* icon = FindById(iconId))
        {
            SetClass(icon, "lucai-icon-pause", !m_PauseQueue);
            SetClass(icon, "lucai-icon-play", m_PauseQueue);
        }
    };
    auto updateStopControl = [&](StringId buttonId) {
        auto* stop = FindById<Button>(buttonId).Get();
        Show(stop, running);
        if (stop)
        {
            stop->SetText(stopping ? "Stopping…" : "Stop");
            stop->SetEnabled(!stopping);
        }
    };
    updatePauseControl("LucAiPause"_sid, "LucAiPauseIcon"_sid);
    updatePauseControl("LucAiStripPause"_sid, "LucAiStripPauseIcon"_sid);
    updateStopControl("LucAiStop"_sid);
    updateStopControl("LucAiStripStop"_sid);
    Show(FindById("LucAiRun"_sid), !running && !m_BoardReadOnly);
    const auto* selected = SelectedNode();
    Show(FindById("LucAiRerun"_sid), !running && !m_BoardReadOnly && selected && IsGenerator(*selected));
    if (auto* host = FindById("LucAiGraphHost"_sid))
        host->SetEnabled(!m_BoardReadOnly);
    if (auto* style = FindById("LucAiWireStyle"_sid))
        style->SetEnabled(!m_BoardReadOnly);
    if (auto* canvas = m_Canvas.Get())
    {
        canvas->SetReadOnly(running || m_BoardReadOnly);
        canvas->RefreshBoundNodeValues();
    }
    const StringId editControls[] = {
        "LucAiTaskName"_sid, "LucAiPrompt"_sid, "LucAiChooseReference"_sid, "LucAiRatio"_sid,
        "LucAiDelete"_sid, "LucAiAddPrompt"_sid, "LucAiAddReference"_sid, "LucAiAddGenerator"_sid,
        "LucAiLayout"_sid, "LucAiAddNote"_sid, "LucAiGroup"_sid, "LucAiSave"_sid, "LucAiImport"_sid,
        "LucAiPullOhMyGame"_sid, "LucAiPushOhMyGame"_sid,
        "LucAiFloatingAddPrompt"_sid, "LucAiFloatingAddReference"_sid, "LucAiFloatingAddGenerate"_sid,
        "LucAiAddVideo"_sid, "LucAiAddModel"_sid,
        "LucAiVideoRatio"_sid, "LucAiVideoResolution"_sid, "LucAiVideoDuration"_sid,
        "LucAiVideoBackend"_sid, "LucAiSteps"_sid, "LucAiLocalVideoResolution"_sid, "LucAiReferenceVersion"_sid,
        "LucAiImageBackend"_sid, "LucAiImageResolution"_sid, "LucAiImageSteps"_sid, "LucAiImageLora"_sid, "LucAiImageLoraScale"_sid,
        "LucAiModelBackend"_sid, "LucAiModelTopology"_sid, "LucAiModelRigging"_sid, "LucAiModelAnimation"_sid, "LucAiModelFormat"_sid,
        "LucAiUpscaler"_sid, "LucAiUpscale"_sid
    };
    for (const auto id : editControls)
    {
        if (auto* control = FindById(id))
            control->SetEnabled(!running && !m_BoardReadOnly);
    }

    if (auto progress = FindById<ProgressBar>("LucAiProgress"_sid).Get())
    {
        Show(progress, !m_Tasks.empty());
        if (!m_Tasks.empty())
        {
            progress->SetMax(static_cast<float>(m_Tasks.size()));
            progress->SetValue(static_cast<float>(m_Completed));
        }
    }
}

void LucAiCanvasPanel::StartRun(bool selectedOnly, bool compareTake, const std::string& frame)
{
    if (m_Cancel || m_BoardReadOnly)
        return;
    if (m_ProjectRoot.empty() || !m_WorkflowReadable)
    {
        SetStatus("Open a project with an accessible AI Board workflow first.");
        return;
    }

    const auto* selected = SelectedNode();
    if (selectedOnly && (!selected || !IsGenerator(*selected)))
    {
        SetStatus("Select a generation task to rerun it.");
        return;
    }

    auto run = frame.empty() ? PlanRun(m_Graph, selectedOnly ? selected->Id : std::string{}) :
                               PlanGroupVideos(m_Graph, frame);

    if (!run.Error.empty())
    {
        SetStatus(run.Error);
        return;
    }
    for (const auto& task : run.Tasks)
    {
        if (!task.Reference.empty() && ExistingImage(m_ProjectRoot, task.Reference).empty())
        {
            SetStatus(m_Collaboration ? "Reference image unavailable. Wait for the shared image or choose a local copy." :
                                       "Reference image unavailable. Choose a project image or restore the upstream take.");
            return;
        }
        if (task.Model)
        {
            if (const auto error = ModelBackendConfigurationError(); !error.empty())
            {
                SetStatus(error);
                return;
            }
            continue;
        }
        if (task.LocalImage)
        {
            if (const auto error = LocalImageConfigurationError(); !error.empty())
            {
                SetStatus(error);
                return;
            }
            continue;
        }
        if (task.LocalVideo)
        {
            if (const auto error = LocalVideoConfigurationError(); !error.empty())
            {
                SetStatus(error);
                return;
            }
            continue;
        }
        if (!HttpClient::IsAvailable())
        {
            SetStatus("Cloud generation requires HTTP support.");
            return;
        }
        const char* variable = task.Video ? "MINIMAX_API_KEY" : "GEMINI_API_KEY";
        const char* key = std::getenv(variable);
        if (!key || !*key)
        {
            SetStatus(std::string("Set ") + variable + " in the editor environment to run this workflow.");
            return;
        }
    }
    if (!SaveWorkflow())
        return;
    QueueTasks(std::move(run.Tasks), selectedOnly, compareTake);
}

void LucAiCanvasPanel::StartUpscale(const std::string& id, size_t preset)
{
    if (preset >= kUpscalers.size())
        return;
    const auto* source = m_Graph.FindNode(id);
    if (!source || m_Cancel || m_BoardReadOnly || !SaveWorkflow())
        return;
    GenerationTask task;
    task.NodeId = id;
    task.OriginalTake = OutputParameter(*source);
    task.Reference = TaskOutput(*source);
    if (task.Reference.empty())
        return;
    task.Video = source->TypeId == kGenerateVideo;
    task.LocalVideo = task.Video;
    task.Upscale = true;
    task.Upscaler = kUpscalers[preset];
    QueueTasks({task}, true, false);
}

void LucAiCanvasPanel::QueueTasks(std::vector<GenerationTask> tasks, bool selectedOnly, bool compareTake)
{
    if (!m_Channel)
        m_Channel = std::make_unique<JobSystem::JobChannel>(EngineCore::GetInstance().GetJobSystem(),
                        JobSystem::JobChannelDesc{.Name = "AI Board generation", .MaxRunning = 1});
    m_SelectionDirty = true;
    m_Tasks = std::move(tasks);
    m_OpenComparisonAfterRun = selectedOnly && compareTake;
    if (!selectedOnly)
        m_TaskStatus.Clear();
    m_FastPanPreviews.Clear();
    m_RunImages.Clear();
    m_NextTask = m_Completed = m_Succeeded = 0;
    for (const auto& task : m_Tasks)
        m_TaskStatus.InsertOrAssign(task.NodeId, {"Queued", {}});
    m_Cancel = std::make_shared<std::atomic<bool>>(false);
    m_ListDirty = true;
    RefreshRunControls();
    StartNextTask();
}

void LucAiCanvasPanel::TogglePauseQueue()
{
    if (!m_Cancel || m_Cancel->load())
        return;
    m_PauseQueue = !m_PauseQueue;
    RefreshRunControls();
    if (!m_PauseQueue && !m_Job.IsValid() && m_PendingVideo.Id.empty() && m_PendingModel.TaskId.empty() &&
        m_PendingModel.ExportId.empty())
        StartNextTask();
    else
        SetStatus(m_PauseQueue ? "Pausing after this task…" : "Queue resumed.");
}

void LucAiCanvasPanel::StopRun()
{
    if (!m_Cancel)
        return;
    m_Cancel->store(true);
    if (!m_Job.IsValid() && m_PendingVideo.Id.empty() && m_PendingModel.TaskId.empty() && m_PendingModel.ExportId.empty())
    {
        FinishRun();
        return;
    }
    const auto& task = m_Tasks[m_NextTask];
    SetStatus(task.Model ? "Stopping locally. Tripo Studio may continue generating online…" :
              task.Video && !task.LocalVideo ? "Stopping locally. MiniMax may continue generating online…" :
                                               "Stopping generation…");
    RefreshRunControls();
}

void LucAiCanvasPanel::StartNextTask()
{
    while (m_NextTask < m_Tasks.size())
    {
        if (m_Cancel->load())
            break;
        if (m_PauseQueue)
        {
            SetStatus("Queue paused.");
            RefreshRunControls();
            return;
        }
        auto task = m_Tasks[m_NextTask];
        if (!task.UpstreamImageId.empty())
        {
            const auto* upstream = m_RunImages.Find(task.UpstreamImageId);
            if (!upstream)
            {
                m_TaskStatus.InsertOrAssign(task.NodeId, {"Blocked", "The upstream task did not produce an image."});
                ++m_Completed;
                ++m_NextTask;
                continue;
            }
            task.Reference = *upstream;
        }

        const auto id = task.NodeId;
        m_Job = m_Channel->Submit([task = std::move(task), root = m_ProjectRoot, cancel = m_Cancel] {
            return GenerateCanvasTake(task, root, *cancel);
        });
        if (!m_Job.IsValid())
        {
            m_TaskStatus.InsertOrAssign(id, {"Failed", "The job system stopped before the request started."});
            ++m_Completed;
            ++m_NextTask;
            continue;
        }
        m_TaskStatus.InsertOrAssign(id, {"Running", {}});
        SetStatus(m_Tasks[m_NextTask].Upscale ? std::string("Upscaling with ") + m_Tasks[m_NextTask].Upscaler.Label + "…" :
                  std::string(m_Tasks[m_NextTask].Model ? "Generating 3D model " :
                              m_Tasks[m_NextTask].Video ? "Generating video " : "Generating image ") +
                  std::to_string(m_NextTask + 1) + " of " + std::to_string(m_Tasks.size()) + "…");
        RefreshRunControls();
        m_ListDirty = true;
        RefreshRunControls();
        return;
    }
    FinishRun();
}

void LucAiCanvasPanel::FinishTask()
{
    const auto& task = m_Tasks[m_NextTask];
    const auto id = task.NodeId;
    GenerationResult result;
    if (!m_Job.TryGetResult(result))
        result.Error = "The generation job did not return a result.";

    if (!result.Pending.Id.empty() && !m_Cancel->load())
    {
        m_Job = {};
        m_PendingVideo = std::move(result.Pending);
        return;
    }
    if ((!result.PendingModel.TaskId.empty() || !result.PendingModel.ExportId.empty()) && !m_Cancel->load())
    {
        m_Job = {};
        m_PendingModel = std::move(result.PendingModel);
        if (!m_PendingModel.StatusDetail.empty())
        {
            m_TaskStatus.InsertOrAssign(id, {"Running", m_PendingModel.StatusDetail});
            SetStatus(m_PendingModel.StatusDetail);
            m_ListDirty = true;
        }
        return;
    }
    if (!result.File.empty())
    {
        if (m_Tasks[m_NextTask].Model)
            RegisterImportedCanvasModel(ResolveCanvasAsset(m_ProjectRoot, result.File));
        if (m_Collaboration && !m_Tasks[m_NextTask].Model)
        {
            const auto* targetNode = m_Graph.FindNode(id);
            if (targetNode && targetNode->TypeId == kReference)
                m_Collaboration->ShareReference(result.File);
            else
                m_Collaboration->ShareGeneratedTake(result.File);
        }
        if (!m_Tasks[m_NextTask].Video && !m_Tasks[m_NextTask].Model)
            m_RunImages.InsertOrAssign(id, result.File);
        if (auto* node = m_Graph.FindNode(id))
        {
            Edit("Generate take", [&] {
                if (node->TypeId == kReference)
                {
                    auto copy = MakeNode(GUID::Generate().ToCompactString(), kReference, 0.0f);
                    copy.Parameters[kFile] = PathToUtf8(result.File);
                    copy.Parameters[kName] = Parameter(*node, kName) + " 2×";
                    copy.PositionX = node->PositionX + kNodeGap;
                    copy.PositionY = node->PositionY;
                    if (auto* canvas = m_Canvas.Get())
                        canvas->FindNearestNonOverlappingPosition(copy, copy.PositionX, copy.PositionY, {},
                                                                  copy.PositionX, copy.PositionY, /*requireMargin=*/true);
                    m_Graph.Nodes.push_back(std::move(copy));
                }
                else
                    RecordOutputTake(*node, PathToUtf8(result.File), task.OriginalTake);
                OnGraphChanged();
                if (auto* canvas = m_Canvas.Get())
                {
                    canvas->ResolveAllNodeOverlaps();
                    canvas->RebuildNodeWidgets();
                }
            });
        }
        m_TaskStatus.InsertOrAssign(id, {"Done", PathToUtf8(result.File)});
        ++m_Succeeded;
        m_ResultsDirty = true;
        // Commit the original before running the optional pass ahead of dependent nodes.
        if (!task.Upscale && task.Upscaler.Scale > 0 && !m_Cancel->load())
        {
            GenerationTask upscale;
            upscale.NodeId = id;
            upscale.OriginalTake = PathToUtf8(result.File);
            upscale.Reference = ResolveCanvasAsset(m_ProjectRoot, result.File);
            upscale.Video = task.Video;
            upscale.LocalVideo = task.Video;
            upscale.Upscale = true;
            upscale.Upscaler = task.Upscaler;
            m_Tasks.insert(m_Tasks.begin() + m_NextTask + 1, std::move(upscale));
        }
    }
    else
        m_TaskStatus.InsertOrAssign(id, {m_Cancel->load() ? "Stopped" : "Failed", result.Error});

    ++m_Completed;
    ++m_NextTask;
    m_Job = {};
    m_ListDirty = m_SelectionDirty = true;
    StartNextTask();
}

void LucAiCanvasPanel::FinishRun()
{
    m_PauseQueue = false;
    const bool stopped = m_Cancel->load();
    for (; m_NextTask < m_Tasks.size(); ++m_NextTask)
        m_TaskStatus.InsertOrAssign(m_Tasks[m_NextTask].NodeId, {"Stopped", {}});
    m_PendingVideo = {};
    m_PendingModel = {};
    m_Cancel.reset();

    const bool saved = m_Succeeded == 0 || SaveWorkflow();
    std::string summary = stopped ? "Stopped. " : "";
    if (stopped && std::ranges::any_of(m_Tasks, [](const GenerationTask& task) { return task.Video && !task.LocalVideo; }))
        summary += "Submitted video tasks may continue on MiniMax. ";
    if (stopped && std::ranges::any_of(m_Tasks, [](const GenerationTask& task) { return task.Model; }))
        summary += "Submitted 3D tasks may continue on Tripo Studio. ";
    summary += std::to_string(m_Succeeded) + " of " + std::to_string(m_Tasks.size()) + " outputs saved.";
    if (!saved)
        summary += " Could not save the workflow.";
    if (m_Succeeded < m_Tasks.size())
        summary += " See Workflow List for task details.";
    SetStatus(summary);
    m_ListDirty = m_SelectionDirty = true;
    RefreshRunControls();
    const auto* selected = SelectedNode();
    if (m_OpenComparisonAfterRun && m_Succeeded == 1 && selected && selected->Id == m_Tasks.front().NodeId)
        OpenComparison();
}

void LucAiCanvasPanel::Update()
{
    m_FastPanThumbRequestsThisFrame = 0;
    if (m_SpeechInput)
        m_SpeechInput->Poll();
    const auto* manager = GetOwnerManager();
    if ((m_MoveEdit || m_FrameMove || m_FrameResize || !m_MovingNodes.empty()) && (!manager || !manager->IsMouseCaptured()))
    {
        const bool movedFrame = m_FrameMove.has_value() || m_FrameResize.has_value();
        m_FrameMove.reset();
        m_FrameResize.reset();
        m_MovingNodes.clear();
        m_MoveEdit.Commit();
        if (movedFrame)
            OnGraphChanged();
    }
    if (m_TextResize && (!manager || !manager->IsMouseCaptured()))
    {
        const auto id = m_TextResize->NodeId;
        ResizeTextNode(id, TextResizePhase::Cancel, {});
    }
    if (m_TextEdit)
    {
        if (!manager || manager->GetFocusedElementId() != m_TextEditorFocus)
            m_TextEdit.Commit();
    }
    if (auto* map = dynamic_cast<MinimapOverlay*>(m_Minimap.Get()))
    {
        if (map->IsDragging() && (!manager || !manager->IsMouseCaptured()))
            map->EndDrag();
        else
            map->StepSmoothPan();
        map->UpdateSelection(SelectedNode());
    }
    if (m_Canvas.Get())
        m_Canvas.Get()->FlushDeferredModelMutation();
    if (m_Job.IsValid() && m_Job.IsDone())
        FinishTask();
    if (!m_PendingVideo.Id.empty())
    {
        if (m_Cancel->load())
            FinishRun();
        else if (std::chrono::steady_clock::now() >= m_PendingVideo.NextQuery)
        {
            m_Job = m_Channel->Submit([video = std::exchange(m_PendingVideo, PendingVideo{}),
                                       root = m_ProjectRoot, cancel = m_Cancel]() mutable {
                return CheckCanvasVideo(std::move(video), root, *cancel);
            });
            if (!m_Job.IsValid())
                FinishTask();
        }
    }
    if (!m_PendingModel.TaskId.empty() || !m_PendingModel.ExportId.empty())
    {
        if (m_Cancel->load())
            FinishRun();
        else if (std::chrono::steady_clock::now() >= m_PendingModel.NextQuery)
        {
            m_Job = m_Channel->Submit([model = std::exchange(m_PendingModel, PendingModelGeneration{}),
                                       root = m_ProjectRoot, cancel = m_Cancel]() mutable {
                return CheckCanvasModel(std::move(model), root, *cancel);
            });
            if (!m_Job.IsValid())
                FinishTask();
        }
    }
    UpdateCollaboration();
    UpdateOhMyGameSync();
    RefreshFloatingZoom();
    if (m_ListDirty)
        RefreshList();
    if (m_ResultsDirty)
    {
        RefreshResults();
        m_SelectionDirty = true;
    }
    if (m_ReferenceOptionsPending)
    {
        const auto* version = FindById<Dropdown>("LucAiReferenceVersion"_sid).Get();
        if (!version || !version->IsPopupOpen())
        {
            m_ReferenceOptionsPending = false;
            m_SelectionDirty = true;
        }
    }
    if (m_SelectionDirty)
        RefreshSelection();
    if (m_FramesDirty)
        RefreshFrames(true);

    const auto now = std::chrono::steady_clock::now();
    if (now - m_LastMediaTick >= std::chrono::milliseconds(33))
    {
        m_LastMediaTick = now;
        auto* root = manager ? manager->GetRootElement() : nullptr;
        auto* videoModal = root ? dynamic_cast<VideoPlayerModal*>(root->FindById("EditorVideoPlayer"_sid)) : nullptr;
        std::erase_if(m_MountedNodeWidgets, [videoModal](const WeakRef<LucAiGraphNode>& ref) {
            auto* node = ref.Get();
            if (!node)
                return true;
            node->RefreshMediaPlayback(videoModal);
            return false;
        });
    }
}
} // namespace GameEngine::Editor::LucAi
