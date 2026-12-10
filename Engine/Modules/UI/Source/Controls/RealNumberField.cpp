#include "UI/Controls/RealNumberField.h"

#include "Input/InputSystem.h"
#include "Input/KeyCodes.h"
#include "UI/UIManager.h"

namespace GameEngine::RealNumberFieldDetail {
namespace {

// Same pixel-to-value scale as InspectorDrag::kInspectorDragFloatSensitivity
// so graph value boxes and inspector labels feel identical.
constexpr float32 kDragToChangeSensitivity = 0.03f;
constexpr float32 kDragToChangeFineScale = 0.1f;

int DragModifierKeys(UIElement* element)
{
    if (UIManager* owner = element ? element->GetOwnerManager() : nullptr)
        return owner->GetModifierKeys();
    return 0;
}

} // namespace

float32 DragToChangeDelta(UIElement* element, float32 deltaX)
{
    float32 adjustedDeltaX = deltaX;
    if ((DragModifierKeys(element) & Input::kModShift) != 0)
        adjustedDeltaX *= kDragToChangeFineScale;
    return adjustedDeltaX * kDragToChangeSensitivity;
}

bool DragToChangeSnapsToWholeNumbers(UIElement* element)
{
    return Input::IsPrimaryShortcutModifier(DragModifierKeys(element));
}

} // namespace GameEngine::RealNumberFieldDetail
