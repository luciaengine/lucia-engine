#pragma once

#include "Types/Types.h"

#include <optional>
#include <string_view>

namespace GameEngine::Animation
{

/// The 52 standard facial blendshape channels in lower-camel-case order.
/// New entries must never reorder or reassign existing integer values.
enum class FacialChannel : uint8
{
    EyeBlinkLeft = 0,
    EyeLookDownLeft,
    EyeLookInLeft,
    EyeLookOutLeft,
    EyeLookUpLeft,
    EyeSquintLeft,
    EyeWideLeft,

    EyeBlinkRight,
    EyeLookDownRight,
    EyeLookInRight,
    EyeLookOutRight,
    EyeLookUpRight,
    EyeSquintRight,
    EyeWideRight,

    JawForward,
    JawLeft,
    JawRight,
    JawOpen,

    MouthClose,
    MouthFunnel,
    MouthPucker,
    MouthLeft,
    MouthRight,
    MouthSmileLeft,
    MouthSmileRight,
    MouthFrownLeft,
    MouthFrownRight,
    MouthDimpleLeft,
    MouthDimpleRight,
    MouthStretchLeft,
    MouthStretchRight,
    MouthRollLower,
    MouthRollUpper,
    MouthShrugLower,
    MouthShrugUpper,
    MouthPressLeft,
    MouthPressRight,
    MouthLowerDownLeft,
    MouthLowerDownRight,
    MouthUpperUpLeft,
    MouthUpperUpRight,

    BrowDownLeft,
    BrowDownRight,
    BrowInnerUp,
    BrowOuterUpLeft,
    BrowOuterUpRight,

    CheekPuff,
    CheekSquintLeft,
    CheekSquintRight,

    NoseSneerLeft,
    NoseSneerRight,

    TongueOut,

    Count
};

inline constexpr size_t kFacialChannelCount = static_cast<size_t>(FacialChannel::Count);
static_assert(kFacialChannelCount == 52u, "FacialChannel must enumerate exactly 52 standard blendshape channels");

/// Stable lower-camel-case channel name, or "" for out-of-range values.
const char* FacialChannelToString(FacialChannel channel);

/// Exact case-sensitive lookup. Returns std::nullopt for unknown names.
std::optional<FacialChannel> FacialChannelFromString(std::string_view name);

/// Case-insensitive ASCII lookup matching exact names without punctuation changes.
std::optional<FacialChannel> FacialChannelFromStringInsensitive(std::string_view name);

} // namespace GameEngine::Animation
