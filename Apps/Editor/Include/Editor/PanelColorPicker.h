#pragma once

#include "InspectorRegistry.h"

namespace GameEngine::Editor
{
/// Implement on a package dock panel to receive the same picker as the Inspector.
class IPanelColorPicker
{
public:
    virtual ~IPanelColorPicker() = default;
    virtual void SetOpenColorPickerWindow(OpenColorPickerWindowFn open) = 0;
};
}
