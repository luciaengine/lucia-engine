#include "SceneView/SceneViewport/SceneViewport.h"

#include "Core/CpuProfiler.h"
#include "Editor/Entities/EntityDisplayName.h"
#include "Editor/Settings/SceneViewSettings.h"
#include "EditorInputActions.h"
#include "Engine/Rendering/RenderServices.h"
#include "Input/InputSystem.h"
#include "Input/KeyCodes.h"
#include "Logger/Logger.h"
#include "Mathematics/Interpolation.h"
#include "Mathematics/Rect.h"
#include "Mathematics/Types.h"
#include "SceneView/SceneViewport/SceneViewCameraGesture.h"
#include "SceneView/SceneViewport/SceneViewGamepadNavigation.h"
#include "SceneView/SceneViewController.h"
#include "SceneView/SceneViewEvents.h"
#include "SceneView/SceneViewProjection.h"
#include "SceneView/TransformTool.h"
#include "SceneView/SceneViewRenderCoordinator.h"
#include "SceneView/SceneViewport/SceneViewHoverPill.h"
#include "SceneView/SceneViewport/SceneViewHoverPillLabels.h"
#include "SceneView/SceneViewport/SceneViewportDrop.h"
#include "SceneView/SceneViewport/SceneViewportEdits.h"
#include "SceneView/SceneViewport/SceneViewportHost.h"
#include "SceneView/SceneViewport/SceneViewportRegistry.h"
#include "UI/ControlLayoutLoader.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/Widgets/SceneView/SceneViewMeasureOverlay.h"
#include "UI/Controls/Widgets/SceneView/SceneViewRulerOverlay.h"
#include "UI/Controls/Widgets/ViewportRotationGizmo.h"
#include "UI/Registration/ElementRegistration.h"
#include "UI/StyleProperties.h"
#include "UI/UIEvents.h"
#include "UI/UIManager.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <iterator>
#include <memory>
#include <string>
#include <string_view>

namespace GameEngine
{
namespace
{
constexpr const char* kLayoutAssetPath = "UI/controls/SceneViewport/SceneViewport.uxml";
constexpr const char* kStyleAssetPath = "UI/controls/SceneViewport/SceneViewport.css";
constexpr std::string_view kLabelId = "SceneViewViewportLabel";
constexpr std::string_view kRulerOverlayId = "SceneViewRulerOverlay";
constexpr std::string_view kRulerBandTopId = "SceneViewRulerBandTop";
constexpr std::string_view kRulerBandLeftId = "SceneViewRulerBandLeft";
constexpr std::string_view kRulerReadoutId = "SceneViewRulerReadout";
constexpr std::string_view kMeasureOverlayId = "SceneViewMeasureOverlay";
constexpr std::string_view kHoverPillId = "SceneViewHoverPill";
constexpr std::string_view kGamepadReticleId = "SceneViewGamepadReticle";
constexpr std::string_view kRotationGizmoId = "ViewportRotationGizmo";
constexpr std::array<std::string_view, 10> kRequiredIds = {
    kLabelId, kRulerOverlayId, kRulerBandTopId, kRulerBandLeftId, kRulerReadoutId, kMeasureOverlayId,
    kRotationGizmoId, "SceneViewHdrTestPatternOverlay", kHoverPillId, kGamepadReticleId};

/// The names one slot gives its pane: the id suffix of every child, the label's id suffix and the label's text.
struct SlotNames
{
    std::string_view Slot;
    std::string_view IdSuffix;
    std::string_view LabelIdSuffix;
    std::string_view LabelText;
};

constexpr std::array<SlotNames, 4> kSlotNames = {{
    {"perspective", "", "Perspective", "Persp"},
    {"top", "Top", "Top", "Top"},
    {"front", "Front", "Front", "Front"},
    {"side", "Side", "Side", "Side"},
}};

const SlotNames* FindSlotNames(std::string_view slot)
{
    for (const SlotNames& names : kSlotNames)
    {
        if (names.Slot == slot)
            return &names;
    }
    return nullptr;
}

/// The box of `element` in pixels from the pane's top-left corner; empty before the element's first layout.
Mathematics::Rect BoxInPane(const UIElement& pane, const UIElement* element)
{
    if (!element || element->GetLayoutWidth() <= 0.0f || element->GetLayoutHeight() <= 0.0f)
        return {};
    return Mathematics::Rect{element->GetLayoutX() - pane.GetLayoutX(), element->GetLayoutY() - pane.GetLayoutY(),
                             element->GetLayoutWidth(), element->GetLayoutHeight()};
}

void ApplySlotIds(UIElement& element, const SlotNames& names)
{
    const std::string& id = element.GetId();
    if (id == kLabelId)
        element.SetId(std::string(kLabelId) + std::string(names.LabelIdSuffix));
    else if (!id.empty())
        element.SetId(id + std::string(names.IdSuffix));
}

constexpr std::string_view kImageNamePrefix = "scene_viewport_";
// The index of the next pane's image name. Main thread only.
std::uint32_t s_NextImageIndex = 0;

constexpr float kMaxPitchDeg = 89.9f;
// The pointer travel in pixels a Shift + pan sums before it locks to one axis.
constexpr float kPanAxisDeadZonePx = 4.0f;
constexpr float kGamepadPanViewportHeightsPerSec = 0.85f;
constexpr float kGamepadZoomDollyUnitsPerSec = 100.0f;
constexpr float kGamepadPixelZoomStepsPerSec = 4.0f;
constexpr float kShiftBoostRampSeconds = 2.0f;
constexpr float kShiftBoostMaxMultiplier = 10.0f;
constexpr float kDollyBoostDelaySeconds = 0.25f;
constexpr float kDollyBoostRampSeconds = 2.0f;
constexpr float kDollyBoostMaxMultiplier = 2.5f;
constexpr float kDollyIdleResetSeconds = 0.35f;

/// The camera input of one frame: the look and dolly deltas and the held move keys.
struct CameraMotion
{
    float LookYawDelta = 0.0f;
    float LookPitchDelta = 0.0f;
    float DollyDelta = 0.0f;
    bool Forward = false;
    bool Backward = false;
    bool Left = false;
    bool Right = false;
    bool Up = false;
    bool Down = false;
    bool Faster = false;
};

CameraMotion ReadCameraMotion(const Input::InputSystem& input, const SceneViewCameraGesture& gesture)
{
    CameraMotion motion;
    const Input::ActionState yawState = input.GetActionState(EditorInput::kSceneViewLookYaw);
    const Input::ActionState pitchState = input.GetActionState(EditorInput::kSceneViewLookPitch);
    const Editor::SceneViewSettings& settings = Editor::SceneViewSettings::Get();
    const float sensitivity = settings.GetLookSensitivity();
    const bool looking = gesture.IsLooking();
    if (looking || gesture.IsOrbiting())
    {
        motion.LookYawDelta = yawState.value * -sensitivity;
        motion.LookPitchDelta = pitchState.value * (settings.GetInvertY() ? -sensitivity : sensitivity);
    }
    // A dolly zooms with the horizontal mouse delta.
    if (gesture.Dollying)
        motion.DollyDelta = -yawState.value;
    if (looking)
    {
        motion.Forward = input.IsActionActive(EditorInput::kSceneViewMoveForward);
        motion.Backward = input.IsActionActive(EditorInput::kSceneViewMoveBackward);
        motion.Left = input.IsActionActive(EditorInput::kSceneViewMoveLeft);
        motion.Right = input.IsActionActive(EditorInput::kSceneViewMoveRight);
        motion.Up = input.IsActionActive(EditorInput::kSceneViewMoveUp);
        motion.Down = input.IsActionActive(EditorInput::kSceneViewMoveDown);
        motion.Faster = input.IsActionActive(EditorInput::kSceneViewMoveFaster);
    }
    return motion;
}

constexpr int kLeftButton = 0;
// Wheel units to dolly units. Positive ScrollY scrolls down, so the dolly negates it: wheel up zooms in.
constexpr float kScrollToDollyScale = 0.25f;

/// The pointer of `ev` in pixels from the pane's top-left corner.
Mathematics::Vector2 LocalPointer(const UIElement& pane, const UIEvent& ev)
{
    return Mathematics::Vector2(ev.X - pane.GetLayoutX(), ev.Y - pane.GetLayoutY());
}

/// Clamps a pane-local pointer into the pane, so a measure drag past the edge ends on the edge.
Mathematics::Vector2 ClampToPane(const UIElement& pane, const Mathematics::Vector2& local)
{
    return Mathematics::Vector2(std::clamp(local.x, 0.0f, std::max(0.0f, pane.GetLayoutWidth())),
                                std::clamp(local.y, 0.0f, std::max(0.0f, pane.GetLayoutHeight())));
}

Editor::SceneTools::ScenePointerEvent MakePointerEvent(const UIElement& pane,
                                                       SceneViewController& controller,
                                                       const Mathematics::Vector2& local,
                                                       const UIEvent& ev,
                                                       Editor::SceneTools::PointerButton button,
                                                       Editor::SceneTools::PointerPhase phase)
{
    Editor::SceneTools::ScenePointerEvent toolEv{};
    toolEv.viewX = local.x;
    toolEv.viewY = local.y;
    toolEv.viewW = pane.GetLayoutWidth();
    toolEv.viewH = pane.GetLayoutHeight();
    toolEv.button = button;
    toolEv.phase = phase;
    controller.PopulatePointerEvent(toolEv);
    Editor::SceneTools::PopulateScenePointerMods(toolEv, ev.Mods);
    return toolEv;
}

Editor::SceneTools::SceneKeyEvent MakeKeyEvent(const UIEvent& ev, bool pressed)
{
    Editor::SceneTools::SceneKeyEvent keyEv{};
    keyEv.keyCode = static_cast<std::uint32_t>(ev.Key);
    keyEv.pressed = pressed;
    keyEv.primary = Input::IsPrimaryShortcutModifier(ev.Mods);
    keyEv.mods = static_cast<std::uint32_t>(ev.Mods);
    keyEv.alt = (ev.Mods & Input::kModAlt) != 0;
    keyEv.ctrl = (ev.Mods & Input::kModControl) != 0;
    keyEv.shift = (ev.Mods & Input::kModShift) != 0;
    return keyEv;
}

/// A measure end as an exact world position. A perspective view puts the end on the plane through the orbit pivot
/// that faces the camera; a 2D or orthographic view uses the ray origin.
Mathematics::WorldPosition MeasurePointFromPointer(const SceneViewController& controller,
                                                   const Editor::SceneTools::ScenePointerEvent& ev)
{
    if (controller.Is2DMode() || controller.IsOrthographic())
        return ev.Anchor + ev.AnchorRay.origin;
    return Editor::SceneTools::PointerOnViewPlane(ev, controller.GetCameraPose().Distance);
}

/// The camera keys with no modifier conflict: [ and ] step the camera history, F frames the origin and
/// Shift+F frames all. Returns true when `ev` is one of them.
bool HandleCameraKey(SceneViewController& controller, const UIEvent& ev)
{
    if (ev.Mods == 0 && ev.Key == SceneViewCameraGesture::kPreviousViewKey)
    {
        controller.StepCameraHistoryBack();
        return true;
    }
    if (ev.Mods == 0 && ev.Key == SceneViewCameraGesture::kNextViewKey)
    {
        controller.StepCameraHistoryForward();
        return true;
    }
    if (ev.Key != Input::kKeyCode_F)
        return false;
    const bool onlyShift = (ev.Mods & Input::kModShift) != 0 &&
                           (ev.Mods & (Input::kModControl | Input::kModAlt | Input::kModSuper)) == 0;
    if (onlyShift)
    {
        controller.FrameAll();
        return true;
    }
    if (ev.Mods == 0)
    {
        controller.FrameOrigin();
        return true;
    }
    return false;
}

/// The pill text of the controller's hovered pick: the name, "+N" for the hovered descendants, and the position in
/// a depth cycle ("2/7") while Ctrl+scroll or a click on the same spot walks the picks. Empty with no valid pick.
std::string HoverPickText(const SceneViewController& controller)
{
    const ECS::World& world = controller.GetWorld();
    const ECS::EntityHandle hovered = controller.GetHoveredEntity();
    if (!hovered.IsValid() || !world.IsValid(hovered))
        return {};
    std::string text = Editor::EntityDisplayName(world, hovered);
    const std::size_t descendantCount = controller.GetHoveredDescendants().size();
    if (descendantCount > 0)
        text += " · +" + std::to_string(descendantCount);
    int cycleIndex = 0;
    int cycleCount = 0;
    if (controller.GetPickCycleStatus(cycleIndex, cycleCount))
        text += " · " + std::to_string(cycleIndex) + "/" + std::to_string(cycleCount);
    return text;
}
} // namespace

SceneViewport::SceneViewport()
    : m_Drop(std::make_unique<SceneViewportDrop>(*this))
{
    RegisterEventHandler(kEventMouseDown, [this](UIEvent& ev) { OnMouseDown(ev); });
    RegisterEventHandler(kEventMouseUp, [this](UIEvent& ev) { OnMouseUp(ev); });
    RegisterEventHandler(kEventMouseCancel, [this](UIEvent& ev) { OnMouseCancel(ev); });
    RegisterEventHandler(kEventMouseMove, [this](UIEvent& ev) { OnMouseMove(ev); });
    RegisterEventHandler(kEventMouseEnter, [this](UIEvent& ev) { OnMouseEnter(ev); });
    RegisterEventHandler(kEventMouseLeave, [this](UIEvent& ev) { OnMouseLeave(ev); });
    RegisterEventHandler(kEventScroll, [this](UIEvent& ev) { OnScroll(ev); });
    RegisterEventHandler(kEventKeyDown, [this](UIEvent& ev) { OnKeyDown(ev); });
    RegisterEventHandler(kEventKeyUp, [this](UIEvent& ev) { OnKeyUp(ev); });
}

SceneViewport::~SceneViewport()
{
    SceneViewportRegistry::Unregister(*this);
}

void SceneViewport::SetCollaborationCursors(std::span<const CollaborationCursor> cursors)
{
    std::erase_if(m_CollaborationCursors, [&](const CursorLabel& marker) {
        const bool expired = std::none_of(cursors.begin(), cursors.end(),
            [&](const CollaborationCursor& cursor) { return cursor.Id == marker.Id; });
        if (expired)
            RemoveChild(marker.Widget);
        return expired;
    });
    for (const auto& cursor : cursors)
    {
        auto marker = std::find_if(m_CollaborationCursors.begin(), m_CollaborationCursors.end(),
            [&](const CursorLabel& label) { return label.Id == cursor.Id; });
        if (marker == m_CollaborationCursors.end())
        {
            auto* widget = dynamic_cast<Label*>(Editor::ControlLayoutLoader::Mount(*this, "UI/controls/SceneViewport/CollaborationCursor.uxml"));
            if (!widget)
                continue;
            widget->SetText(cursor.Name);
            m_CollaborationCursors.push_back({cursor.Id, widget});
            marker = std::prev(m_CollaborationCursors.end());
        }

        const Mathematics::Vector2 position{
            std::round(cursor.Position.x * GetLayoutWidth()),
            std::round(cursor.Position.y * GetLayoutHeight())};
        if (marker->PixelPosition.x == position.x && marker->PixelPosition.y == position.y)
            continue;
        marker->PixelPosition = position;
        marker->Widget->Style()
            .Set(GameEngine::Style::PositionLeft, StyleLength::Px(position.x))
            .Set(GameEngine::Style::PositionTop, StyleLength::Px(position.y));
    }
}

void SceneViewport::SetSlot(const std::string& slot)
{
    const SlotNames* names = FindSlotNames(slot);
    if (!names)
    {
        Logger::Log::Error("SceneViewport: unknown slot '{}'; use perspective, top, front or side", slot);
        return;
    }
    // A layout hot reload sets the attribute again on the live pane: the children exist once.
    if (!m_Slot.empty())
    {
        if (m_Slot != names->Slot)
            Logger::Log::Error("SceneViewport: the pane's slot is '{}' and does not change to '{}'; close and open "
                               "the panel to use the new slot",
                               m_Slot, slot);
        return;
    }
    m_Slot = names->Slot;
    RequestSubtreeStyleAssetPath(kStyleAssetPath, "editor");
    std::unique_ptr<UIElement> layout = Editor::ControlLayoutLoader::Load(kLayoutAssetPath, kRequiredIds);
    if (!layout)
        return;
    m_Label = dynamic_cast<Label*>(layout->FindById(HashStringId(kLabelId)));
    m_MeasureOverlay = dynamic_cast<SceneViewMeasureOverlay*>(layout->FindById(HashStringId(kMeasureOverlayId)));
    m_RulerOverlay = dynamic_cast<SceneViewRulerOverlay*>(layout->FindById(HashStringId(kRulerOverlayId)));
    constexpr std::array<const char*, 3> guideIds{"DecalFeatherLabel", "DecalStartAngleLabel", "DecalEndAngleLabel"};
    for (size_t i = 0; i < guideIds.size(); ++i)
        m_DecalGuideLabels[i] = dynamic_cast<Label*>(layout->FindById(HashStringId(guideIds[i])));
    if (m_RulerOverlay)
        m_RulerOverlay->SetParts(layout->FindById(HashStringId(kRulerBandTopId)),
                                 layout->FindById(HashStringId(kRulerBandLeftId)),
                                 dynamic_cast<Label*>(layout->FindById(HashStringId(kRulerReadoutId))));
    m_HoverPill = dynamic_cast<SceneViewHoverPill*>(layout->FindById(HashStringId(kHoverPillId)));
    m_GamepadReticle = layout->FindById(HashStringId(kGamepadReticleId));
    m_RotationGizmo = dynamic_cast<ViewportRotationGizmo*>(layout->FindById(HashStringId(kRotationGizmoId)));
    if (m_RotationGizmo)
        m_RotationGizmo->SetPane(this, static_cast<size_t>(names - kSlotNames.data()));
    if (m_Label)
        m_Label->SetText(std::string(names->LabelText));
    while (!layout->GetChildren().empty())
    {
        std::unique_ptr<UIElement> child = layout->TakeChild(layout->GetChildren().front().get());
        if (!child)
            break;
        ApplySlotIds(*child, *names);
        AddChild(std::move(child));
    }
}

void SceneViewport::Bind(const SceneViewportBinding& binding)
{
    // The drag preview lives in the bound world: clear it while that binding is still the pane's.
    m_Drop->SetDropPreview(UI::Interaction::DropPreviewState{});
    m_GamepadHoverPreviewActive = false;
    m_GamepadToggleSelectWasDown = false;
    SetGamepadReticleVisible(false);
    m_Binding = binding;
    if (binding.Controller && m_ImageName.empty())
        m_ImageName = std::string(kImageNamePrefix) + std::to_string(s_NextImageIndex++);
    if (m_RotationGizmo)
        m_RotationGizmo->SetSceneController(binding.Controller);
    if (m_RulerOverlay)
        m_RulerOverlay->SetSceneController(binding.Controller);
    if (m_MeasureOverlay)
        m_MeasureOverlay->SetSceneController(binding.Controller);
    if (binding.Controller)
        SceneViewportRegistry::Register(*this);
    else
        SceneViewportRegistry::Unregister(*this);
}

ECS::World* SceneViewport::GetWorld() const
{
    return m_Binding.Controller ? &m_Binding.Controller->GetWorld() : nullptr;
}

void SceneViewport::SetGamepadReticleVisible(bool visible)
{
    if (!m_GamepadReticle)
        return;
    if (visible)
        m_GamepadReticle->RemoveClass("hidden");
    else
        m_GamepadReticle->AddClass("hidden");
}

void SceneViewport::UpdateHoverPill()
{
    if (!m_HoverPill)
        return;
    const SceneViewController* controller = m_Binding.Controller;
    const bool showForGamepad = m_GamepadHoverPreviewActive;
    // The pill covers the measure labels, so it hides while the measure tool is on.
    if (!controller || (!m_PointerInside && !showForGamepad) || m_MeasureSettings.Enabled)
    {
        m_HoverPill->Hide();
        return;
    }

    const Mathematics::Vector2 pillAnchor =
        showForGamepad ? Mathematics::Vector2(GetLayoutWidth() * 0.5f, GetLayoutHeight() * 0.5f) : m_PointerLocal;

    // The active tool's text (a snap), during the tool's own drags too, else the text of the overlay under a
    // resting pointer (a junction marker), takes the place of the pick's name.
    const Editor::SceneTools::ISceneTool* activeTool = controller->GetToolContext().GetActiveTool();
    const std::string* toolText = activeTool ? &activeTool->GetHoverText() : nullptr;
    if ((!toolText || toolText->empty()) && !m_CameraGesture.Dragging)
        toolText = &controller->GetOverlayHoverText();
    if (toolText && !toolText->empty())
    {
        m_HoverPill->Show(*toolText, true, pillAnchor, HoverPillLabels());
        return;
    }

    // The active tool's status (what its next click needs) takes the place of the pick's name, at the bottom center.
    if (const std::string_view status = activeTool ? activeTool->StatusText() : std::string_view{}; !status.empty())
    {
        m_HoverPill->Show(std::string(status), false, pillAnchor, HoverPillLabels());
        return;
    }

    // A pick name hides during a camera drag: a pill that follows the pointer changes the layout every frame.
    const Editor::SceneViewSettings& settings = Editor::SceneViewSettings::Get();
    if (m_CameraGesture.Dragging || !settings.GetHoverNamePillEnabled() || controller->IsHoverNamePillSuppressedBySource())
    {
        m_HoverPill->Hide();
        return;
    }
    const std::string text = HoverPickText(*controller);
    if (text.empty())
    {
        m_HoverPill->Hide();
        return;
    }
    m_HoverPill->Show(text, settings.GetHoverNamePillNearCursor(), pillAnchor, HoverPillLabels());
}

SceneViewHoverPillLabels SceneViewport::HoverPillLabels() const
{
    SceneViewHoverPillLabels labels;
    labels.PaneLabel = BoxInPane(*this, m_Label);
    const Mathematics::Rect hostLabel = GetHostLabelBox();
    if (!hostLabel.IsEmpty())
        labels.HostLabel = Mathematics::Rect{hostLabel.X - GetLayoutX(), hostLabel.Y - GetLayoutY(), hostLabel.Width,
                                             hostLabel.Height};
    return labels;
}

Mathematics::Rect SceneViewport::GetHostLabelBox() const
{
    const UIElement* label = m_Binding.Host ? m_Binding.Host->GetHostLabel() : nullptr;
    if (!label || label->GetParent() != this || label->GetLayoutWidth() <= 0.0f || label->GetLayoutHeight() <= 0.0f)
        return {};
    return Mathematics::Rect{label->GetLayoutX(), label->GetLayoutY(), label->GetLayoutWidth(),
                             label->GetLayoutHeight()};
}

bool SceneViewport::IsHostDragging(const SceneViewportHost& host, const SceneViewport* except)
{
    for (const SceneViewport* pane : SceneViewportRegistry::GetLive())
    {
        if (pane != except && pane->m_Binding.Host == &host && pane->m_CameraGesture.Dragging)
            return true;
    }
    return false;
}

void SceneViewport::ActivateInHost()
{
    SceneViewportHost* host = m_Binding.Host;
    if (!host || IsHostDragging(*host, this))
        return;
    host->ActivateViewport(*this);
}

void SceneViewport::ApplyLookDelta(float deltaYawDeg, float deltaPitchDeg)
{
    SceneViewController* controller = m_Binding.Controller;
    if (!controller)
        return;
    // A camera tween (a bookmark jump) owns the angles; 2D and fixed-axis views pan instead of look.
    if (controller->IsTweenActive() || controller->UsesFixedViewPanControls())
        return;
    m_CameraGesture.YawDeg += deltaYawDeg;
    // Moving the mouse up pitches the camera up.
    m_CameraGesture.PitchDeg = std::clamp(m_CameraGesture.PitchDeg - deltaPitchDeg, -kMaxPitchDeg, kMaxPitchDeg);
}

void SceneViewport::BeginCameraDragTracking(const Mathematics::Vector2& pointer)
{
    m_DragPointerValid = true;
    m_DragPointer = pointer;
}

void SceneViewport::EndCameraDragTracking()
{
    m_DragPointerValid = false;
    ClearPanAxisLock();
}

bool SceneViewport::ApplyImmediatePan(UIEvent& ev)
{
    if (!m_CameraGesture.Dragging)
    {
        EndCameraDragTracking();
        return false;
    }

    if (!m_DragPointerValid)
    {
        BeginCameraDragTracking(Mathematics::Vector2(ev.X, ev.Y));
        if (m_CameraGesture.Panning)
            ev.Stop();
        return m_CameraGesture.Panning;
    }

    const Mathematics::Vector2 pointer(ev.X, ev.Y);
    const Mathematics::Vector2 rawDelta = pointer - m_DragPointer;
    m_DragPointer = pointer;

    SceneViewController* controller = m_Binding.Controller;
    if (!m_CameraGesture.Panning || !controller)
    {
        if (!m_CameraGesture.Panning)
            ClearPanAxisLock();
        return false;
    }

    // Window pixels grow down; the pan delta grows up.
    Mathematics::Vector2 panDelta(rawDelta.x, -rawDelta.y);
    const bool shiftHeld = (ev.Mods & Input::kModShift) != 0;
    ConstrainPanDeltaToShiftAxis(shiftHeld, panDelta);

    if (panDelta.x != 0.0f || panDelta.y != 0.0f)
        controller->UpdatePan(panDelta.x, panDelta.y, GetLayoutHeight());

    ev.Stop();
    return true;
}

void SceneViewport::ClearPanAxisLock()
{
    m_PanShiftWasHeld = false;
    m_PanAxisLock = PanAxisLock::None;
    m_PanAxisSum = Mathematics::Vector2();
}

void SceneViewport::ConstrainPanDeltaToShiftAxis(bool shiftHeld, Mathematics::Vector2& delta)
{
    SceneViewController* controller = m_Binding.Controller;
    if (!shiftHeld || !controller || !(controller->Is2DMode() || controller->IsOrthographic()) ||
        !m_CameraGesture.Panning)
    {
        ClearPanAxisLock();
        return;
    }

    if (!m_PanShiftWasHeld)
    {
        m_PanAxisLock = PanAxisLock::None;
        m_PanAxisSum = Mathematics::Vector2();
    }
    m_PanShiftWasHeld = true;

    // A locked axis drops the other component of every later delta.
    if (m_PanAxisLock == PanAxisLock::Horizontal)
    {
        delta.y = 0.0f;
        return;
    }
    if (m_PanAxisLock == PanAxisLock::Vertical)
    {
        delta.x = 0.0f;
        return;
    }

    // Before the lock: the motion inside the dead zone is held back. The first exit picks the axis and
    // applies the summed motion along it.
    m_PanAxisSum = m_PanAxisSum + delta;
    if (Mathematics::Vector2::Dot(m_PanAxisSum, m_PanAxisSum) < kPanAxisDeadZonePx * kPanAxisDeadZonePx)
    {
        delta = Mathematics::Vector2();
        return;
    }

    if (std::fabs(m_PanAxisSum.x) >= std::fabs(m_PanAxisSum.y))
    {
        m_PanAxisLock = PanAxisLock::Horizontal;
        delta = Mathematics::Vector2(m_PanAxisSum.x, 0.0f);
    }
    else
    {
        m_PanAxisLock = PanAxisLock::Vertical;
        delta = Mathematics::Vector2(0.0f, m_PanAxisSum.y);
    }
    m_PanAxisSum = Mathematics::Vector2();
}

void SceneViewport::ResetDollyRamp()
{
    m_DollyHoldSeconds = 0.0f;
    m_DollyIdleSeconds = 0.0f;
    m_DollyLastSign = 0;
}

float SceneViewport::AdvanceDollySpeedMultiplier(float deltaY, float elapsedSeconds)
{
    const int sign = deltaY > 0.0f ? 1 : (deltaY < 0.0f ? -1 : 0);
    if (sign == 0)
        return 1.0f;
    if (sign != m_DollyLastSign || m_DollyIdleSeconds > kDollyIdleResetSeconds)
    {
        m_DollyHoldSeconds = 0.0f;
        m_DollyLastSign = sign;
        m_DollyIdleSeconds = 0.0f;
        return 1.0f;
    }
    m_DollyHoldSeconds = std::min(m_DollyHoldSeconds + std::max(elapsedSeconds, 0.0f),
                                  kDollyBoostDelaySeconds + kDollyBoostRampSeconds);
    m_DollyIdleSeconds = 0.0f;
    const float rampElapsed = std::max(m_DollyHoldSeconds - kDollyBoostDelaySeconds, 0.0f);
    const float t = Math::Clamp01(rampElapsed / kDollyBoostRampSeconds);
    return 1.0f + (kDollyBoostMaxMultiplier - 1.0f) * t;
}

bool SceneViewport::Tick(float deltaSeconds, Input::InputSystem* input, bool consumeInput, bool allowGamepad)
{
    SceneViewController* controller = m_Binding.Controller;
    if (!controller || !m_DrivesCamera)
    {
        m_ShiftHoldSeconds = 0.0f;
        ResetDollyRamp();
        m_GamepadHoverPreviewActive = false;
        m_GamepadToggleSelectWasDown = false;
        SetGamepadReticleVisible(false);
        return false;
    }
    GE_CPU_PROFILE_SCOPE("SceneViewport.Tick");

    if (m_DollyLastSign != 0)
    {
        m_DollyIdleSeconds += std::max(deltaSeconds, 0.0f);
        if (m_DollyIdleSeconds > kDollyIdleResetSeconds)
            ResetDollyRamp();
    }

    const Editor::SceneViewSettings& settings = Editor::SceneViewSettings::Get();
    SceneViewCameraGesture& gesture = m_CameraGesture;
    const bool interacting = gesture.IsInteracting();
    const bool orbiting = gesture.IsOrbiting();
    CameraMotion motion;
    if (interacting && input && consumeInput)
        motion = ReadCameraMotion(*input, gesture);

    SceneViewGamepadInput gamepad;
    const bool gamepadAllowed = allowGamepad && input && consumeInput && !gesture.Dragging;
    if (gamepadAllowed)
    {
        gamepad = SampleSceneViewGamepadNavigation(*input, deltaSeconds, controller->UsesFixedViewPanControls(),
                                                   settings.GetLookSensitivity(), settings.GetInvertY(),
                                                   settings.GetFastMoveMultiplier());
    }

    // The first orbit frame skips the look delta, so the orbit pivot does not drift.
    const bool firstOrbitFrame = gesture.ConsumeFirstOrbitFrame();
    if ((gesture.IsLooking() || orbiting) && (motion.LookYawDelta != 0.0f || motion.LookPitchDelta != 0.0f) &&
        !firstOrbitFrame)
        ApplyLookDelta(motion.LookYawDelta, motion.LookPitchDelta);
    if (gamepad.HasCameraMotion && (gamepad.LookYawDeltaDeg != 0.0f || gamepad.LookPitchDeltaDeg != 0.0f))
        ApplyLookDelta(gamepad.LookYawDeltaDeg, gamepad.LookPitchDeltaDeg);

    Mathematics::Vector3 moveInput(
        (motion.Right ? 1.0f : 0.0f) - (motion.Left ? 1.0f : 0.0f),
        (motion.Up ? 1.0f : 0.0f) - (motion.Down ? 1.0f : 0.0f),
        (motion.Forward ? 1.0f : 0.0f) - (motion.Backward ? 1.0f : 0.0f));
    if (gamepad.HasCameraMotion)
        moveInput = moveInput + gamepad.MoveInput;

    const bool keyboardFast = motion.Faster && !gamepad.HasCameraMotion;
    if (keyboardFast)
        m_ShiftHoldSeconds = std::min(m_ShiftHoldSeconds + std::max(deltaSeconds, 0.0f), kShiftBoostRampSeconds);
    else
        m_ShiftHoldSeconds = 0.0f;
    const float baseFast = settings.GetFastMoveMultiplier();
    const float maxFast = std::max(baseFast, kShiftBoostMaxMultiplier);
    const float shiftT = Math::Clamp01(m_ShiftHoldSeconds / kShiftBoostRampSeconds);
    const float keyboardSpeedMultiplier = keyboardFast ? Math::Lerp(baseFast, maxFast, shiftT) : 1.0f;
    const float speedMultiplier = gamepad.HasCameraMotion ? gamepad.SpeedMultiplier : keyboardSpeedMultiplier;

    // The size is set before the camera update, so frustum culling uses this frame's layout size.
    std::uint32_t width = 1;
    std::uint32_t height = 1;
    Editor::SceneViewRenderCoordinator::TryResolveRenderableViewportSize(GetOwnerManager(), this, width, height);
    controller->SetLastViewportSize(width, height);

    // The angles, the orbit and the dolly settle before any view-projection is built, so the world pass and
    // the grid see the same camera.
    controller->SetCameraAnglesDeg(gesture.YawDeg, gesture.PitchDeg);
    controller->UpdateOrbit(gesture.IsOrbiting());
    if (gesture.Dollying && motion.DollyDelta != 0.0f)
    {
        const float dollyMultiplier = AdvanceDollySpeedMultiplier(motion.DollyDelta, deltaSeconds);
        controller->UpdateDolly(motion.DollyDelta * dollyMultiplier);
    }
    if (gamepad.HasCameraMotion && controller->UsesFixedViewPanControls())
    {
        const float viewportHeightPx = GetLayoutHeight() > 1.0f ? GetLayoutHeight() : static_cast<float>(height);
        if (gamepad.PanAxes.x != 0.0f || gamepad.PanAxes.y != 0.0f)
        {
            const float panPx =
                viewportHeightPx * kGamepadPanViewportHeightsPerSec * gamepad.SpeedMultiplier * deltaSeconds;
            // UpdatePan uses canvas-drag sign conventions (negative deltaX moves camera right).
            controller->UpdatePan(-gamepad.PanAxes.x * panPx, gamepad.PanAxes.y * panPx, viewportHeightPx);
        }
        if (gamepad.ZoomAxis != 0.0f)
        {
            if (controller->Is2DMode() && settings.GetPixelPerfect2D())
            {
                if ((m_GamepadPixelZoomAccum > 0.0f && gamepad.ZoomAxis < 0.0f) ||
                    (m_GamepadPixelZoomAccum < 0.0f && gamepad.ZoomAxis > 0.0f))
                    m_GamepadPixelZoomAccum = 0.0f;
                m_GamepadPixelZoomAccum += gamepad.ZoomAxis * kGamepadPixelZoomStepsPerSec * deltaSeconds;
                const int step = static_cast<int>(std::trunc(m_GamepadPixelZoomAccum));
                if (step != 0)
                {
                    m_GamepadPixelZoomAccum -= static_cast<float>(step);
                    const float viewW = GetLayoutWidth() > 1.0f ? GetLayoutWidth() : static_cast<float>(width);
                    controller->ZoomPixelPerfectAtCursor(step, viewW * 0.5f, viewportHeightPx * 0.5f, viewW,
                                                         viewportHeightPx);
                }
            }
            else
            {
                m_GamepadPixelZoomAccum = 0.0f;
                // UpdateDolly zooms in on negative deltaY.
                const float rawDollyDelta = -gamepad.ZoomAxis * kGamepadZoomDollyUnitsPerSec * deltaSeconds;
                const float dollyMultiplier = AdvanceDollySpeedMultiplier(rawDollyDelta, deltaSeconds);
                controller->UpdateDolly(rawDollyDelta * dollyMultiplier);
            }
        }
        else
        {
            m_GamepadPixelZoomAccum = 0.0f;
        }
    }
    else
    {
        m_GamepadPixelZoomAccum = 0.0f;
    }

    const bool cameraMoved = moveInput.LengthSquared() > 0.0f || gamepad.HasCameraMotion;
    controller->Update(deltaSeconds, cameraMoved);
    controller->UpdateCamera(deltaSeconds, moveInput, speedMultiplier);
    if (Engine::Renderer::RenderServices* renderServices = controller->GetRenderServices())
        renderServices->Views().SetViewpointCamera(controller->GetCameraId());

    const bool hoverPreviewActive = gamepadAllowed && gamepad.HoverPreviewHeld && !m_MeasureSettings.Enabled;
    SetGamepadReticleVisible(hoverPreviewActive);
    if (hoverPreviewActive)
    {
        using namespace Editor::SceneTools;
        const float viewW = GetLayoutWidth() > 1.0f ? GetLayoutWidth() : static_cast<float>(width);
        const float viewH = GetLayoutHeight() > 1.0f ? GetLayoutHeight() : static_cast<float>(height);
        ScenePointerEvent hoverEv{};
        hoverEv.viewX = viewW * 0.5f;
        hoverEv.viewY = viewH * 0.5f;
        hoverEv.viewW = viewW;
        hoverEv.viewH = viewH;
        hoverEv.button = PointerButton::None;
        hoverEv.phase = PointerPhase::Move;
        hoverEv.forceHover = true;
        controller->PopulatePointerEvent(hoverEv);
        controller->HandleHoverDetection(hoverEv);

        if (gamepad.ToggleSelectionHeld && !m_GamepadToggleSelectWasDown)
        {
            ScenePointerEvent pickEv{};
            pickEv.viewX = viewW * 0.5f;
            pickEv.viewY = viewH * 0.5f;
            pickEv.viewW = viewW;
            pickEv.viewH = viewH;
            pickEv.button = PointerButton::Left;
            pickEv.phase = PointerPhase::Down;
            pickEv.ctrl = true;
            controller->PopulatePointerEvent(pickEv);
            controller->PickViaClickThrough(pickEv, /*clearOnMiss=*/false);
        }
    }
    else if (m_GamepadHoverPreviewActive)
    {
        controller->SetHoverEntity({});
    }
    m_GamepadHoverPreviewActive = hoverPreviewActive;
    m_GamepadToggleSelectWasDown = gamepadAllowed ? gamepad.ToggleSelectionHeld : false;

    // A tween moves the controller's angles; the gesture follows them.
    const auto pose = controller->GetCameraPose();
    gesture.YawDeg = pose.YawDeg;
    gesture.PitchDeg = pose.PitchDeg;
    return interacting || gamepad.Active;
}

void SceneViewport::SetMeasureSettings(const SceneViewportMeasureSettings& settings)
{
    // The host pushes the settings every frame: only a change of the on and off state cancels a measure.
    const bool turnedOff = m_MeasureSettings.Enabled && !settings.Enabled;
    m_MeasureSettings = settings;
    if (!settings.Enabled)
        m_MeasureDragActive = false;
    if (!m_MeasureOverlay)
        return;
    m_MeasureOverlay->SetMeasureToolEnabled(settings.Enabled);
    m_MeasureOverlay->SetUnitSystem(settings.Units);
    m_MeasureOverlay->SetTwoDMode(settings.TwoDMode);
    if (turnedOff)
        m_MeasureOverlay->CancelMeasure();
}

void SceneViewport::FinishMeasureDragIfReleased()
{
    const bool leftDragging = m_CameraGesture.Dragging && m_CameraGesture.DragButton == kLeftButton;
    if (m_MeasureDragActive && !leftDragging)
        FinishMeasureDrag(true);
}

void SceneViewport::OnMouseDown(UIEvent& ev)
{
    // A pane with no controller has nothing to drive: no gesture and no capture.
    SceneViewController* controller = m_Binding.Controller;
    if (!controller)
        return;
    Activate();
    SceneViewportHost* host = m_Binding.Host;
    const bool panHold = host && host->IsPanHoldDown();
    m_CameraGesture.BeginPress(ev.Button, Mathematics::Vector2(ev.X, ev.Y), (ev.Mods & Input::kModAlt) != 0,
                               Input::IsPrimaryShortcutModifier(ev.Mods), controller->UsesFixedViewPanControls(),
                               panHold);
    if (panHold && ev.Button == kLeftButton)
        host->MarkPanHoldDragged();
    BeginCameraDragTracking(Mathematics::Vector2(ev.X, ev.Y));
    ev.Capture(this);

    if (!m_CameraGesture.ToolDrag)
        return;
    if (HandleMeasurePointerDown(*controller, ev))
        return;
    if (m_MeasureSettings.Enabled)
    {
        ev.Stop();
        return;
    }
    using namespace Editor::SceneTools;
    controller->GetToolContext().HandlePointerEvent(
        MakePointerEvent(*this, *controller, LocalPointer(*this, ev), ev, PointerButton::Left, PointerPhase::Down));
}

void SceneViewport::OnMouseUp(UIEvent& ev)
{
    // A release never changes the active pane: the press did.
    const bool menuClick = m_CameraGesture.EndPress(ev.Button);
    if (!m_CameraGesture.Dragging)
        EndCameraDragTracking();
    if (menuClick && m_Binding.Host && m_Binding.Host->ShowViewportContextMenu(Mathematics::Vector2(ev.X, ev.Y)))
    {
        ev.Stop();
        return;
    }

    SceneViewController* controller = m_Binding.Controller;
    if (!controller || ev.Button != kLeftButton)
        return;
    if (HandleMeasurePointerUp(*controller, ev))
        return;
    if (m_MeasureSettings.Enabled)
    {
        ev.Stop();
        return;
    }
    using namespace Editor::SceneTools;
    controller->GetToolContext().HandlePointerEvent(
        MakePointerEvent(*this, *controller, LocalPointer(*this, ev), ev, PointerButton::Left, PointerPhase::Up));
}

void SceneViewport::OnMouseCancel(UIEvent& ev)
{
    // The manager ended the press without a release. The drag ends as on a release, and
    // FinishMeasureDragIfReleased then ends a measure drag. The active tool gets the release at the
    // last pointer position, so a tool's press (a brush stroke) ends too.
    m_CameraGesture.EndPress(ev.Button);
    if (!m_CameraGesture.Dragging)
        EndCameraDragTracking();
    SceneViewController* controller = m_Binding.Controller;
    if (!controller || ev.Button != kLeftButton || m_MeasureSettings.Enabled)
        return;
    using namespace Editor::SceneTools;
    controller->GetToolContext().HandlePointerEvent(
        MakePointerEvent(*this, *controller, m_PointerLocal, ev, PointerButton::Left, PointerPhase::Up));
}

void SceneViewport::OnMouseMove(UIEvent& ev)
{
    const Mathematics::Vector2 local = LocalPointer(*this, ev);
    // A captured move can be outside the pane.
    m_PointerInside = ContainsPoint(ev.X, ev.Y);
    if (m_PointerInside)
        m_PointerLocal = local;
    SceneViewportHost* host = m_Binding.Host;
    if (host && m_CameraGesture.Dragging)
        ActivateInHost();
    else if (host)
        host->HoverViewport(*this, true);

    SceneViewController* controller = m_Binding.Controller;
    if (!controller)
        return;
    if (m_RulerOverlay)
        m_RulerOverlay->SetCursor(local.x, local.y, true);

    m_CameraGesture.TrackPointer(Mathematics::Vector2(ev.X, ev.Y));
    // Alt and the primary modifier can change after the press: the camera mode follows them.
    m_CameraGesture.UpdateModifiers((ev.Mods & Input::kModAlt) != 0, Input::IsPrimaryShortcutModifier(ev.Mods),
                                    controller->UsesFixedViewPanControls(), host && host->IsPanHoldDown());

    if (HandleMeasurePointerMove(*controller, ev))
        return;
    if (ApplyImmediatePan(ev))
        return;
    if (m_MeasureSettings.Enabled)
        return;

    using namespace Editor::SceneTools;
    if (!m_CameraGesture.Dragging)
    {
        const ScenePointerEvent hoverEv =
            MakePointerEvent(*this, *controller, local, ev, PointerButton::None, PointerPhase::Move);
        controller->HandleHoverDetection(hoverEv);
        controller->GetToolContext().HandlePointerEvent(hoverEv);
        return;
    }
    if (m_CameraGesture.DragButton != kLeftButton)
        return;
    GE_CPU_PROFILE_SCOPE("SceneViewport.DragMouseMove");
    controller->GetToolContext().HandlePointerEvent(
        MakePointerEvent(*this, *controller, local, ev, PointerButton::Left, PointerPhase::Move));
}

void SceneViewport::OnMouseEnter(UIEvent&)
{
    if (m_Binding.Host)
        m_Binding.Host->HoverViewport(*this, true);
}

void SceneViewport::OnMouseLeave(UIEvent&)
{
    // A measure drag lives on past the edge: the captured release ends it.
    m_PointerInside = false;
    if (m_Binding.Host)
        m_Binding.Host->HoverViewport(*this, false);
    if (m_RulerOverlay)
        m_RulerOverlay->SetCursor(0.0f, 0.0f, false);
    if (SceneViewController* controller = m_Binding.Controller)
    {
        if (Editor::SceneTools::ISceneTool* tool = controller->GetToolContext().GetActiveTool())
            tool->OnPointerLeave();
    }
}

void SceneViewport::OnScroll(UIEvent& ev)
{
    ActivateInHost();
    SceneViewController* controller = m_Binding.Controller;
    const float dy = ev.ScrollY;
    if (!controller || dy == 0.0f)
        return;

    const Mathematics::Vector2 local = LocalPointer(*this, ev);
    const float viewW = GetLayoutWidth();
    const float viewH = GetLayoutHeight();
    // Ctrl/Cmd + wheel cycles the pick candidates under the pointer.
    if ((ev.Mods & (Input::kModControl | Input::kModSuper)) != 0)
    {
        controller->CycleEntityUnderCursor(local.x, local.y, viewW, viewH, dy > 0.0f ? 1 : -1);
        ev.Stop();
        return;
    }

    const Editor::SceneViewSettings& settings = Editor::SceneViewSettings::Get();
    if (!settings.GetScrollWheelDollyEnabled())
        return;
    const bool reversed = settings.GetScrollWheelDollyReversed();
    // Pixel-perfect 2D: one discrete scale step per wheel event, the world point under the pointer anchored.
    // 2D zooms opposite to 3D: a wheel toward the content zooms out.
    if (controller->Is2DMode() && settings.GetPixelPerfect2D())
    {
        const int step = (dy > 0.0f) != reversed ? 1 : -1;
        controller->ZoomPixelPerfectAtCursor(step, local.x, local.y, viewW, viewH);
        ev.Stop();
        return;
    }
    if (controller->IsOrthographic() && !controller->Is2DMode())
    {
        controller->ZoomOrthographicStep((dy > 0.0f) != reversed ? 1 : -1);
        ev.Stop();
        return;
    }

    float deltaY = -dy * kScrollToDollyScale;
    if (reversed)
        deltaY = -deltaY;
    if (controller->Is2DMode())
        deltaY = -deltaY;
    const float dollyMultiplier = AdvanceDollySpeedMultiplier(deltaY, m_DollyIdleSeconds);
    controller->UpdateDolly(deltaY * dollyMultiplier);
    // Stopped, so a parent scroll view does not scroll too.
    ev.Stop();
}

void SceneViewport::OnKeyDown(UIEvent& ev)
{
    for (auto* target = ev.Target; target && target != this; target = target->GetParent())
        if (target->GetAsTextInput())
            return;
    SceneViewportHost* host = m_Binding.Host;
    if (host)
    {
        ActivateInHost();
        if (host->HandleViewportKey(*this, ev, true))
        {
            ev.Stop();
            return;
        }
    }
    SceneViewController* controller = m_Binding.Controller;
    if (!controller || m_CameraGesture.IsInteracting())
        return;
    // The active tool sees a key before the camera keys: a key it uses does not also move the camera.
    if (controller->GetToolContext().HandleKeyEvent(MakeKeyEvent(ev, true)))
    {
        ev.Stop();
        return;
    }
    if (HandleCameraKey(*controller, ev))
        ev.Stop();
}

void SceneViewport::OnKeyUp(UIEvent& ev)
{
    // A release never changes the active pane.
    if (m_Binding.Host && m_Binding.Host->HandleViewportKey(*this, ev, false))
    {
        ev.Stop();
        return;
    }
    if (SceneViewController* controller = m_Binding.Controller)
        controller->GetToolContext().HandleKeyEvent(MakeKeyEvent(ev, false));
}

void SceneViewport::UpdateDecalGuideLabels()
{
    using namespace Editor::SceneTools;
    auto* controller = m_Binding.Controller;
    std::array<TransformTool::DecalGuideLabel, 3> guides{};
    if (controller && controller->AreGizmosVisible() && controller->AreTransformGizmosVisible())
    {
        const auto* tool = controller->GetTransformTool();
        if (tool && controller->GetToolContext().GetActiveTool() == tool)
            guides = tool->GetDecalGuideLabels();
    }

    ScenePointerEvent view{};
    view.viewW = GetLayoutWidth();
    view.viewH = GetLayoutHeight();
    std::array<Mathematics::Vector2, 3> anchors{};
    if (std::any_of(guides.begin(), guides.end(), [](const auto& g) { return g.Visible; }))
    {
        controller->PopulatePointerCameraState(view);
        for (size_t i = 0; i < guides.size(); ++i)
        {
            auto& at = anchors[i];
            guides[i].Visible = guides[i].Visible && ProjectWorldToView(view, guides[i].Anchor, at) &&
                at.x >= 0 && at.y >= 0 && at.x <= view.viewW && at.y <= view.viewH;
        }
    }

    std::array<Mathematics::Rect, 3> placed{};
    constexpr std::array<const char*, 3> names{"Feather", "Start angle", "End angle"};
    for (size_t i = 0; i < guides.size(); ++i)
    {
        auto* label = m_DecalGuideLabels[i];
        if (!label)
            continue;
        label->Style().Set(Style::Display, guides[i].Visible ? DisplayMode::Flex : DisplayMode::None);
        if (!guides[i].Visible)
            continue;
        const auto caption = std::string(names[i]) + " " + std::to_string(guides[i].Value) + (i == 0 ? "%" : "°");
        if (label->GetText() != caption)
            label->SetText(caption);
        const float width = label->GetLayoutWidth();
        const float height = label->GetLayoutHeight();
        if (width <= 0 || height <= 0)
            continue;
        const auto at = anchors[i];
        const float left = at.x - width - 12, right = at.x + 12;
        const float above = at.y - height - 8, below = at.y + 8;
        const float nearX = i == 2 ? right : left, farX = i == 2 ? left : right;
        const std::array<Mathematics::Vector2, 4> offsets{{{nearX, above}, {nearX, below}, {farX, above}, {farX, below}}};
        // Prefer a free quadrant of the knob; keep every pill inside its own pane.
        int bestScore = 100;
        for (const auto& offset : offsets)
        {
            const Mathematics::Rect box{std::round(std::clamp(offset.x, 0.0f, std::max(0.0f, view.viewW - width))),
                                        std::round(std::clamp(offset.y, 0.0f, std::max(0.0f, view.viewH - height))),
                                        width, height};
            int score = 0;
            for (size_t j = 0; j < guides.size(); ++j)
            {
                if (guides[j].Visible && box.Overlaps({anchors[j].x - 6, anchors[j].y - 6, 12, 12}))
                    ++score;
                if (j < i && !placed[j].IsEmpty() && box.Overlaps(placed[j].Inflated(2)))
                    score += 4;
            }
            if (score < bestScore)
            {
                placed[i] = box;
                bestScore = score;
            }
            if (score == 0)
                break;
        }
        label->Style().Set(Style::PositionLeft, StyleLength::Px(placed[i].X))
                      .Set(Style::PositionTop, StyleLength::Px(placed[i].Y));
    }
}

void SceneViewport::TickOverlays()
{
    UpdateDecalGuideLabels();
    if (m_RotationGizmo)
        m_RotationGizmo->Tick();
    if (m_RulerOverlay)
        m_RulerOverlay->Tick();
    if (m_MeasureOverlay)
        m_MeasureOverlay->Tick();
}

const UIElement* SceneViewport::GetRotationGizmo() const
{
    return m_RotationGizmo;
}

void SceneViewport::Activate()
{
    ActivateInHost();
    // The editor's input actions drive the camera keys (WASD). A focused pane would take those keys in the
    // UI manager first. An explicit empty focus also stops the press from focusing the pane.
    if (UIManager* ui = GetOwnerManager())
        ui->SetFocusById("");
}

bool SceneViewport::HandleMeasurePointerDown(SceneViewController& controller, UIEvent& ev)
{
    if (!m_MeasureSettings.Enabled || !m_MeasureOverlay || ev.Button != kLeftButton)
        return false;

    using namespace Editor::SceneTools;
    const Mathematics::Vector2 local = ClampToPane(*this, LocalPointer(*this, ev));
    const ScenePointerEvent toolEv =
        MakePointerEvent(*this, controller, local, ev, PointerButton::Left, PointerPhase::Down);
    // A press on a measure end leaves the measure tool, so the move tool can drag the end's entity.
    if (controller.HasMeasureEndpointAtPointer(toolEv))
    {
        m_MeasureDragActive = false;
        if (m_Binding.Host)
            m_Binding.Host->ExitMeasureTool(controller);
        controller.GetToolContext().HandlePointerEvent(toolEv);
        ev.Stop();
        return true;
    }

    m_MeasureDragActive = true;
    m_MeasureDragIs2D = controller.Is2DMode();
    m_MeasureDragStart = MeasurePointFromPointer(controller, toolEv);
    m_MeasureDragEnd = m_MeasureDragStart;
    m_MeasureOverlay->BeginMeasure(local.x, local.y, m_MeasureDragStart, m_MeasureDragIs2D, toolEv.shift);
    ev.Stop();
    return true;
}

bool SceneViewport::HandleMeasurePointerMove(SceneViewController& controller, UIEvent& ev)
{
    if (!m_MeasureSettings.Enabled || !m_MeasureDragActive || !m_MeasureOverlay)
        return false;

    using namespace Editor::SceneTools;
    const Mathematics::Vector2 local = ClampToPane(*this, LocalPointer(*this, ev));
    const ScenePointerEvent toolEv =
        MakePointerEvent(*this, controller, local, ev, PointerButton::Left, PointerPhase::Move);
    m_MeasureDragEnd = MeasurePointFromPointer(controller, toolEv);
    m_MeasureOverlay->UpdateMeasure(local.x, local.y, m_MeasureDragEnd, toolEv.shift);
    ev.Stop();
    return true;
}

bool SceneViewport::HandleMeasurePointerUp(SceneViewController& controller, UIEvent& ev)
{
    if (!m_MeasureSettings.Enabled || !m_MeasureDragActive || ev.Button != kLeftButton)
        return false;

    using namespace Editor::SceneTools;
    const Mathematics::Vector2 local = ClampToPane(*this, LocalPointer(*this, ev));
    const ScenePointerEvent toolEv =
        MakePointerEvent(*this, controller, local, ev, PointerButton::Left, PointerPhase::Up);
    m_MeasureDragEnd = MeasurePointFromPointer(controller, toolEv);
    if (m_MeasureOverlay)
        m_MeasureOverlay->UpdateMeasure(local.x, local.y, m_MeasureDragEnd, toolEv.shift);
    FinishMeasureDrag(true);
    ev.Stop();
    return true;
}

void SceneViewport::FinishMeasureDrag(bool createEntity)
{
    if (!m_MeasureDragActive)
        return;
    m_MeasureDragActive = false;
    if (m_MeasureOverlay)
        m_MeasureOverlay->EndMeasure();
    ECS::World* world = GetWorld();
    if (!createEntity || !m_MeasureSettings.CreateEntities || !world)
        return;
    SceneViewportEdits edits(*world, m_Binding);
    const ECS::EntityHandle entity = edits.CreateMeasure(m_MeasureDragStart, m_MeasureDragEnd, m_MeasureDragIs2D,
                                                         Editor::SceneViewSettings::Get().GetMeasureColor());
    if (entity.IsValid())
        m_Binding.Controller->OnEntityPicked(entity);
}

bool SceneViewport::AcceptsPayload(UI::Interaction::PayloadTypeId typeId) const
{
    return m_Drop->AcceptsPayload(typeId);
}

bool SceneViewport::HitTestDropTarget(float x, float y, UI::Interaction::DropHit& out) const
{
    return m_Drop->HitTestDropTarget(x, y, out);
}

UI::Interaction::DropFeedback SceneViewport::CanDrop(const UI::Interaction::DropRequest& request) const
{
    return m_Drop->CanDrop(request);
}

void SceneViewport::PerformDrop(const UI::Interaction::DropRequest& request)
{
    m_Drop->PerformDrop(request);
}

void SceneViewport::SetDropPreview(const UI::Interaction::DropPreviewState& state)
{
    m_Drop->SetDropPreview(state);
}

bool SceneViewport::PollDragPreviewDownload()
{
    return m_Drop->PollDragPreviewDownload();
}

} // namespace GameEngine

namespace RegisterWidgets
{
static auto s_reg_sceneViewport =
    GameEngine::UIRegistration::RegisterWithFactory<GameEngine::SceneViewport>(
        "SceneViewport", []() { return std::make_unique<GameEngine::SceneViewport>(); })
        .Attr("slot", &GameEngine::SceneViewport::SetSlot)
        .TagAlias("sceneviewport");
} // namespace RegisterWidgets
