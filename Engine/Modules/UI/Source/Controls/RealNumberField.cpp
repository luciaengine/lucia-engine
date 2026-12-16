#include "UI/Controls/RealNumberField.h"

#include "Input/InputSystem.h"
#include "Input/KeyCodes.h"
#include "UI/Interaction/ValueDragScrub.h"
#include "UI/UIManager.h"

namespace GameEngine::RealNumberFieldDetail {

float32 DragToChangeDelta(UIElement* element, float32 deltaX, int eventMods)
{
    const int mods = UI::ResolveDragModifierKeys(element, eventMods);
    return static_cast<float32>(static_cast<float64>(deltaX) * UI::DragModifierScale(mods) *
                                kDragToChangeBaseSensitivity);
}

bool DragToChangeSnapsToWholeNumbers(UIElement* element, int eventMods)
{
    const int mods = UI::ResolveDragModifierKeys(element, eventMods);
    return Input::IsPrimaryShortcutModifier(mods) && (mods & Input::kModControl) == 0;
}

} // namespace GameEngine::RealNumberFieldDetail
