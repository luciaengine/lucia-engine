#include "Panels/SpriteFramesEditorPanel.h"

#include "AssetCore/AssetTypes.h"
#include "Assets/AssetManager.h"
#include "Assets/AssetRegistry.h"
#include "EditorContext.h"
#include "Image/Decode.h"
#include "Image/Encode.h"
#include "Logger/Logger.h"
#include "Mathematics/Interpolation.h"
#include "Sprite2D/SpritePlayback.h"
#include "Types/StringId.h"
#include "Types/StringUtils.h"
#include "UI/ControlLayoutLoader.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/Checkbox.h"
#include "UI/Controls/Dropdown.h"
#include "UI/Controls/FloatField.h"
#include "UI/Controls/IntField.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/TextField.h"
#include "UI/Registration/ElementRegistration.h"
#include "UI/UIEvents.h"
#include "UI/UIManager.h"
#include "UI/UIPrimitive.h"
#include "UI/UITextureRegistry.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <system_error>
#include <utility>

namespace GameEngine
{

namespace
{

constexpr float kCanvasPaddingPx = 8.0f;
constexpr float kPivotArmPx = 6.0f;
constexpr float kPivotThicknessPx = 1.5f;
constexpr float kFrameBorderPx = 1.0f;
constexpr float kSelectedBorderPx = 2.0f;

const uint32_t kCanvasBackground = UI::PackColor(0.08f, 0.08f, 0.10f, 1.0f);
const uint32_t kSheetBackdrop = UI::PackColor(0.14f, 0.15f, 0.17f, 1.0f);
const uint32_t kSheetOutline = UI::PackColor(0.32f, 0.35f, 0.40f, 1.0f);
const uint32_t kFrameOutline = UI::PackColor(0.35f, 0.65f, 1.0f, 0.80f);
const uint32_t kSelectedOutline = UI::PackColor(1.0f, 0.80f, 0.25f, 1.0f);
const uint32_t kPivotColor = UI::PackColor(1.0f, 0.25f, 0.35f, 1.0f);
const uint32_t kCheckerLight = UI::PackColor(0.20f, 0.21f, 0.24f, 1.0f);
const uint32_t kCheckerDark = UI::PackColor(0.15f, 0.16f, 0.18f, 1.0f);

[[maybe_unused]] const auto s_AtlasCanvas = UIRegistration::Register<SpriteFramesAtlasCanvas>("SpriteFramesAtlasCanvas");

bool ReadBinaryFile(const std::filesystem::path& path, std::vector<uint8_t>& outBytes)
{
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file.is_open())
        return false;
    const auto endPos = file.tellg();
    if (endPos < 0)
        return false;
    outBytes.resize(static_cast<size_t>(endPos));
    file.seekg(0, std::ios::beg);
    if (!outBytes.empty() && !file.read(reinterpret_cast<char*>(outBytes.data()), static_cast<std::streamsize>(outBytes.size())))
        return false;
    return true;
}

bool DecodePngFile(const std::filesystem::path& path, Image::Image8& outImage)
{
    std::vector<uint8_t> bytes;
    if (!ReadBinaryFile(path, bytes))
        return false;
    outImage = Image::Decode8(bytes, path.generic_string(), Image::DecodeChannels::Rgba);
    return outImage.Valid && outImage.Width > 0 && outImage.Height > 0 && outImage.Channels == 4;
}

bool HasPngExtension(const std::filesystem::path& path)
{
    return EqualsIgnoreCase(path.extension().string(), ".png");
}

float32 ClampUnit(float32 v)
{
    if (!std::isfinite(v))
        return 0.5f;
    return Math::Clamp01(v);
}

void ApplyAnimationDurationFps(Sprite2D::SpriteFrameAnimation& anim, float32 fps)
{
    const float32 safeFps = (std::isfinite(fps) && fps > 0.01f) ? fps : 10.0f;
    const float32 duration = 1.0f / safeFps;
    for (auto& frame : anim.Frames)
        frame.DurationSeconds = duration;
}

} // namespace

// ---------------------------------------------------------------------------
// SpriteFramesAtlasCanvas
// ---------------------------------------------------------------------------

SpriteFramesAtlasCanvas::SpriteFramesAtlasCanvas()
{
    SetId("SpriteFramesAtlasCanvas");
    RegisterEventHandler(kEventMouseDown, [this](UIEvent& e) { HandlePointerDown(e); });
    RegisterEventHandler(kEventMouseMove, [this](UIEvent& e) { HandlePointerMove(e); });
    RegisterEventHandler(kEventMouseUp, [this](UIEvent& e) { HandlePointerUp(e); });
}

void SpriteFramesAtlasCanvas::SetSheetTexture(const GUID& textureGuid, uint32_t widthPx, uint32_t heightPx)
{
    if (m_TextureGuid == textureGuid && m_SheetWidthPx == widthPx && m_SheetHeightPx == heightPx)
        return;
    m_TextureGuid = textureGuid;
    m_SheetWidthPx = widthPx;
    m_SheetHeightPx = heightPx;
    MarkDirty(VisualDirty);
}

void SpriteFramesAtlasCanvas::SetAnimationFrames(const std::vector<Sprite2D::SpriteFrame>& frames, size_t selectedIndex)
{
    m_Frames = frames;
    m_SelectedIndex = m_Frames.empty() ? 0 : std::min(selectedIndex, m_Frames.size() - 1);
    MarkDirty(VisualDirty);
}

SpriteFramesAtlasCanvas::RectF SpriteFramesAtlasCanvas::ComputeSheetRect(float canvasX, float canvasY,
                                                                         float canvasW, float canvasH) const
{
    const float pad = kCanvasPaddingPx;
    const float availW = std::max(0.0f, canvasW - 2.0f * pad);
    const float availH = std::max(0.0f, canvasH - 2.0f * pad);
    if (availW <= 0.0f || availH <= 0.0f || m_SheetWidthPx == 0 || m_SheetHeightPx == 0)
        return {};
    const float scale = std::min(availW / static_cast<float>(m_SheetWidthPx),
                                 availH / static_cast<float>(m_SheetHeightPx));
    RectF rect{};
    rect.W = static_cast<float>(m_SheetWidthPx) * scale;
    rect.H = static_cast<float>(m_SheetHeightPx) * scale;
    rect.X = canvasX + pad + (availW - rect.W) * 0.5f;
    rect.Y = canvasY + pad + (availH - rect.H) * 0.5f;
    return rect;
}

SpriteFramesAtlasCanvas::RectF SpriteFramesAtlasCanvas::ComputeFrameRect(const RectF& sheetRect,
                                                                         const Sprite2D::SpriteFrame& frame) const
{
    const float u0 = std::min(frame.U0, frame.U1);
    const float u1 = std::max(frame.U0, frame.U1);
    const float v0 = std::min(frame.V0, frame.V1);
    const float v1 = std::max(frame.V0, frame.V1);
    return {
        sheetRect.X + u0 * sheetRect.W,
        sheetRect.Y + v0 * sheetRect.H,
        (u1 - u0) * sheetRect.W,
        (v1 - v0) * sheetRect.H,
    };
}

bool SpriteFramesAtlasCanvas::UpdatePivotFromPointer(float localX, float localY)
{
    if (m_SelectedIndex >= m_Frames.size() || !m_OnPivotEdited)
        return false;
    const RectF sheet = ComputeSheetRect(0.0f, 0.0f, GetLayoutWidth(), GetLayoutHeight());
    if (sheet.W <= 0.0f || sheet.H <= 0.0f)
        return false;
    const RectF frame = ComputeFrameRect(sheet, m_Frames[m_SelectedIndex]);
    if (frame.W <= 0.0f || frame.H <= 0.0f)
        return false;
    const float32 pivotX = ClampUnit((localX - frame.X) / frame.W);
    // Pivot Y is bottom-left normalized while UI coordinates are top-down.
    const float32 pivotY = ClampUnit(1.0f - (localY - frame.Y) / frame.H);
    m_OnPivotEdited(m_SelectedIndex, pivotX, pivotY);
    return true;
}

void SpriteFramesAtlasCanvas::HandlePointerDown(UIEvent& e)
{
    if (m_Frames.empty())
        return;
    const RectF sheet = ComputeSheetRect(0.0f, 0.0f, GetLayoutWidth(), GetLayoutHeight());
    if (sheet.W <= 0.0f || sheet.H <= 0.0f)
        return;

    if (e.Button == 1)
    {
        if (UpdatePivotFromPointer(e.X, e.Y))
        {
            m_DraggingPivot = true;
            e.Capture(this);
            e.Stop();
        }
        return;
    }

    if (e.Button == 0)
    {
        for (size_t i = 0; i < m_Frames.size(); ++i)
        {
            const RectF r = ComputeFrameRect(sheet, m_Frames[i]);
            if (e.X >= r.X && e.X <= r.X + r.W && e.Y >= r.Y && e.Y <= r.Y + r.H)
            {
                m_SelectedIndex = i;
                if (m_OnFrameSelected)
                    m_OnFrameSelected(i);
                MarkDirty(VisualDirty);
                e.Stop();
                return;
            }
        }
    }
}

void SpriteFramesAtlasCanvas::HandlePointerMove(UIEvent& e)
{
    if (!m_DraggingPivot)
        return;
    UpdatePivotFromPointer(e.X, e.Y);
    e.Stop();
}

void SpriteFramesAtlasCanvas::HandlePointerUp(UIEvent& e)
{
    if (!m_DraggingPivot)
        return;
    m_DraggingPivot = false;
    e.Stop();
}

void SpriteFramesAtlasCanvas::OnGeneratePrimitives(UI::PrimitiveEmitContext& ctx, const ResolvedStyle&,
                                                   float x, float y, float w, float h)
{
    if (w <= 1.0f || h <= 1.0f)
        return;

    const float cs = ctx.ContentScale;
    ctx.Emit(UI::MakeRect(x, y, w, h, kCanvasBackground));

    uint32_t texW = m_SheetWidthPx;
    uint32_t texH = m_SheetHeightPx;
    Rendering::TextureHandle handle{};
    if (!ctx.OffThread && ctx.Manager && ctx.Textures && !m_TextureGuid.IsNull())
        handle = ctx.Manager->BackgroundImages().TryGetHandle(m_TextureGuid, &texW, &texH);

    if (texW == 0 || texH == 0)
    {
        if (ctx.OffThread && ctx.EscalateFlag)
            *ctx.EscalateFlag = true;
        return;
    }

    const float pad = kCanvasPaddingPx * cs;
    const float availW = std::max(0.0f, w - 2.0f * pad);
    const float availH = std::max(0.0f, h - 2.0f * pad);
    const float scale = std::min(availW / static_cast<float>(texW), availH / static_cast<float>(texH));
    const RectF sheet{
        x + pad + (availW - static_cast<float>(texW) * scale) * 0.5f,
        y + pad + (availH - static_cast<float>(texH) * scale) * 0.5f,
        static_cast<float>(texW) * scale,
        static_cast<float>(texH) * scale,
    };

    UI::UIPrimitive backdrop = UI::MakeRect(sheet.X, sheet.Y, sheet.W, sheet.H, kSheetBackdrop);
    UI::AddBorder(backdrop, 1.0f * cs, kSheetOutline);
    ctx.Emit(backdrop);

    if (handle.IsValid() && ctx.Textures && ctx.Manager)
    {
        const uint32_t slot = ctx.Textures->Register(handle, ctx.Manager->GetNearestClampSampler());
        if (slot != 0)
            ctx.Emit(UI::MakeTexturedQuad(sheet.X, sheet.Y, sheet.W, sheet.H, slot));
    }
    else
    {
        const float cell = std::max(8.0f * cs, 16.0f * cs);
        const int cols = static_cast<int>(std::ceil(sheet.W / cell));
        const int rows = static_cast<int>(std::ceil(sheet.H / cell));
        for (int r = 0; r < rows; ++r)
        {
            for (int c = 0; c < cols; ++c)
            {
                const float cx = sheet.X + static_cast<float>(c) * cell;
                const float cy = sheet.Y + static_cast<float>(r) * cell;
                const float cw = std::min(cell, sheet.X + sheet.W - cx);
                const float ch = std::min(cell, sheet.Y + sheet.H - cy);
                ctx.Emit(UI::MakeRect(cx, cy, cw, ch, ((r + c) % 2 == 0) ? kCheckerLight : kCheckerDark));
            }
        }
    }

    for (size_t i = 0; i < m_Frames.size(); ++i)
    {
        const RectF fr = ComputeFrameRect(sheet, m_Frames[i]);
        UI::UIPrimitive box = UI::MakeRect(fr.X, fr.Y, fr.W, fr.H, 0u);
        const bool selected = (i == m_SelectedIndex);
        UI::AddBorder(box, (selected ? kSelectedBorderPx : kFrameBorderPx) * cs,
                      selected ? kSelectedOutline : kFrameOutline);
        ctx.Emit(box);

        if (selected)
        {
            const float px = fr.X + m_Frames[i].PivotX * fr.W;
            const float py = fr.Y + (1.0f - m_Frames[i].PivotY) * fr.H;
            const float arm = kPivotArmPx * cs;
            const float thick = kPivotThicknessPx * cs;
            ctx.Emit(UI::MakeRect(px - arm, py - thick * 0.5f, arm * 2.0f, thick, kPivotColor));
            ctx.Emit(UI::MakeRect(px - thick * 0.5f, py - arm, thick, arm * 2.0f, kPivotColor));
        }
    }
}

// ---------------------------------------------------------------------------
// SpriteFramesEditorPanel
// ---------------------------------------------------------------------------

SpriteFramesEditorPanel::SpriteFramesEditorPanel()
    : DockPanel("Sprite Frames"), m_Frames(GUID::Null(), {})
{
    SetId("SpriteFramesEditor");
    AddClass("sprite-frames-panel");
    BuildLayout();
}

void SpriteFramesEditorPanel::BuildLayout()
{
    auto layout = Editor::ControlLayoutLoader::Load("UI/panels/SpriteFramesEditor/SpriteFramesEditorPanel.uxml", {});
    if (!layout)
        return;
    AdoptChildrenFrom(*layout);

    auto bind = [this]<typename T>(T*& control, const char* id)
    {
        control = dynamic_cast<T*>(FindById(HashStringId(id)));
        if (!control)
            Logger::Log::Error("Sprite Frames needs a control with the correct type and id '{}' in its layout.", id);
        return control != nullptr;
    };
    if (!bind(m_AnimationDropdown, "SpriteFramesAnimDropdown") ||
        !bind(m_PlayButton, "SpriteFramesPlayButton") ||
        !bind(m_FpsField, "SpriteFramesFpsField") ||
        !bind(m_LoopCheckbox, "SpriteFramesLoopCheckbox") ||
        !bind(m_SheetPathField, "SpriteFramesSheetPathField") ||
        !bind(m_SliceModeDropdown, "SpriteFramesSliceMode") ||
        !bind(m_CellWidthField, "SpriteFramesCellW") ||
        !bind(m_CellHeightField, "SpriteFramesCellH") ||
        !bind(m_MarginField, "SpriteFramesMargin") ||
        !bind(m_SpacingField, "SpriteFramesSpacing") ||
        !bind(m_AlphaThresholdField, "SpriteFramesAlphaThresh") ||
        !bind(m_MergeDistanceField, "SpriteFramesMergeDist") ||
        !bind(m_TrimOnSliceCheckbox, "SpriteFramesTrimOnSlice") ||
        !bind(m_PivotXField, "SpriteFramesPivotX") ||
        !bind(m_PivotYField, "SpriteFramesPivotY") ||
        !bind(m_PackInputDirField, "SpriteFramesPackInputDir") ||
        !bind(m_PackOutputPngField, "SpriteFramesPackOutputPng") ||
        !bind(m_PackPaddingField, "SpriteFramesPackPadding") ||
        !bind(m_PackExtrudeField, "SpriteFramesPackExtrude") ||
        !bind(m_PackTrimCheckbox, "SpriteFramesPackTrim") ||
        !bind(m_PackPow2Checkbox, "SpriteFramesPackPow2") ||
        !bind(m_Canvas, "SpriteFramesAtlasCanvas") ||
        !bind(m_FrameStripRow, "SpriteFramesFrameStripContent") ||
        !bind(m_StatusLabel, "SpriteFramesStatusLabel"))
        return;

    m_FpsField->SetValueWithoutNotify(m_Fps);
    m_SliceModeDropdown->SetOptions({{"grid", "Grid"}, {"auto", "Auto-Alpha"}}, 0);
    m_CellWidthField->SetValueWithoutNotify(16);
    m_CellHeightField->SetValueWithoutNotify(16);
    m_MarginField->SetValueWithoutNotify(0);
    m_SpacingField->SetValueWithoutNotify(0);
    m_AlphaThresholdField->SetValueWithoutNotify(1);
    m_MergeDistanceField->SetValueWithoutNotify(0);
    m_PivotXField->SetValueWithoutNotify(0.5f);
    m_PivotYField->SetValueWithoutNotify(0.5f);
    m_PackPaddingField->SetValueWithoutNotify(2);
    m_PackExtrudeField->SetValueWithoutNotify(1);

    auto onClick = [&bind](const char* id, EventHandler handler)
    {
        Button* button = nullptr;
        if (bind(button, id))
            button->SetOnClick(std::move(handler));
    };
    onClick("SpriteFramesNewAnimButton", [this](UIEvent&) { AddNewAnimation(); });
    onClick("SpriteFramesDeleteAnimButton", [this](UIEvent&) { DeleteSelectedAnimation(); });
    m_PlayButton->SetOnClick([this](UIEvent&) { SetPlaying(!m_Playing); });
    onClick("SpriteFramesSaveButton", [this](UIEvent&) { Save(); });
    onClick("SpriteFramesSliceButton", [this](UIEvent&) { SliceFromUi(); });
    onClick("SpriteFramesPackButton", [this](UIEvent&) { PackFromUi(); });
    onClick("SpriteFramesPivotCenter", [this](UIEvent&) { ApplyPivotToSelectedFrame(0.5f, 0.5f); });
    onClick("SpriteFramesPivotBottom", [this](UIEvent&) { ApplyPivotToSelectedFrame(0.5f, 0.0f); });
    onClick("SpriteFramesPivotTopLeft", [this](UIEvent&) { ApplyPivotToSelectedFrame(0.0f, 1.0f); });
    onClick("SpriteFramesPivotApplyAll", [this](UIEvent&)
    {
        ApplyPivotToSelectedAnimation(m_PivotXField->GetValue(), m_PivotYField->GetValue());
    });

    m_AnimationDropdown->RegisterEventHandler(kEventValueChanged, [this](UIEvent& event)
    {
        if (!m_SyncingUi)
            SelectAnimation(std::string(event.Text));
    });
    m_FpsField->RegisterEventHandler(kEventValueChanged, [this](UIEvent& event)
    {
        if (m_SyncingUi)
            return;
        m_Fps = std::max(0.1f, event.Value);
        if (auto* animation = m_Frames.FindAnimation(m_SelectedAnimation))
            ApplyAnimationDurationFps(*animation, m_Fps);
    });
    m_LoopCheckbox->RegisterEventHandler(kEventValueChanged, [this](UIEvent& event)
    {
        if (m_SyncingUi)
            return;
        if (auto* animation = m_Frames.FindAnimation(m_SelectedAnimation))
            animation->Loop = event.Value > 0.5f;
    });
    m_PivotXField->RegisterEventHandler(kEventValueChanged, [this](UIEvent& event)
    {
        if (!m_SyncingUi)
            ApplyPivotToSelectedFrame(event.Value, m_PivotYField->GetValue());
    });
    m_PivotYField->RegisterEventHandler(kEventValueChanged, [this](UIEvent& event)
    {
        if (!m_SyncingUi)
            ApplyPivotToSelectedFrame(m_PivotXField->GetValue(), event.Value);
    });
    m_Canvas->SetOnFrameSelected([this](size_t index) { SelectFrame(index); });
    m_Canvas->SetOnPivotEdited([this](size_t index, float32 pivotX, float32 pivotY)
    {
        m_SelectedFrameIndex = index;
        ApplyPivotToSelectedFrame(pivotX, pivotY);
    });
}

void SpriteFramesEditorPanel::SetContext(const EditorContext* context)
{
    m_Context = context;
}

std::filesystem::path SpriteFramesEditorPanel::ResolveAssetPath(const GUID& guid) const
{
    if (!m_Context || !m_Context->Assets || guid.IsNull())
        return {};
    AssetMetadata meta{};
    if (!m_Context->Assets->GetRegistry().TryGetAssetMetadata(guid, meta))
        return {};
    return meta.Path;
}

GUID SpriteFramesEditorPanel::ResolveAssetGuid(const std::filesystem::path& path) const
{
    if (!m_Context || !m_Context->Assets || path.empty())
        return GUID::Null();
    return m_Context->Assets->GetRegistry().GetAssetGUID(path);
}

bool SpriteFramesEditorPanel::LoadSheetDimensions(const std::filesystem::path& sheetPath,
                                                  uint32_t& outW, uint32_t& outH) const
{
    Image::Image8 image;
    if (!DecodePngFile(sheetPath, image))
        return false;
    outW = image.Width;
    outH = image.Height;
    return true;
}

bool SpriteFramesEditorPanel::OpenSpriteFrames(const GUID& assetGuid)
{
    const std::filesystem::path path = ResolveAssetPath(assetGuid);
    if (path.empty())
    {
        SetStatus("Could not resolve .spriteframes asset path.", true);
        return false;
    }
    return OpenSpriteFramesPath(path);
}

bool SpriteFramesEditorPanel::OpenSpriteFramesPath(const std::filesystem::path& path)
{
    std::vector<uint8_t> bytes;
    if (!ReadBinaryFile(path, bytes))
    {
        SetStatus("Failed to read " + path.filename().string(), true);
        return false;
    }

    const GUID assetGuid = ResolveAssetGuid(path);
    Sprite2D::SpriteFrames loaded(assetGuid, path);
    if (!loaded.LoadFromData(bytes))
    {
        SetStatus("Invalid .spriteframes file: " + path.filename().string(), true);
        return false;
    }

    m_Frames.SetAnimationsForTest(std::move(loaded.Animations()));
    m_CurrentPath = path;
    m_SelectedFrameIndex = 0;
    m_PlaybackTimeSeconds = 0.0f;
    m_Playing = false;
    m_SelectedAnimation = m_Frames.Animations().empty() ? std::string{} : m_Frames.Animations().front().Name;

    if (const auto* anim = m_Frames.FindAnimation(m_SelectedAnimation); anim && !anim->Frames.empty())
    {
        m_CurrentSheetGuid = anim->Frames.front().TextureGuid;
        m_CurrentSheetPath = ResolveAssetPath(m_CurrentSheetGuid);
        if (!m_CurrentSheetPath.empty())
            LoadSheetDimensions(m_CurrentSheetPath, m_SheetWidthPx, m_SheetHeightPx);
        m_Fps = (anim->Frames.front().DurationSeconds > 0.001f) ? (1.0f / anim->Frames.front().DurationSeconds) : 10.0f;
    }

    RefreshAnimationDropdown();
    RefreshFrameStrip();
    RefreshCanvas();
    RefreshPivotFields();
    SetStatus("Loaded " + path.filename().string());
    return true;
}

bool SpriteFramesEditorPanel::Save()
{
    if (m_CurrentPath.empty())
    {
        SetStatus("No .spriteframes path assigned.", true);
        return false;
    }
    return SaveToPath(m_CurrentPath);
}

bool SpriteFramesEditorPanel::SaveToPath(const std::filesystem::path& path)
{
    if (path.empty())
    {
        SetStatus("Output path is empty.", true);
        return false;
    }
    std::error_code ec;
    if (path.has_parent_path())
        std::filesystem::create_directories(path.parent_path(), ec);
    if (!m_Frames.SaveToFile(path))
    {
        SetStatus("Failed to save " + path.filename().string(), true);
        return false;
    }
    m_CurrentPath = path;
    SetStatus("Saved " + path.filename().string());
    return true;
}

bool SpriteFramesEditorPanel::SliceCurrentSheetGrid(const std::filesystem::path& sheetPath, const GUID& sheetGuid,
                                                    const Sprite2D::GridSliceOptions& options,
                                                    const std::string& animName, float32 fps, bool loop)
{
    Image::Image8 rgba;
    if (!DecodePngFile(sheetPath, rgba))
    {
        SetStatus("Failed to decode sheet PNG: " + sheetPath.filename().string(), true);
        return false;
    }
    const auto rects = Sprite2D::SliceSpriteSheetGrid(rgba, options);
    if (rects.empty())
    {
        SetStatus("Grid slice produced zero frames.", true);
        return false;
    }
    const float32 duration = 1.0f / ((std::isfinite(fps) && fps > 0.01f) ? fps : 10.0f);
    Sprite2D::SpriteFrameAnimation anim = Sprite2D::BuildSpriteFrameAnimation(
        animName.empty() ? std::string("default") : animName, loop, sheetGuid, rects, duration);
    m_Frames.AddOrReplaceAnimation(std::move(anim));
    m_CurrentSheetPath = sheetPath;
    m_CurrentSheetGuid = sheetGuid;
    m_SheetWidthPx = rgba.Width;
    m_SheetHeightPx = rgba.Height;
    m_SelectedAnimation = animName.empty() ? std::string("default") : animName;
    m_SelectedFrameIndex = 0;
    m_Fps = (std::isfinite(fps) && fps > 0.01f) ? fps : 10.0f;

    RefreshAnimationDropdown();
    RefreshFrameStrip();
    RefreshCanvas();
    RefreshPivotFields();
    SetStatus("Grid-sliced " + std::to_string(rects.size()) + " frames.");
    return true;
}

bool SpriteFramesEditorPanel::SliceCurrentSheetAutoAlpha(const std::filesystem::path& sheetPath, const GUID& sheetGuid,
                                                         const Sprite2D::AutoSliceOptions& options,
                                                         const std::string& animName, float32 fps, bool loop)
{
    Image::Image8 rgba;
    if (!DecodePngFile(sheetPath, rgba))
    {
        SetStatus("Failed to decode sheet PNG: " + sheetPath.filename().string(), true);
        return false;
    }
    const auto rects = Sprite2D::SliceSpriteSheetAuto(rgba, options);
    if (rects.empty())
    {
        SetStatus("Auto-alpha slice produced zero frames.", true);
        return false;
    }
    const float32 duration = 1.0f / ((std::isfinite(fps) && fps > 0.01f) ? fps : 10.0f);
    Sprite2D::SpriteFrameAnimation anim = Sprite2D::BuildSpriteFrameAnimation(
        animName.empty() ? std::string("default") : animName, loop, sheetGuid, rects, duration);
    m_Frames.AddOrReplaceAnimation(std::move(anim));
    m_CurrentSheetPath = sheetPath;
    m_CurrentSheetGuid = sheetGuid;
    m_SheetWidthPx = rgba.Width;
    m_SheetHeightPx = rgba.Height;
    m_SelectedAnimation = animName.empty() ? std::string("default") : animName;
    m_SelectedFrameIndex = 0;
    m_Fps = (std::isfinite(fps) && fps > 0.01f) ? fps : 10.0f;

    RefreshAnimationDropdown();
    RefreshFrameStrip();
    RefreshCanvas();
    RefreshPivotFields();
    SetStatus("Auto-sliced " + std::to_string(rects.size()) + " frames.");
    return true;
}

bool SpriteFramesEditorPanel::ApplyPivotToSelectedFrame(float32 pivotX, float32 pivotY)
{
    const float32 cx = ClampUnit(pivotX);
    const float32 cy = ClampUnit(pivotY);
    if (!m_Frames.SetFramePivot(m_SelectedAnimation, m_SelectedFrameIndex, cx, cy))
        return false;
    RefreshPivotFields();
    RefreshCanvas();
    return true;
}

bool SpriteFramesEditorPanel::ApplyPivotToSelectedAnimation(float32 pivotX, float32 pivotY)
{
    auto* anim = m_Frames.FindAnimation(m_SelectedAnimation);
    if (!anim || anim->Frames.empty())
        return false;
    const float32 cx = ClampUnit(pivotX);
    const float32 cy = ClampUnit(pivotY);
    for (size_t i = 0; i < anim->Frames.size(); ++i)
        m_Frames.SetFramePivot(m_SelectedAnimation, i, cx, cy);
    RefreshPivotFields();
    RefreshCanvas();
    return true;
}

bool SpriteFramesEditorPanel::PackFolderIntoAnimation(const std::filesystem::path& inputDir,
                                                      const std::filesystem::path& outAtlasPng,
                                                      const GUID& outSheetGuid,
                                                      const std::string& animName,
                                                      const Sprite2D::AtlasPackOptions& options,
                                                      float32 fps,
                                                      bool loop)
{
    std::error_code ec;
    if (!std::filesystem::is_directory(inputDir, ec))
    {
        SetStatus("Input folder does not exist: " + inputDir.string(), true);
        return false;
    }

    std::vector<std::filesystem::path> pngFiles;
    for (const auto& entry : std::filesystem::directory_iterator(inputDir, ec))
    {
        if (entry.is_regular_file(ec) && HasPngExtension(entry.path()))
            pngFiles.push_back(entry.path());
    }
    std::sort(pngFiles.begin(), pngFiles.end());
    if (pngFiles.empty())
    {
        SetStatus("No PNG files found in " + inputDir.string(), true);
        return false;
    }

    const float32 duration = 1.0f / ((std::isfinite(fps) && fps > 0.01f) ? fps : 10.0f);
    std::vector<Sprite2D::AtlasPackInput> inputs;
    inputs.reserve(pngFiles.size());
    for (const auto& file : pngFiles)
    {
        Image::Image8 img;
        if (!DecodePngFile(file, img))
        {
            SetStatus("Failed to decode frame PNG: " + file.filename().string(), true);
            return false;
        }
        Sprite2D::AtlasPackInput input{};
        input.Name = file.stem().string();
        input.Image = std::move(img);
        input.DurationSeconds = duration;
        inputs.push_back(std::move(input));
    }

    const Sprite2D::AtlasPackResult packed = Sprite2D::PackSpriteAtlas(inputs, options);
    if (!packed.Success)
    {
        SetStatus("Atlas pack failed: " + packed.Error, true);
        return false;
    }

    if (outAtlasPng.has_parent_path())
        std::filesystem::create_directories(outAtlasPng.parent_path(), ec);
    if (!Image::WritePngFile(outAtlasPng, packed.AtlasImage.Pixels, packed.AtlasImage.Width, packed.AtlasImage.Height))
    {
        SetStatus("Failed to write atlas PNG: " + outAtlasPng.string(), true);
        return false;
    }

    const std::string resolvedAnim = animName.empty() ? std::string("packed") : animName;
    Sprite2D::SpriteFrameAnimation anim =
        Sprite2D::BuildAnimationFromPackedAtlas(resolvedAnim, loop, outSheetGuid, packed.Entries);
    m_Frames.AddOrReplaceAnimation(std::move(anim));
    m_CurrentSheetPath = outAtlasPng;
    m_CurrentSheetGuid = outSheetGuid;
    m_SheetWidthPx = packed.AtlasImage.Width;
    m_SheetHeightPx = packed.AtlasImage.Height;
    m_SelectedAnimation = resolvedAnim;
    m_SelectedFrameIndex = 0;
    m_Fps = (std::isfinite(fps) && fps > 0.01f) ? fps : 10.0f;

    RefreshAnimationDropdown();
    RefreshFrameStrip();
    RefreshCanvas();
    RefreshPivotFields();
    SetStatus("Packed " + std::to_string(packed.Entries.size()) + " sprites (" +
              std::to_string(packed.AtlasImage.Width) + "x" + std::to_string(packed.AtlasImage.Height) + ").");
    return true;
}

void SpriteFramesEditorPanel::Update(float32 deltaTime)
{
    if (!m_Playing || !std::isfinite(deltaTime) || deltaTime <= 0.0f)
        return;
    const auto* anim = m_Frames.FindAnimation(m_SelectedAnimation);
    if (!anim || anim->Frames.empty())
        return;

    const Sprite2D::SpritePlaybackStep step =
        Sprite2D::AdvanceSpritePlayback(*anim, m_PlaybackTimeSeconds, deltaTime, 1.0f);
    m_PlaybackTimeSeconds = step.TimeSeconds;
    if (step.FrameIndex != Sprite2D::kInvalidSpriteFrameIndex && step.FrameIndex != m_SelectedFrameIndex)
    {
        m_SelectedFrameIndex = step.FrameIndex;
        RefreshCanvas();
        RefreshPivotFields();
    }
    if ((step.Events & static_cast<uint32>(Sprite2D::SpritePlaybackEvent::Finished)) != 0u)
        SetPlaying(false);
}

void SpriteFramesEditorPanel::Tick()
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

bool SpriteFramesEditorPanel::SelectAnimation(const std::string& name)
{
    const auto* anim = m_Frames.FindAnimation(name);
    if (!anim)
        return false;
    m_SelectedAnimation = anim->Name;
    m_SelectedFrameIndex = 0;
    m_PlaybackTimeSeconds = 0.0f;
    m_SyncingUi = true;
    if (m_LoopCheckbox)
        m_LoopCheckbox->SetChecked(anim->Loop);
    if (m_FpsField && !anim->Frames.empty() && anim->Frames.front().DurationSeconds > 0.001f)
    {
        m_Fps = 1.0f / anim->Frames.front().DurationSeconds;
        m_FpsField->SetValueWithoutNotify(m_Fps);
    }
    m_SyncingUi = false;
    RefreshFrameStrip();
    RefreshCanvas();
    RefreshPivotFields();
    return true;
}

bool SpriteFramesEditorPanel::SelectFrame(size_t index)
{
    const auto* anim = m_Frames.FindAnimation(m_SelectedAnimation);
    if (!anim || index >= anim->Frames.size())
        return false;
    m_SelectedFrameIndex = index;
    RefreshCanvas();
    RefreshPivotFields();
    return true;
}

void SpriteFramesEditorPanel::SetPlaying(bool playing)
{
    m_Playing = playing;
    if (m_PlayButton)
        m_PlayButton->SetText(playing ? "Pause" : "Play");
    if (playing)
    {
        m_HasTickTime = false;
        m_PlaybackTimeSeconds = 0.0f;
    }
}

void SpriteFramesEditorPanel::RefreshAnimationDropdown()
{
    if (!m_AnimationDropdown)
        return;
    std::vector<Dropdown::Option> options;
    int selected = 0;
    const auto& anims = m_Frames.Animations();
    options.reserve(anims.size());
    for (size_t i = 0; i < anims.size(); ++i)
    {
        options.push_back({anims[i].Name, anims[i].Name});
        if (anims[i].Name == m_SelectedAnimation)
            selected = static_cast<int>(i);
    }
    m_SyncingUi = true;
    m_AnimationDropdown->SetOptions(options, selected);
    m_SyncingUi = false;
}

void SpriteFramesEditorPanel::RefreshFrameStrip()
{
    if (!m_FrameStripRow)
        return;
    m_FrameStripRow->RemoveAllChildren();
    const auto* animation = m_Frames.FindAnimation(m_SelectedAnimation);
    if (!animation)
        return;
    for (size_t index = 0; index < animation->Frames.size(); ++index)
    {
        auto* button = dynamic_cast<Button*>(
            Editor::ControlLayoutLoader::Mount(*m_FrameStripRow, "UI/panels/SpriteFramesEditor/FrameButton.uxml"));
        if (!button)
            return;
        const auto& name = animation->Frames[index].Name;
        button->SetId("SpriteFrameBtn_" + std::to_string(index));
        button->SetText(name.empty() ? std::to_string(index) : name);
        button->SetOnClick([this, index](UIEvent&) { SelectFrame(index); });
    }
}

void SpriteFramesEditorPanel::RefreshCanvas()
{
    if (!m_Canvas)
        return;
    m_Canvas->SetSheetTexture(m_CurrentSheetGuid, m_SheetWidthPx, m_SheetHeightPx);
    if (const auto* anim = m_Frames.FindAnimation(m_SelectedAnimation))
        m_Canvas->SetAnimationFrames(anim->Frames, m_SelectedFrameIndex);
    else
        m_Canvas->SetAnimationFrames({}, 0);
}

void SpriteFramesEditorPanel::RefreshPivotFields()
{
    const auto* anim = m_Frames.FindAnimation(m_SelectedAnimation);
    if (!anim || m_SelectedFrameIndex >= anim->Frames.size())
        return;
    const auto& frame = anim->Frames[m_SelectedFrameIndex];
    m_SyncingUi = true;
    if (m_PivotXField)
        m_PivotXField->SetValueWithoutNotify(frame.PivotX);
    if (m_PivotYField)
        m_PivotYField->SetValueWithoutNotify(frame.PivotY);
    m_SyncingUi = false;
}

void SpriteFramesEditorPanel::SetStatus(const std::string& message, bool isError)
{
    m_LastStatus = message;
    if (m_StatusLabel)
        m_StatusLabel->SetText(message);
    if (isError)
        Logger::Log::Warning("SpriteFramesEditorPanel: {}", message);
}

bool SpriteFramesEditorPanel::SliceFromUi()
{
    const std::filesystem::path sheetPath = m_SheetPathField ? std::filesystem::path(m_SheetPathField->GetValue())
                                                             : m_CurrentSheetPath;
    const GUID guid = ResolveAssetGuid(sheetPath).IsNull() ? m_CurrentSheetGuid : ResolveAssetGuid(sheetPath);
    const std::string animName = m_SelectedAnimation.empty() ? std::string("default") : m_SelectedAnimation;
    const bool loop = m_LoopCheckbox ? m_LoopCheckbox->IsChecked() : true;
    const bool autoMode = m_SliceModeDropdown && m_SliceModeDropdown->GetValue() == "auto";
    if (autoMode)
    {
        Sprite2D::AutoSliceOptions opts{};
        opts.AlphaThreshold = static_cast<uint8_t>(std::clamp(m_AlphaThresholdField ? m_AlphaThresholdField->GetValue() : 1, 0, 255));
        opts.MergeDistancePx = static_cast<uint32_t>(std::max(0, m_MergeDistanceField ? m_MergeDistanceField->GetValue() : 0));
        return SliceCurrentSheetAutoAlpha(sheetPath, guid, opts, animName, m_Fps, loop);
    }
    Sprite2D::GridSliceOptions opts{};
    opts.CellWidthPx = static_cast<uint32_t>(std::max(1, m_CellWidthField ? m_CellWidthField->GetValue() : 16));
    opts.CellHeightPx = static_cast<uint32_t>(std::max(1, m_CellHeightField ? m_CellHeightField->GetValue() : 16));
    opts.MarginPx = static_cast<uint32_t>(std::max(0, m_MarginField ? m_MarginField->GetValue() : 0));
    opts.SpacingPx = static_cast<uint32_t>(std::max(0, m_SpacingField ? m_SpacingField->GetValue() : 0));
    opts.AlphaThreshold = static_cast<uint8_t>(std::clamp(m_AlphaThresholdField ? m_AlphaThresholdField->GetValue() : 1, 0, 255));
    opts.TrimOpaqueBounds = m_TrimOnSliceCheckbox && m_TrimOnSliceCheckbox->IsChecked();
    return SliceCurrentSheetGrid(sheetPath, guid, opts, animName, m_Fps, loop);
}

bool SpriteFramesEditorPanel::PackFromUi()
{
    if (!m_PackInputDirField || !m_PackOutputPngField)
        return false;
    const std::filesystem::path inDir(m_PackInputDirField->GetValue());
    const std::filesystem::path outPng(m_PackOutputPngField->GetValue());
    const GUID guid = ResolveAssetGuid(outPng);
    Sprite2D::AtlasPackOptions opts{};
    opts.PaddingPx = static_cast<uint32_t>(std::max(0, m_PackPaddingField ? m_PackPaddingField->GetValue() : 2));
    opts.ExtrudePx = static_cast<uint32_t>(std::max(0, m_PackExtrudeField ? m_PackExtrudeField->GetValue() : 1));
    opts.TrimTransparent = !m_PackTrimCheckbox || m_PackTrimCheckbox->IsChecked();
    opts.PowerOfTwo = !m_PackPow2Checkbox || m_PackPow2Checkbox->IsChecked();
    const bool loop = m_LoopCheckbox ? m_LoopCheckbox->IsChecked() : true;
    const std::string animName = m_SelectedAnimation.empty() ? std::string("packed") : m_SelectedAnimation;
    return PackFolderIntoAnimation(inDir, outPng, guid, animName, opts, m_Fps, loop);
}

void SpriteFramesEditorPanel::AddNewAnimation()
{
    const std::string base = "anim_" + std::to_string(m_Frames.Animations().size() + 1);
    Sprite2D::SpriteFrameAnimation anim{};
    anim.Name = base;
    anim.Loop = true;
    m_Frames.AddOrReplaceAnimation(std::move(anim));
    m_SelectedAnimation = base;
    m_SelectedFrameIndex = 0;
    RefreshAnimationDropdown();
    RefreshFrameStrip();
    RefreshCanvas();
}

void SpriteFramesEditorPanel::DeleteSelectedAnimation()
{
    if (m_SelectedAnimation.empty())
        return;
    m_Frames.RemoveAnimation(m_SelectedAnimation);
    m_SelectedAnimation = m_Frames.Animations().empty() ? std::string{} : m_Frames.Animations().front().Name;
    m_SelectedFrameIndex = 0;
    RefreshAnimationDropdown();
    RefreshFrameStrip();
    RefreshCanvas();
}

} // namespace GameEngine
