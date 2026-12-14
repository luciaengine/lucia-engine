#include "DebugServer/ScrollTargetResolution.h"

#include "UI/Controls/Mount.h"
#include "UI/Controls/ScrollView.h"

namespace GameEngine
{
ScrollView* ResolveScrollTarget(UIElement* element)
{
    if (!element)
        return nullptr;
    if (auto* scroll = dynamic_cast<ScrollView*>(element))
        return scroll;
    // The panel content of a mount lives in the mount's target, which the
    // docking model owns; the mount node's own children stay in the walk so
    // a ScrollView placed under the mount node still resolves.
    if (auto* mount = dynamic_cast<Mount*>(element))
    {
        if (ScrollView* found = ResolveScrollTarget(mount->GetTarget()))
            return found;
    }
    for (auto& child : element->GetChildren())
    {
        if (ScrollView* found = ResolveScrollTarget(child.get()))
            return found;
    }
    return nullptr;
}
} // namespace GameEngine
