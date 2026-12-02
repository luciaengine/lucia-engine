#include "Gamepad/ControllerMapping/ControllerMapping.h"

#include <algorithm>

namespace GameEngine::Input
{
namespace
{

using Reading = ControllerMapping::Reading;
using Source = ControllerMapping::Source;

bool ButtonDown(const Source& source, const Reading& reading)
{
    return source.Index < reading.Buttons.size() && reading.Buttons[source.Index];
}

float ReadFullAxis(const Source& source, const Reading& reading, float startValue, float endValue)
{
    if (source.Index >= reading.Axes.size())
        return 0.0f;
    const float raw = std::clamp(reading.Axes[source.Index], -1.0f, 1.0f);
    const float directed = source.Inverted ? -raw : raw;
    if (startValue == -1.0f && endValue == 1.0f)
        return directed;
    return startValue + (directed + 1.0f) * 0.5f * (endValue - startValue);
}

// A missing control or a released digital control leaves the destination at neutral.
float ReadAxisRange(const Source& source, const Reading& reading, float startValue, float endValue)
{
    switch (source.SourceKind)
    {
    case Source::Kind::Button:
        return ButtonDown(source, reading) ? endValue : 0.0f;
    case Source::Kind::Hat:
        return source.Index < reading.Hats.size() && (reading.Hats[source.Index] & source.HatMask) != 0
                   ? endValue
                   : 0.0f;
    case Source::Kind::Axis:
    {
        if (source.Range == Source::AxisRange::Full)
            return ReadFullAxis(source, reading, startValue, endValue);
        if (source.Index >= reading.Axes.size())
            return 0.0f;
        const float raw = std::clamp(reading.Axes[source.Index], -1.0f, 1.0f);
        const float half = source.Range == Source::AxisRange::Positive ? raw : -raw;
        if (half < 0.0f)
            return startValue;
        const float fraction = source.Inverted ? 1.0f - half : half;
        return startValue + fraction * (endValue - startValue);
    }
    case Source::Kind::None:
        return 0.0f;
    }
    return 0.0f;
}

bool IsTrigger(int axis)
{
    return axis == static_cast<int>(GamepadAxis::LeftTrigger) || axis == static_cast<int>(GamepadAxis::RightTrigger);
}

bool IsStickY(int axis)
{
    return axis == static_cast<int>(GamepadAxis::LeftY) || axis == static_cast<int>(GamepadAxis::RightY);
}

} // namespace

void ControllerMapping::Apply(const Reading& reading, GamepadFrame::Slot& slot) const
{
    slot.connected = true;
    for (int button = 0; button < kGamepadButtonCount; ++button)
    {
        const Source& source = Buttons[button];
        if (source.SourceKind == Source::Kind::Button)
            slot.buttons[button] = ButtonDown(source, reading);
        else
            slot.buttons[button] = ReadAxisRange(source, reading, -1.0f, 1.0f) > 0.0f;
    }

    for (int axis = 0; axis < kGamepadAxisCount; ++axis)
    {
        // A trigger reads 0 to 1; a stick reads -1 to 1.
        const float restValue = IsTrigger(axis) ? 0.0f : -1.0f;
        float value = 0.0f;
        const Source& source = Axes[axis];
        if (source.SourceKind == Source::Kind::Axis && source.Range == Source::AxisRange::Full)
            value = ReadFullAxis(source, reading, restValue, 1.0f);
        else if (source.SourceKind != Source::Kind::None)
            value = ReadAxisRange(source, reading, restValue, 1.0f);
        else
        {
            value = ReadAxisRange(PositiveHalfAxes[axis], reading, 0.0f, 1.0f) +
                    ReadAxisRange(NegativeHalfAxes[axis], reading, 0.0f, -1.0f);
            value = std::clamp(value, restValue, 1.0f);
        }
        // The database reads a stick +Y down; GamepadAxis reads it +Y up.
        slot.axes[axis] = IsStickY(axis) ? -value : value;
    }
}

} // namespace GameEngine::Input
