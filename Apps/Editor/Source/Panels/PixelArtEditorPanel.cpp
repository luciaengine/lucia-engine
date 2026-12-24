#include "Panels/PixelArtEditorPanel.h"

#include "EditorContext.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/Checkbox.h"
#include "UI/Controls/Dropdown.h"
#include "UI/Controls/IntField.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/TextField.h"
#include "UI/UIEvents.h"
#include "UI/UIPrimitive.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace GameEngine
{

namespace
{

constexpr float kCanvasPaddingPx = 8.0f;
const uint32_t kBgColor = UI::PackColor(0.08f, 0.08f, 0.10f, 1.0f);
const uint32_t kCheckerA = UI::PackColor(0.22f, 0.23f, 0.26f, 1.0f);
const uint32_t kCheckerB = UI::PackColor(0.16f, 0.17f, 0.19f, 1.0f);
const uint32_t kGridLine = UI::PackColor(0.0f, 0.0f, 0.0f, 0.25f);
const uint32_t kFrameBorder = UI::PackColor(0.35f, 0.38f, 0.44f, 1.0f);

std::unique_ptr<UIElement> MakeRow(const char* id)
{
    auto row = std::make_unique<UIElement>();
    row->SetId(id);
    row->AddClass("row");
    return row;
}

std::unique_ptr<Label> MakeLabel(const char* text)
{
    auto label = std::make_unique<Label>();
    label->SetText(text);
    return label;
}

std::unique_ptr<Button> MakeButton(const std::string& id, const std::string& text)
{
    auto button = std::make_unique<Button>();
    button->SetId(id);
    button->SetText(text);
    button->AddClass("small");
    return button;
}

} // namespace

// ---------------------------------------------------------------------------
// PixelCanvasViewport
// ---------------------------------------------------------------------------

PixelCanvasViewport::PixelCanvasViewport()
{
    SetId("PixelCanvasViewport");
    RegisterEventHandler(kEventMouseDown, [this](UIEvent& e) { HandleMouseDown(e); });
    RegisterEventHandler(kEventMouseMove, [this](UIEvent& e) { HandleMouseMove(e); });
    RegisterEventHandler(kEventMouseUp, [this](UIEvent& e) { HandleMouseUp(e); });
}

bool PixelCanvasViewport::PointerToPixel(float localX, float localY, int32& outX, int32& outY) const
{
    if (!m_Canvas || m_Canvas->Width() == 0 || m_Canvas->Height() == 0)
        return false;
    const float w = GetLayoutWidth();
    const float h = GetLayoutHeight();
    const float availW = std::max(0.0f, w - 2.0f * kCanvasPaddingPx);
    const float availH = std::max(0.0f, h - 2.0f * kCanvasPaddingPx);
    const float cell = std::floor(std::min(availW / static_cast<float>(m_Canvas->Width()),
                                           availH / static_cast<float>(m_Canvas->Height())));
    if (cell <= 0.0f)
        return false;
    const float drawW = cell * static_cast<float>(m_Canvas->Width());
    const float drawH = cell * static_cast<float>(m_Canvas->Height());
    const float originX = kCanvasPaddingPx + (availW - drawW) * 0.5f;
    const float originY = kCanvasPaddingPx + (availH - drawH) * 0.5f;
    const int32 px = static_cast<int32>(std::floor((localX - originX) / cell));
    const int32 py = static_cast<int32>(std::floor((localY - originY) / cell));
    if (px < 0 || py < 0 || static_cast<uint32>(px) >= m_Canvas->Width() ||
        static_cast<uint32>(py) >= m_Canvas->Height())
        return false;
    outX = px;
    outY = py;
    return true;
}

void PixelCanvasViewport::HandleMouseDown(UIEvent& e)
{
    int32 px = 0;
    int32 py = 0;
    if (!PointerToPixel(e.X, e.Y, px, py) || !m_OnPixelAction)
        return;
    m_Dragging = true;
    m_DragButton = e.Button;
    e.Capture(this);
    m_OnPixelAction(px, py, e.Button, true, false);
    e.Stop();
}

void PixelCanvasViewport::HandleMouseMove(UIEvent& e)
{
    if (!m_Dragging || !m_OnPixelAction)
        return;
    int32 px = 0;
    int32 py = 0;
    if (PointerToPixel(e.X, e.Y, px, py))
        m_OnPixelAction(px, py, m_DragButton, false, false);
    e.Stop();
}

void PixelCanvasViewport::HandleMouseUp(UIEvent& e)
{
    if (!m_Dragging)
        return;
    int32 px = 0;
    int32 py = 0;
    if (m_OnPixelAction && PointerToPixel(e.X, e.Y, px, py))
        m_OnPixelAction(px, py, m_DragButton, false, true);
    m_Dragging = false;
    e.Stop();
}

void PixelCanvasViewport::OnGeneratePrimitives(UI::PrimitiveEmitContext& ctx, const ResolvedStyle&,
                                               float x, float y, float w, float h)
{
    if (w <= 1.0f || h <= 1.0f)
        return;
    ctx.Emit(UI::MakeRect(x, y, w, h, kBgColor));
    if (!m_Canvas || m_Canvas->Width() == 0 || m_Canvas->Height() == 0)
        return;

    const float cs = ctx.ContentScale;
    const float pad = kCanvasPaddingPx * cs;
    const float availW = std::max(0.0f, w - 2.0f * pad);
    const float availH = std::max(0.0f, h - 2.0f * pad);
    const float cell = std::floor(std::min(availW / static_cast<float>(m_Canvas->Width()),
                                           availH / static_cast<float>(m_Canvas->Height())));
    if (cell <= 0.0f)
        return;

    const float drawW = cell * static_cast<float>(m_Canvas->Width());
    const float drawH = cell * static_cast<float>(m_Canvas->Height());
    const float ox = x + pad + (availW - drawW) * 0.5f;
    const float oy = y + pad + (availH - drawH) * 0.5f;

    std::vector<uint8> comp;
    m_Canvas->CompositeWithOnionSkin(m_Canvas->ActiveFrameIndex(), m_OnionSkin, m_OnionSkin, m_OnionAlpha, comp);

    for (uint32 py = 0; py < m_Canvas->Height(); ++py)
    {
        for (uint32 px = 0; px < m_Canvas->Width(); ++px)
        {
            const float cx = ox + static_cast<float>(px) * cell;
            const float cy = oy + static_cast<float>(py) * cell;
            ctx.Emit(UI::MakeRect(cx, cy, cell, cell, ((px + py) % 2 == 0) ? kCheckerA : kCheckerB));
            const size_t idx = (static_cast<size_t>(py) * m_Canvas->Width() + px) * 4u;
            if (comp[idx + 3] > 0u)
            {
                const uint32_t col = UI::PackColor(comp[idx + 0] / 255.0f, comp[idx + 1] / 255.0f,
                                                   comp[idx + 2] / 255.0f, comp[idx + 3] / 255.0f);
                ctx.Emit(UI::MakeRect(cx, cy, cell, cell, col));
            }
        }
    }

    if (m_ShowGrid && cell >= 4.0f * cs)
    {
        const float thick = std::max(1.0f, 1.0f * cs);
        for (uint32 px = 1; px < m_Canvas->Width(); ++px)
            ctx.Emit(UI::MakeRect(ox + static_cast<float>(px) * cell, oy, thick, drawH, kGridLine));
        for (uint32 py = 1; py < m_Canvas->Height(); ++py)
            ctx.Emit(UI::MakeRect(ox, oy + static_cast<float>(py) * cell, drawW, thick, kGridLine));
    }

    UI::UIPrimitive border = UI::MakeRect(ox, oy, drawW, drawH, 0u);
    UI::AddBorder(border, 1.0f * cs, kFrameBorder);
    ctx.Emit(border);
}

// ---------------------------------------------------------------------------
// PixelArtEditorPanel
// ---------------------------------------------------------------------------

PixelArtEditorPanel::PixelArtEditorPanel()
    : DockPanel("Pixel Art")
{
    SetId("PixelArtEditor");
    BuildLayout();
}

void PixelArtEditorPanel::BuildLayout()
{
    auto topRow = MakeRow("PixelArtTopRow");
    topRow->AddChild(MakeLabel("W"));
    auto wf = std::make_unique<IntField>();
    wf->SetId("PixelArtWidth");
    wf->SetValueWithoutNotify(static_cast<int32_t>(m_Canvas.Width()));
    m_WidthField = wf.get();
    topRow->AddChild(std::move(wf));

    topRow->AddChild(MakeLabel("H"));
    auto hf = std::make_unique<IntField>();
    hf->SetId("PixelArtHeight");
    hf->SetValueWithoutNotify(static_cast<int32_t>(m_Canvas.Height()));
    m_HeightField = hf.get();
    topRow->AddChild(std::move(hf));

    auto newBtn = MakeButton("PixelArtNewButton", "New");
    newBtn->RegisterEventHandler(kEventButtonClick, [this](UIEvent&)
    {
        const uint32 nw = static_cast<uint32>(std::clamp(m_WidthField ? m_WidthField->GetValue() : 16, 1, 256));
        const uint32 nh = static_cast<uint32>(std::clamp(m_HeightField ? m_HeightField->GetValue() : 16, 1, 256));
        m_Canvas.Reset(nw, nh);
        RefreshView();
        SetStatus("Created " + std::to_string(nw) + "x" + std::to_string(nh) + " canvas.");
    });
    topRow->AddChild(std::move(newBtn));

    auto undoBtn = MakeButton("PixelArtUndo", "Undo");
    undoBtn->RegisterEventHandler(kEventButtonClick, [this](UIEvent&) { m_Canvas.Undo(); RefreshView(); });
    topRow->AddChild(std::move(undoBtn));

    auto redoBtn = MakeButton("PixelArtRedo", "Redo");
    redoBtn->RegisterEventHandler(kEventButtonClick, [this](UIEvent&) { m_Canvas.Redo(); RefreshView(); });
    topRow->AddChild(std::move(redoBtn));

    auto sym = std::make_unique<Dropdown>();
    sym->SetId("PixelArtSymmetry");
    sym->SetOptions({{"none", "No Mirror"}, {"h", "Mirror X"}, {"v", "Mirror Y"}, {"both", "Mirror XY"}}, 0);
    sym->RegisterEventHandler(kEventValueChanged, [this](UIEvent& e)
    {
        if (m_SyncingUi) return;
        if (e.Text == "h") SetSymmetry(Sprite2D::PixelSymmetry::Horizontal);
        else if (e.Text == "v") SetSymmetry(Sprite2D::PixelSymmetry::Vertical);
        else if (e.Text == "both") SetSymmetry(Sprite2D::PixelSymmetry::Both);
        else SetSymmetry(Sprite2D::PixelSymmetry::None);
    });
    m_SymmetryDropdown = sym.get();
    topRow->AddChild(std::move(sym));

    auto onion = std::make_unique<Checkbox>();
    onion->SetId("PixelArtOnionSkin");
    onion->SetText("Onion");
    onion->RegisterEventHandler(kEventValueChanged, [this](UIEvent& e)
    {
        if (!m_SyncingUi) SetOnionSkinEnabled(e.Value > 0.5f);
    });
    m_OnionCheckbox = onion.get();
    topRow->AddChild(std::move(onion));

    auto grid = std::make_unique<Checkbox>();
    grid->SetId("PixelArtGrid");
    grid->SetText("Grid");
    grid->SetChecked(true);
    grid->RegisterEventHandler(kEventValueChanged, [this](UIEvent& e)
    {
        if (!m_SyncingUi) SetShowGrid(e.Value > 0.5f);
    });
    m_GridCheckbox = grid.get();
    topRow->AddChild(std::move(grid));
    AddChild(std::move(topRow));

    auto toolRow = MakeRow("PixelArtToolRow");
    auto addTool = [&](const char* id, const char* text, Sprite2D::PixelTool tool)
    {
        auto b = MakeButton(id, text);
        b->RegisterEventHandler(kEventButtonClick, [this, tool](UIEvent&) { SetTool(tool); });
        toolRow->AddChild(std::move(b));
    };
    addTool("PixelToolPencil", "Pencil", Sprite2D::PixelTool::Pencil);
    addTool("PixelToolEraser", "Eraser", Sprite2D::PixelTool::Eraser);
    addTool("PixelToolLine", "Line", Sprite2D::PixelTool::Line);
    addTool("PixelToolRect", "Rect", Sprite2D::PixelTool::Rectangle);
    addTool("PixelToolFill", "Fill", Sprite2D::PixelTool::FloodFill);
    addTool("PixelToolPick", "Pick", Sprite2D::PixelTool::Eyedropper);

    auto addColorChan = [&](const char* id, const char* label, IntField*& outPtr, uint8 initial)
    {
        toolRow->AddChild(MakeLabel(label));
        auto f = std::make_unique<IntField>();
        f->SetId(id);
        f->SetValueWithoutNotify(static_cast<int32_t>(initial));
        f->RegisterEventHandler(kEventValueChanged, [this](UIEvent&)
        {
            if (m_SyncingUi) return;
            SetColor({
                static_cast<uint8>(std::clamp(m_ColorR ? m_ColorR->GetValue() : 255, 0, 255)),
                static_cast<uint8>(std::clamp(m_ColorG ? m_ColorG->GetValue() : 255, 0, 255)),
                static_cast<uint8>(std::clamp(m_ColorB ? m_ColorB->GetValue() : 255, 0, 255)),
                static_cast<uint8>(std::clamp(m_ColorA ? m_ColorA->GetValue() : 255, 0, 255)),
            });
        });
        outPtr = f.get();
        toolRow->AddChild(std::move(f));
    };
    addColorChan("PixelColorR", "R", m_ColorR, m_Color.R);
    addColorChan("PixelColorG", "G", m_ColorG, m_Color.G);
    addColorChan("PixelColorB", "B", m_ColorB, m_Color.B);
    addColorChan("PixelColorA", "A", m_ColorA, m_Color.A);
    AddChild(std::move(toolRow));

    auto frameRow = MakeRow("PixelArtFrameRow");
    auto addLayer = MakeButton("PixelArtAddLayer", "+Layer");
    addLayer->RegisterEventHandler(kEventButtonClick, [this](UIEvent&) { m_Canvas.AddLayer({}); RefreshView(); });
    frameRow->AddChild(std::move(addLayer));

    auto addFrame = MakeButton("PixelArtAddFrame", "+Frame");
    addFrame->RegisterEventHandler(kEventButtonClick, [this](UIEvent&) { m_Canvas.AddFrame(); RefreshView(); });
    frameRow->AddChild(std::move(addFrame));

    auto dupFrame = MakeButton("PixelArtDupFrame", "Dup Frame");
    dupFrame->RegisterEventHandler(kEventButtonClick, [this](UIEvent&) { m_Canvas.DuplicateActiveFrame(); RefreshView(); });
    frameRow->AddChild(std::move(dupFrame));

    auto playBtn = MakeButton("PixelArtPlay", "Play");
    playBtn->RegisterEventHandler(kEventButtonClick, [this](UIEvent&) { SetPlaying(!m_Playing); });
    m_PlayButton = playBtn.get();
    frameRow->AddChild(std::move(playBtn));

    auto expPng = MakeButton("PixelArtExportPng", "Export PNG");
    expPng->RegisterEventHandler(kEventButtonClick, [this](UIEvent&)
    {
        if (m_ExportPngField)
            ExportPng(m_ExportPngField->GetValue());
    });
    frameRow->AddChild(std::move(expPng));

    auto expPngPath = std::make_unique<TextField>();
    expPngPath->SetId("PixelArtExportPngPath");
    m_ExportPngField = expPngPath.get();
    frameRow->AddChild(std::move(expPngPath));

    auto expSf = MakeButton("PixelArtExportSF", "Export SpriteFrames");
    expSf->RegisterEventHandler(kEventButtonClick, [this](UIEvent&)
    {
        if (m_ExportPngField && m_ExportSpriteFramesField)
            ExportSpriteFrames(m_ExportPngField->GetValue(), m_ExportSpriteFramesField->GetValue(), "paint", GUID::Null());
    });
    frameRow->AddChild(std::move(expSf));

    auto expSfPath = std::make_unique<TextField>();
    expSfPath->SetId("PixelArtExportSFPath");
    m_ExportSpriteFramesField = expSfPath.get();
    frameRow->AddChild(std::move(expSfPath));
    AddChild(std::move(frameRow));

    auto vp = std::make_unique<PixelCanvasViewport>();
    vp->BindCanvas(&m_Canvas);
    vp->SetShowGrid(m_ShowGrid);
    vp->SetOnionSkin(m_OnionSkin);
    vp->SetOnPixelAction([this](int32 px, int32 py, int btn, bool isDown, bool isUp)
    {
        HandleViewportAction(px, py, btn, isDown, isUp);
    });
    m_Viewport = vp.get();
    AddChild(std::move(vp));

    auto status = std::make_unique<Label>();
    status->SetId("PixelArtStatus");
    status->SetText("Ready.");
    m_StatusLabel = status.get();
    AddChild(std::move(status));
}

void PixelArtEditorPanel::SetTool(Sprite2D::PixelTool tool) { m_Tool = tool; }

void PixelArtEditorPanel::SetColor(const Sprite2D::PixelColor& color)
{
    m_Color = color;
    RefreshColorFields();
}

void PixelArtEditorPanel::SetSymmetry(Sprite2D::PixelSymmetry symmetry)
{
    m_Canvas.SetSymmetry(symmetry);
}

void PixelArtEditorPanel::SetOnionSkinEnabled(bool enabled)
{
    m_OnionSkin = enabled;
    if (m_Viewport)
        m_Viewport->SetOnionSkin(enabled);
}

void PixelArtEditorPanel::SetShowGrid(bool show)
{
    m_ShowGrid = show;
    if (m_Viewport)
        m_Viewport->SetShowGrid(show);
}

void PixelArtEditorPanel::PaintAtPixel(int32 x, int32 y)
{
    if (m_Tool == Sprite2D::PixelTool::Eyedropper)
    {
        SetColor(m_Canvas.SamplePixel(m_Canvas.ActiveFrameIndex(), x, y));
        return;
    }
    if (m_Tool == Sprite2D::PixelTool::Eraser)
        m_Canvas.PlotPixel(x, y, {0, 0, 0, 0}, true);
    else if (m_Tool == Sprite2D::PixelTool::FloodFill)
        m_Canvas.FloodFill(x, y, m_Color, true);
    else
        m_Canvas.PlotPixel(x, y, m_Color, true);
    RefreshView();
}

void PixelArtEditorPanel::HandleViewportAction(int32 px, int32 py, int button, bool isDown, bool isUp)
{
    if (button == 1 || m_Tool == Sprite2D::PixelTool::Eyedropper)
    {
        if (isDown)
            SetColor(m_Canvas.SamplePixel(m_Canvas.ActiveFrameIndex(), px, py));
        return;
    }

    if (m_Tool == Sprite2D::PixelTool::Line || m_Tool == Sprite2D::PixelTool::Rectangle ||
        m_Tool == Sprite2D::PixelTool::RectangleFilled)
    {
        if (isDown)
        {
            m_StartX = px;
            m_StartY = py;
            m_HasStartPixel = true;
        }
        else if (isUp && m_HasStartPixel)
        {
            if (m_Tool == Sprite2D::PixelTool::Line)
                m_Canvas.DrawLine(m_StartX, m_StartY, px, py, m_Color, true);
            else
                m_Canvas.DrawRect(m_StartX, m_StartY, px, py, m_Color,
                                  m_Tool == Sprite2D::PixelTool::RectangleFilled, true);
            m_HasStartPixel = false;
            RefreshView();
        }
        return;
    }

    if (m_Tool == Sprite2D::PixelTool::FloodFill)
    {
        if (isDown)
        {
            m_Canvas.FloodFill(px, py, m_Color, true);
            RefreshView();
        }
        return;
    }

    const Sprite2D::PixelColor drawColor = (m_Tool == Sprite2D::PixelTool::Eraser)
                                               ? Sprite2D::PixelColor{0, 0, 0, 0}
                                               : m_Color;
    if (isDown)
        m_Canvas.BeginStroke();
    m_Canvas.PlotPixel(px, py, drawColor, false);
    if (isUp)
        m_Canvas.EndStroke();
    RefreshView();
}

bool PixelArtEditorPanel::ExportPng(const std::filesystem::path& pngPath) const
{
    return m_Canvas.ExportFramePng(m_Canvas.ActiveFrameIndex(), pngPath);
}

bool PixelArtEditorPanel::ExportSpriteFrames(const std::filesystem::path& atlasPngPath,
                                             const std::filesystem::path& spriteFramesPath,
                                             const std::string& animName,
                                             const GUID& sheetGuid) const
{
    return m_Canvas.ExportToSpriteFrames(atlasPngPath, spriteFramesPath, animName, sheetGuid);
}

void PixelArtEditorPanel::SetPlaying(bool playing)
{
    m_Playing = playing;
    m_HasTickTime = false;
    m_PlaybackClock = 0.0f;
    if (m_PlayButton)
        m_PlayButton->SetText(playing ? "Pause" : "Play");
}

void PixelArtEditorPanel::Update(float32 deltaTime)
{
    if (!m_Playing || m_Canvas.FrameCount() <= 1 || !std::isfinite(deltaTime) || deltaTime <= 0.0f)
        return;
    const auto* frame = m_Canvas.ActiveFrame();
    const float32 duration = frame ? std::max(0.01f, frame->DurationSeconds) : 0.1f;
    m_PlaybackClock += deltaTime;
    if (m_PlaybackClock >= duration)
    {
        m_PlaybackClock -= duration;
        m_Canvas.SetActiveFrame((m_Canvas.ActiveFrameIndex() + 1) % m_Canvas.FrameCount());
        RefreshView();
    }
}

void PixelArtEditorPanel::Tick()
{
    const auto now = std::chrono::steady_clock::now();
    if (!m_HasTickTime)
    {
        m_LastTickTime = now;
        m_HasTickTime = true;
        return;
    }
    const float32 dt = std::clamp(std::chrono::duration<float32>(now - m_LastTickTime).count(), 0.0f, 0.1f);
    m_LastTickTime = now;
    Update(dt);
}

void PixelArtEditorPanel::RefreshView()
{
    if (m_Viewport)
        m_Viewport->MarkDirty(VisualDirty);
}

void PixelArtEditorPanel::RefreshColorFields()
{
    m_SyncingUi = true;
    if (m_ColorR) m_ColorR->SetValueWithoutNotify(static_cast<int32_t>(m_Color.R));
    if (m_ColorG) m_ColorG->SetValueWithoutNotify(static_cast<int32_t>(m_Color.G));
    if (m_ColorB) m_ColorB->SetValueWithoutNotify(static_cast<int32_t>(m_Color.B));
    if (m_ColorA) m_ColorA->SetValueWithoutNotify(static_cast<int32_t>(m_Color.A));
    m_SyncingUi = false;
}

void PixelArtEditorPanel::SetStatus(const std::string& message)
{
    m_LastStatus = message;
    if (m_StatusLabel)
        m_StatusLabel->SetText(message);
}

} // namespace GameEngine
