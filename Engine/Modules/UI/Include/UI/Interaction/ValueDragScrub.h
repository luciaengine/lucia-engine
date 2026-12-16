#pragma once

#include "Input/InputSystem.h"
#include "Types/Types.h"
#include "UI/UIElement.h"
#include "UI/UIManager.h"

#include <algorithm>
#include <chrono>
#include <cmath>

namespace GameEngine::UI
{

inline constexpr float64 kDragScrubFineScale = 0.1;
inline constexpr float64 kDragScrubFastScale = 10.0;
inline constexpr float64 kDragScrubSliderFastScale = 4.0;
inline constexpr float kDragScrubVelocityStartPxPerSec = 180.0f;
inline constexpr float kDragScrubVelocityRefPxPerSec = 600.0f;
inline constexpr float64 kDragScrubVelocityGain = 1.5;
inline constexpr float64 kDragScrubVelocityPower = 1.35;
inline constexpr float64 kDragScrubVelocityMaxScale = 6.0;
inline constexpr float kDragScrubMinDtSeconds = 0.001f;
inline constexpr float kDragScrubPauseResetDtSeconds = 0.25f;

inline int ResolveDragModifierKeys(const UIElement* element, int eventMods = 0)
{
    const int managerMods = (element && element->GetOwnerManager()) ? element->GetOwnerManager()->GetModifierKeys() : 0;
    return eventMods | managerMods;
}

inline float64 DragModifierScale(int mods, float64 fastScale = kDragScrubFastScale)
{
    if ((mods & Input::kModShift) != 0)
        return kDragScrubFineScale;
    if ((mods & Input::kModControl) != 0)
        return fastScale;
    return 1.0;
}

inline float64 DragVelocityScale(float speedPxPerSec)
{
    if (speedPxPerSec <= kDragScrubVelocityStartPxPerSec)
        return 1.0;
    const float64 normalized = static_cast<float64>(speedPxPerSec - kDragScrubVelocityStartPxPerSec) /
                               static_cast<float64>(kDragScrubVelocityRefPxPerSec);
    return std::min(1.0 + kDragScrubVelocityGain * std::pow(normalized, kDragScrubVelocityPower),
                    kDragScrubVelocityMaxScale);
}

/// Incremental numeric drag integrator with Shift (0.1x) / Control (10x or 4x)
/// modifiers and smooth velocity-based nonlinear acceleration.
struct ValueDragScrub
{
    float64 StartValue = 0.0;
    float64 CurrentValue = 0.0;
    float LastX = 0.0f;
    std::chrono::steady_clock::time_point LastMoveTime{};
    bool HasLastMoveTime = false;
    float SmoothedSpeedPxPerSec = 0.0f;
    bool Begun = false;

    void Reset(float startX, float64 startValue)
    {
        StartValue = startValue;
        CurrentValue = startValue;
        LastX = startX;
        LastMoveTime = {};
        HasLastMoveTime = false;
        SmoothedSpeedPxPerSec = 0.0f;
        Begun = false;
    }

    bool Advance(float x, float thresholdPx, int mods, float64 baseSensitivity,
                 bool allowVelocityAccel = true, float64 fastScale = kDragScrubFastScale,
                 float dtSecondsOverride = -1.0f)
    {
        if (!Begun)
        {
            const float totalDelta = x - LastX;
            if (std::fabs(totalDelta) <= thresholdPx)
                return false;
            Begun = true;
            LastX = x;
            LastMoveTime = std::chrono::steady_clock::now();
            HasLastMoveTime = true;
            SmoothedSpeedPxPerSec = 0.0f;
            const float64 modScale = DragModifierScale(mods, fastScale);
            if (modScale == 1.0)
                CurrentValue += static_cast<float64>(totalDelta * static_cast<float>(baseSensitivity));
            else
                CurrentValue += static_cast<float64>(totalDelta) * baseSensitivity * modScale;
            return true;
        }

        const float stepX = x - LastX;
        LastX = x;

        float dt = 0.0f;
        if (dtSecondsOverride >= 0.0f)
        {
            dt = dtSecondsOverride;
            HasLastMoveTime = true;
        }
        else
        {
            const auto now = std::chrono::steady_clock::now();
            if (HasLastMoveTime)
                dt = std::chrono::duration<float>(now - LastMoveTime).count();
            LastMoveTime = now;
            HasLastMoveTime = true;
        }

        const bool fine = (mods & Input::kModShift) != 0;
        float64 velocityScale = 1.0;
        if (dt > kDragScrubPauseResetDtSeconds || fine || !allowVelocityAccel)
        {
            SmoothedSpeedPxPerSec = 0.0f;
        }
        else if (dt >= kDragScrubMinDtSeconds)
        {
            const float speed = std::fabs(stepX) / dt;
            SmoothedSpeedPxPerSec =
                SmoothedSpeedPxPerSec > 0.0f ? (SmoothedSpeedPxPerSec * 0.55f + speed * 0.45f) : speed;
            velocityScale = DragVelocityScale(SmoothedSpeedPxPerSec);
        }

        const float64 modScale = DragModifierScale(mods, fastScale);
        if (modScale == 1.0 && velocityScale == 1.0)
            CurrentValue += static_cast<float64>(stepX * static_cast<float>(baseSensitivity));
        else
            CurrentValue += static_cast<float64>(stepX) * baseSensitivity * modScale * velocityScale;
        return true;
    }

    void ClampCurrent(float64 minValue, float64 maxValue)
    {
        CurrentValue = std::clamp(CurrentValue, minValue, maxValue);
    }
};

} // namespace GameEngine::UI
