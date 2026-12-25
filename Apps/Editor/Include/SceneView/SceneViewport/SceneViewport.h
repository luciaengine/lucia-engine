#pragma once

#include "SceneView/SceneViewport/SceneViewCameraGesture.h"
#include "SceneView/SceneViewport/SceneViewportBinding.h"
#include "SceneView/SceneViewport/SceneViewportMeasureSettings.h"

#include "Mathematics/Vector2.h"
#include "Mathematics/WorldPosition.h"
#include "UI/Interaction/DropTarget.h"
#include "UI/UIElement.h"

#include <array>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace GameEngine::ECS
{
class World;
}

namespace GameEngine::Input
{
class InputSystem;
}

namespace GameEngine
{
class Label;

struct CollaborationCursor
{
    std::string Id;
    std::string Name;
    Mathematics::Vector2 Position;
};
class SceneViewHoverPill;
class SceneViewMeasureOverlay;
class SceneViewRulerOverlay;
class SceneViewportDrop;
class ViewportRotationGizmo;
struct SceneViewHoverPillLabels;

/// One Scene View pane: the image of its bound controller's view with its overlays. It edits through its binding,
/// gives its host the actions that span panes, and is the drop target for assets dragged over it.
/// Main thread only.
class SceneViewport final : public UIElement, public UI::Interaction::IDropTarget
{
public:
    SceneViewport();
    ~SceneViewport() override;

    /// Builds the children from the control's layout. The slot is one of "perspective", "top", "front" and "side":
    /// the perspective pane keeps the base ids ("SceneViewRulerOverlay"), the others add the slot ("SceneViewRulerOverlayTop").
    /// The first slot is final: a later call (a layout hot reload) builds nothing, and a different slot logs an error.
    void SetSlot(const std::string& slot);

    /// Sets the controller, the undo service, the change notifications and the dirty callback the pane edits through.
    /// The rotation gizmo, the ruler and the measure overlay read the controller. A pane with a controller joins the
    /// live list. The drag preview of the previous binding is cleared first, in its own world.
    void Bind(const SceneViewportBinding& binding);
    const SceneViewportBinding& GetBinding() const { return m_Binding; }
    /// The bound controller's world, or null while the pane has no controller.
    ECS::World* GetWorld() const;
    /// The external image name of the pane's view, unique per pane, set on the first bind with a controller.
    /// The render coordinator publishes a controller outside the window's own Scene View set under this name;
    /// the window's main and quad controllers keep their fixed names ("scene_main" in the CSS).
    const std::string& GetImageName() const { return m_ImageName; }
    const std::string& GetSlot() const { return m_Slot; }
    void SetCollaborationCursors(std::span<const CollaborationCursor> cursors);

    /// Sets the measure tool's settings. Turning the tool off ends a measure drag without an entity.
    void SetMeasureSettings(const SceneViewportMeasureSettings& settings);
    /// Ends a measure drag, with its entity, when the left press ended without a release in the pane (a
    /// cancel). The host calls it once per frame.
    void FinishMeasureDragIfReleased();
    /// Updates the rotation gizmo, the ruler and the measure overlay to the bound controller's camera and mode.
    /// The host calls it once per frame for each pane it shows.
    void TickOverlays();
    /// The pane's rotation gizmo, or null when the layout has none.
    const UIElement* GetRotationGizmo() const;
    /// Makes this pane the host's active pane and clears the keyboard focus, so the camera keys go to the
    /// editor's input actions. A press in the pane or on its rotation gizmo calls it. While another pane of the
    /// same host drags, the pane does not become active; the focus is cleared all the same.
    void Activate();
    /// The box of the host's shown label (SceneViewportHost::GetHostLabel) in window layout pixels when this pane
    /// is its parent. Empty when the host shows no label, the label is over another pane, or there is no host.
    Mathematics::Rect GetHostLabelBox() const;
    /// True while a live pane of `host` other than `except` drags its camera gesture. `except` may be null.
    static bool IsHostDragging(const SceneViewportHost& host, const SceneViewport* except);

    /// True while the pointer is inside the pane. A captured drag that leaves the pane reads false; a consumer
    /// that needs the drag reads the camera gesture.
    bool IsPointerInside() const { return m_PointerInside; }
    /// The last pointer position inside the pane, in pixels from the pane's top-left corner.
    const Mathematics::Vector2& GetPointerLocalPosition() const { return m_PointerLocal; }
    /// Shows the hover pill while the pointer is inside this pane: beside the pointer, the active tool's text or
    /// the text of the overlay under the pointer; else at the bottom center, the active tool's status; else the
    /// name of the bound controller's hovered pick. The pill stays clear of the pane's label and the host's label
    /// over the pane. Hides it otherwise, during a camera drag that shows no tool text, and while the measure tool is on.
    /// The host calls it once per frame.
    void UpdateHoverPill();

    /// The pane's camera gesture: the pointer handlers write it, Tick reads it.
    SceneViewCameraGesture& GetCameraGesture() { return m_CameraGesture; }
    const SceneViewCameraGesture& GetCameraGesture() const { return m_CameraGesture; }
    /// Sets whether Tick drives the bound controller's camera. The host sets it for its active pane only.
    void SetDrivesCamera(bool drives) { m_DrivesCamera = drives; }
    bool DrivesCamera() const { return m_DrivesCamera; }
    /// Adds a look delta in degrees to the gesture. No effect during a camera tween or in a fixed-axis view.
    void ApplyLookDelta(float deltaYawDeg, float deltaPitchDeg);

    /// Starts the pointer tracking of a camera drag at the pointer position in window pixels.
    void BeginCameraDragTracking(const Mathematics::Vector2& pointer);
    /// Ends the pointer tracking of a camera drag and clears the 2D axis lock.
    void EndCameraDragTracking();
    /// Pans the bound controller by the pointer delta of a pan drag, at once in the event and not in Tick.
    /// Shift locks a 2D or orthographic pan to the first axis it leaves a dead zone on.
    /// Returns true and stops the event when the drag pans.
    bool ApplyImmediatePan(UIEvent& ev);

    /// Drives the bound controller's camera for one frame from the gesture and optional gamepad navigation; reads the
    /// frame's input only when `consumeInput` is true. Returns true while the gesture or gamepad moves the camera;
    /// no effect on a pane that does not drive its camera.
    bool Tick(float deltaSeconds, Input::InputSystem* input, bool consumeInput, bool allowGamepad = false);

    /// IDropTarget: the pane's asset drop (SceneViewportDrop) in the bound world, at the drag position in this pane.
    bool AcceptsPayload(UI::Interaction::PayloadTypeId typeId) const override;
    bool HitTestDropTarget(float x, float y, UI::Interaction::DropHit& out) const override;
    UI::Interaction::DropFeedback CanDrop(const UI::Interaction::DropRequest& request) const override;
    void PerformDrop(const UI::Interaction::DropRequest& request) override;
    void SetDropPreview(const UI::Interaction::DropPreviewState& state) override;
    /// Replaces an online asset's drag preview with its model once the early download has landed. The editor
    /// calls it once per frame for each live pane. Returns true when files moved into the project's assets.
    bool PollDragPreviewDownload();

private:
    void UpdateDecalGuideLabels();
    std::array<Label*, 3> m_DecalGuideLabels{};
    void OnMouseDown(UIEvent& ev);
    void OnMouseUp(UIEvent& ev);
    void OnMouseCancel(UIEvent& ev);
    void OnMouseMove(UIEvent& ev);
    void OnMouseEnter(UIEvent& ev);
    void OnMouseLeave(UIEvent& ev);
    void OnScroll(UIEvent& ev);
    void OnKeyDown(UIEvent& ev);
    void OnKeyUp(UIEvent& ev);
    SceneViewHoverPillLabels HoverPillLabels() const;
    // Calls the host's ActivateViewport unless another pane of the same host drags: a drag captures the pointer in
    // its pane, so the active slot stays with that pane until the drag ends.
    void ActivateInHost();
    bool HandleMeasurePointerDown(SceneViewController& controller, UIEvent& ev);
    bool HandleMeasurePointerMove(SceneViewController& controller, UIEvent& ev);
    bool HandleMeasurePointerUp(SceneViewController& controller, UIEvent& ev);
    void FinishMeasureDrag(bool createEntity);

    enum class PanAxisLock : std::uint8_t
    {
        None,
        Horizontal,
        Vertical,
    };

    void ConstrainPanDeltaToShiftAxis(bool shiftHeld, Mathematics::Vector2& delta);
    void ClearPanAxisLock();
    void SetGamepadReticleVisible(bool visible);
    float AdvanceDollySpeedMultiplier(float deltaY, float elapsedSeconds);
    void ResetDollyRamp();

    SceneViewportBinding m_Binding;
    // The slot the children were built for; empty until the first SetSlot.
    std::string m_Slot;
    std::string m_ImageName;
    struct CursorLabel
    {
        std::string Id;
        Label* Widget = nullptr;
        Mathematics::Vector2 PixelPosition{-1.0f, -1.0f};
    };
    std::vector<CursorLabel> m_CollaborationCursors;
    SceneViewCameraGesture m_CameraGesture;
    bool m_DrivesCamera = false;
    // Fractional pixel-perfect 2D zoom steps accumulated from held gamepad zoom input.
    float m_GamepadPixelZoomAccum = 0.0f;
    float m_ShiftHoldSeconds = 0.0f;
    float m_DollyHoldSeconds = 0.0f;
    float m_DollyIdleSeconds = 0.0f;
    int m_DollyLastSign = 0;
    bool m_GamepadHoverPreviewActive = false;
    bool m_GamepadToggleSelectWasDown = false;
    // The last pointer position of a camera drag, in window pixels.
    bool m_DragPointerValid = false;
    Mathematics::Vector2 m_DragPointer;
    // Shift + pan in a 2D or orthographic view: the axis lock and the motion summed inside the dead zone.
    PanAxisLock m_PanAxisLock = PanAxisLock::None;
    Mathematics::Vector2 m_PanAxisSum;
    bool m_PanShiftWasHeld = false;
    // The pointer inside the pane, in pixels from the pane's top-left corner.
    bool m_PointerInside = false;
    Mathematics::Vector2 m_PointerLocal;
    // The measure drag: its ends as exact world positions.
    SceneViewportMeasureSettings m_MeasureSettings;
    bool m_MeasureDragActive = false;
    bool m_MeasureDragIs2D = false;
    Mathematics::WorldPosition m_MeasureDragStart;
    Mathematics::WorldPosition m_MeasureDragEnd;
    Label* m_Label = nullptr; // not owned
    SceneViewHoverPill* m_HoverPill = nullptr; // not owned
    UIElement* m_GamepadReticle = nullptr; // not owned
    SceneViewMeasureOverlay* m_MeasureOverlay = nullptr; // not owned
    SceneViewRulerOverlay* m_RulerOverlay = nullptr; // not owned
    ViewportRotationGizmo* m_RotationGizmo = nullptr; // not owned
    // Declared last, so it is destroyed first: it removes its preview through the binding.
    std::unique_ptr<SceneViewportDrop> m_Drop;
};

} // namespace GameEngine
