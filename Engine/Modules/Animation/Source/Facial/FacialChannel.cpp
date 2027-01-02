#include "Animation/Facial/FacialChannel.h"

#include "Types/StringUtils.h"

#include <array>

namespace GameEngine::Animation
{
namespace
{

constexpr std::array<const char*, kFacialChannelCount> kFacialChannelNames = {
    "eyeBlinkLeft",
    "eyeLookDownLeft",
    "eyeLookInLeft",
    "eyeLookOutLeft",
    "eyeLookUpLeft",
    "eyeSquintLeft",
    "eyeWideLeft",

    "eyeBlinkRight",
    "eyeLookDownRight",
    "eyeLookInRight",
    "eyeLookOutRight",
    "eyeLookUpRight",
    "eyeSquintRight",
    "eyeWideRight",

    "jawForward",
    "jawLeft",
    "jawRight",
    "jawOpen",

    "mouthClose",
    "mouthFunnel",
    "mouthPucker",
    "mouthLeft",
    "mouthRight",
    "mouthSmileLeft",
    "mouthSmileRight",
    "mouthFrownLeft",
    "mouthFrownRight",
    "mouthDimpleLeft",
    "mouthDimpleRight",
    "mouthStretchLeft",
    "mouthStretchRight",
    "mouthRollLower",
    "mouthRollUpper",
    "mouthShrugLower",
    "mouthShrugUpper",
    "mouthPressLeft",
    "mouthPressRight",
    "mouthLowerDownLeft",
    "mouthLowerDownRight",
    "mouthUpperUpLeft",
    "mouthUpperUpRight",

    "browDownLeft",
    "browDownRight",
    "browInnerUp",
    "browOuterUpLeft",
    "browOuterUpRight",

    "cheekPuff",
    "cheekSquintLeft",
    "cheekSquintRight",

    "noseSneerLeft",
    "noseSneerRight",

    "tongueOut",
};

} // namespace

const char* FacialChannelToString(FacialChannel channel)
{
    const size_t idx = static_cast<size_t>(channel);
    if (idx >= kFacialChannelNames.size())
        return "";
    return kFacialChannelNames[idx];
}

std::optional<FacialChannel> FacialChannelFromString(std::string_view name)
{
    for (size_t i = 0u; i < kFacialChannelNames.size(); ++i)
    {
        if (name == kFacialChannelNames[i])
            return static_cast<FacialChannel>(i);
    }
    return std::nullopt;
}

std::optional<FacialChannel> FacialChannelFromStringInsensitive(std::string_view name)
{
    for (size_t i = 0u; i < kFacialChannelNames.size(); ++i)
    {
        if (EqualsIgnoreCase(name, kFacialChannelNames[i]))
            return static_cast<FacialChannel>(i);
    }
    return std::nullopt;
}

} // namespace GameEngine::Animation
