#pragma once

#include "AssetCore/GUID.h"
#include "Sprite2D/PixelCanvas.h"
#include "Types/Types.h"
#include "UI/Controls/DockPanel.h"

#include <chrono>
#include <filesystem>
#include <functional>
#include <string>

namespace GameEngine
{

class Button;
class Checkbox;
class Dropdown;
class IntField;
class Label;
class TextField;
class UIElement;
struct EditorContext;

/** Interactive zoomed pixel-art viewport rendering checkerboard, onion skin, and pixel grid. */
class PixelCanvasViewport : public UIElement
{
public:
    PixelCanvasViewport();

    void BindCanvas(Sprite2D::PixelCanvas* canvas) { m_Canvas = canvas; MarkDirty(VisualDirty); }
    void SetShowGrid(bool show) { m_ShowGrid = show; MarkDirty(VisualDirty); }
    void SetOnionSkin(bool enabled, float32 alpha = 0.35f)
    {
        m_OnionSkin = enabled;
        m_OnionAlpha = alpha;
        MarkDirty(VisualDirty);
    }

    void SetOnPixelAction(std::function<void(int32 px, int32 py, int button, bool isDown, bool isUp)> cb)
    {
        m_OnPixelAction = std::move(cb);
    }

    void OnGeneratePrimitives(UI::PrimitiveEmitContext& ctx, const ResolvedStyle& style,
                              float x, float y, float w, float h) override;

private:
    bool PointerToPixel(float localX, float localY, int32& outX, int32& outY) const;
    void HandleMouseDown(UIEvent& e);
    void HandleMouseMove(UIEvent& e);
    void HandleMouseUp(UIEvent& e);

    Sprite2D::PixelCanvas* m_Canvas = nullptr;
    bool m_ShowGrid = true;
    bool m_OnionSkin = false;
    float32 m_OnionAlpha = 0.35f;
    bool m_Dragging = false;
    int m_DragButton = 0;
    std::function<void(int32 px, int32 py, int button, bool isDown, bool isUp)> m_OnPixelAction;
};

/**
 * @brief Built-in dock panel for painting pixel-art sprites and frame-by-frame
 * animations with layers, symmetry, onion-skinning, palette swatches, undo/redo,
 * and PNG / `.spriteframes` export.
 */
class PixelArtEditorPanel : public DockPanel
{
public:
    PixelArtEditorPanel();
    ~PixelArtEditorPanel() override = default;

    std::string_view DeclaredTabIconClass() const override { return "dock-pixel-art-editor-icon"; }

    void SetContext(const EditorContext* context) { m_Context = context; }

    Sprite2D::PixelCanvas& Canvas() { return m_Canvas; }
    const Sprite2D::PixelCanvas& Canvas() const { return m_Canvas; }

    void SetTool(Sprite2D::PixelTool tool);
    Sprite2D::PixelTool Tool() const { return m_Tool; }

    void SetColor(const Sprite2D::PixelColor& color);
    Sprite2D::PixelColor Color() const { return m_Color; }

    void SetSymmetry(Sprite2D::PixelSymmetry symmetry);
    void SetOnionSkinEnabled(bool enabled);
    bool IsOnionSkinEnabled() const { return m_OnionSkin; }
    void SetShowGrid(bool show);

    void PaintAtPixel(int32 x, int32 y);
    bool ExportPng(const std::filesystem::path& pngPath) const;
    bool ExportSpriteFrames(const std::filesystem::path& atlasPngPath,
                            const std::filesystem::path& spriteFramesPath,
                            const std::string& animName,
                            const GUID& sheetGuid) const;

    void Update(float32 deltaTime);
    void Tick();

    void SetPlaying(bool playing);
    bool IsPlaying() const { return m_Playing; }
    const std::string& LastStatusMessage() const { return m_LastStatus; }

private:
    void BuildLayout();
    void HandleViewportAction(int32 px, int32 py, int button, bool isDown, bool isUp);
    void RefreshView();
    void RefreshColorFields();
    void SetStatus(const std::string& message);

    const EditorContext* m_Context = nullptr;
    Sprite2D::PixelCanvas m_Canvas{16, 16};
    Sprite2D::PixelTool m_Tool = Sprite2D::PixelTool::Pencil;
    Sprite2D::PixelColor m_Color{255, 255, 255, 255};
    bool m_OnionSkin = false;
    bool m_ShowGrid = true;
    bool m_Playing = false;
    float32 m_PlaybackClock = 0.0f;
    bool m_HasStartPixel = false;
    int32 m_StartX = 0;
    int32 m_StartY = 0;
    bool m_SyncingUi = false;
    std::string m_LastStatus;
    std::chrono::steady_clock::time_point m_LastTickTime{};
    bool m_HasTickTime = false;

    PixelCanvasViewport* m_Viewport = nullptr;
    IntField* m_WidthField = nullptr;
    IntField* m_HeightField = nullptr;
    IntField* m_ColorR = nullptr;
    IntField* m_ColorG = nullptr;
    IntField* m_ColorB = nullptr;
    IntField* m_ColorA = nullptr;
    Dropdown* m_SymmetryDropdown = nullptr;
    Checkbox* m_OnionCheckbox = nullptr;
    Checkbox* m_GridCheckbox = nullptr;
    Button* m_PlayButton = nullptr;
    TextField* m_ExportPngField = nullptr;
    TextField* m_ExportSpriteFramesField = nullptr;
    Label* m_StatusLabel = nullptr;
};

} // namespace GameEngine
