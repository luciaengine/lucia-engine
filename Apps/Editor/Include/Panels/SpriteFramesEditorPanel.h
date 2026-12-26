#pragma once

#include "AssetCore/GUID.h"
#include "Sprite2D/SpriteAtlasPacker.h"
#include "Sprite2D/SpriteFrames.h"
#include "Sprite2D/SpriteSheetSlicer.h"
#include "Types/Types.h"
#include "UI/Controls/DockPanel.h"

#include <chrono>
#include <cstddef>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace GameEngine
{

class Button;
class Checkbox;
class Dropdown;
class FloatField;
class IntField;
class Label;
class ScrollView;
class TextField;
class UIElement;
struct EditorContext;

/**
 * @brief Interactive canvas displaying a sprite sheet texture with frame
 * rectangles, active-frame highlight, and draggable pivot crosshair.
 */
class SpriteFramesAtlasCanvas : public UIElement
{
public:
    SpriteFramesAtlasCanvas();

    void SetSheetTexture(const GUID& textureGuid, uint32_t widthPx, uint32_t heightPx);
    void SetAnimationFrames(const std::vector<Sprite2D::SpriteFrame>& frames, size_t selectedIndex);

    void SetOnFrameSelected(std::function<void(size_t frameIndex)> cb) { m_OnFrameSelected = std::move(cb); }
    void SetOnPivotEdited(std::function<void(size_t frameIndex, float32 pivotX, float32 pivotY)> cb)
    {
        m_OnPivotEdited = std::move(cb);
    }

    void OnGeneratePrimitives(UI::PrimitiveEmitContext& ctx, const ResolvedStyle& style,
                              float x, float y, float w, float h) override;

private:
    struct RectF
    {
        float X = 0.0f;
        float Y = 0.0f;
        float W = 0.0f;
        float H = 0.0f;
    };

    RectF ComputeSheetRect(float canvasX, float canvasY, float canvasW, float canvasH) const;
    RectF ComputeFrameRect(const RectF& sheetRect, const Sprite2D::SpriteFrame& frame) const;
    bool UpdatePivotFromPointer(float localX, float localY);
    void HandlePointerDown(UIEvent& e);
    void HandlePointerMove(UIEvent& e);
    void HandlePointerUp(UIEvent& e);

    GUID m_TextureGuid;
    uint32_t m_SheetWidthPx = 0;
    uint32_t m_SheetHeightPx = 0;
    std::vector<Sprite2D::SpriteFrame> m_Frames;
    size_t m_SelectedIndex = 0;
    bool m_DraggingPivot = false;

    std::function<void(size_t frameIndex)> m_OnFrameSelected;
    std::function<void(size_t frameIndex, float32 pivotX, float32 pivotY)> m_OnPivotEdited;
};

/**
 * @brief Dock panel for authoring `.spriteframes` assets: slice sprite sheets
 * (uniform grid or auto-alpha islands), edit per-frame pivots visually, preview
 * animation playback, and pack folders of PNG frames into trimmed atlases.
 */
class SpriteFramesEditorPanel : public DockPanel
{
public:
    SpriteFramesEditorPanel();
    ~SpriteFramesEditorPanel() override = default;

    std::string_view DeclaredTabIconClass() const override { return "dock-sprite-frames-editor-icon"; }

    void SetContext(const EditorContext* context);

    bool OpenSpriteFrames(const GUID& assetGuid);
    bool OpenSpriteFramesPath(const std::filesystem::path& path);

    bool Save();
    bool SaveToPath(const std::filesystem::path& path);

    bool SliceCurrentSheetGrid(const std::filesystem::path& sheetPath, const GUID& sheetGuid,
                               const Sprite2D::GridSliceOptions& options, const std::string& animName,
                               float32 fps, bool loop);
    bool SliceCurrentSheetAutoAlpha(const std::filesystem::path& sheetPath, const GUID& sheetGuid,
                                    const Sprite2D::AutoSliceOptions& options, const std::string& animName,
                                    float32 fps, bool loop);

    bool ApplyPivotToSelectedFrame(float32 pivotX, float32 pivotY);
    bool ApplyPivotToSelectedAnimation(float32 pivotX, float32 pivotY);

    bool PackFolderIntoAnimation(const std::filesystem::path& inputDir,
                                 const std::filesystem::path& outAtlasPng,
                                 const GUID& outSheetGuid,
                                 const std::string& animName,
                                 const Sprite2D::AtlasPackOptions& options,
                                 float32 fps,
                                 bool loop);

    void Update(float32 deltaTime);
    void Tick();

    Sprite2D::SpriteFrames& GetSpriteFrames() { return m_Frames; }
    const Sprite2D::SpriteFrames& GetSpriteFrames() const { return m_Frames; }
    const std::string& SelectedAnimationName() const { return m_SelectedAnimation; }
    size_t SelectedFrameIndex() const { return m_SelectedFrameIndex; }
    bool SelectAnimation(const std::string& name);
    bool SelectFrame(size_t index);
    void SetPlaying(bool playing);
    bool IsPlaying() const { return m_Playing; }
    const std::string& LastStatusMessage() const { return m_LastStatus; }
    const std::filesystem::path& CurrentPath() const { return m_CurrentPath; }

private:
    void BuildLayout();
    void RefreshAnimationDropdown();
    void RefreshFrameStrip();
    void RefreshCanvas();
    void RefreshPivotFields();
    void SetStatus(const std::string& message, bool isError = false);
    bool LoadSheetDimensions(const std::filesystem::path& sheetPath, uint32_t& outW, uint32_t& outH) const;
    std::filesystem::path ResolveAssetPath(const GUID& guid) const;
    GUID ResolveAssetGuid(const std::filesystem::path& path) const;
    bool SliceFromUi();
    bool PackFromUi();
    void AddNewAnimation();
    void DeleteSelectedAnimation();

    const EditorContext* m_Context = nullptr;
    Sprite2D::SpriteFrames m_Frames;
    std::filesystem::path m_CurrentPath;
    std::filesystem::path m_CurrentSheetPath;
    GUID m_CurrentSheetGuid;
    uint32_t m_SheetWidthPx = 0;
    uint32_t m_SheetHeightPx = 0;

    std::string m_SelectedAnimation;
    size_t m_SelectedFrameIndex = 0;
    bool m_Playing = false;
    float32 m_PlaybackTimeSeconds = 0.0f;
    float32 m_Fps = 10.0f;
    bool m_SyncingUi = false;
    std::string m_LastStatus;
    std::chrono::steady_clock::time_point m_LastTickTime{};
    bool m_HasTickTime = false;

    Dropdown* m_AnimationDropdown = nullptr;
    Button* m_PlayButton = nullptr;
    FloatField* m_FpsField = nullptr;
    Checkbox* m_LoopCheckbox = nullptr;
    TextField* m_SheetPathField = nullptr;
    Dropdown* m_SliceModeDropdown = nullptr;
    IntField* m_CellWidthField = nullptr;
    IntField* m_CellHeightField = nullptr;
    IntField* m_MarginField = nullptr;
    IntField* m_SpacingField = nullptr;
    IntField* m_AlphaThresholdField = nullptr;
    IntField* m_MergeDistanceField = nullptr;
    Checkbox* m_TrimOnSliceCheckbox = nullptr;
    FloatField* m_PivotXField = nullptr;
    FloatField* m_PivotYField = nullptr;
    TextField* m_PackInputDirField = nullptr;
    TextField* m_PackOutputPngField = nullptr;
    IntField* m_PackPaddingField = nullptr;
    IntField* m_PackExtrudeField = nullptr;
    Checkbox* m_PackTrimCheckbox = nullptr;
    Checkbox* m_PackPow2Checkbox = nullptr;
    SpriteFramesAtlasCanvas* m_Canvas = nullptr;
    ScrollView* m_FrameStrip = nullptr;
    UIElement* m_FrameStripRow = nullptr;
    Label* m_StatusLabel = nullptr;
};

} // namespace GameEngine
