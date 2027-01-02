#pragma once

#include "Types/StringUtils.h"
#include "Types/Types.h"

#include <algorithm>
#include <cstring>
#include <string_view>
#include <type_traits>

namespace GameEngine::Components
{

/// Trivially copyable ECS component driving 52-channel facial animation weights
/// onto MorphTargetWeights and optional articulated face indicator transforms.
struct Audio2Face
{
    bool Enabled = true;
    bool UseSyntheticSpeech = true;
    bool DriveChildFaceRig = true;
    bool EnableMicroSaccades = true;

    float Gain = 3.2f;
    float AttackSmoothing = 0.25f;
    float ReleaseSmoothing = 0.55f;
    float RegularizationL2 = 0.08f;
    float SymmetryCoupling = 0.65f;
    float BlinkRatePerMin = 16.0f;
    float EmotionBlend = 0.75f;

    // 6-axis emotion weights
    float EmotionNeutral = 0.60f;
    float EmotionJoy = 0.25f;
    float EmotionAnger = 0.0f;
    float EmotionSadness = 0.0f;
    float EmotionFear = 0.0f;
    float EmotionSurprise = 0.15f;

    float PlaybackTime = 0.0f;

    char WavPath[256] = "";
    char EndpointUrl[128] = "";

    // Runtime-updated readouts (not serialized).
    float OutJawOpen = 0.0f;
    float OutMouthFunnel = 0.0f;
    float OutMouthPucker = 0.0f;
    float OutSmileAvg = 0.0f;
    float OutBrowInnerUp = 0.0f;
    float OutBlinkAvg = 0.0f;
    float OutFrownAvg = 0.0f;
    float OutEnergyRms = 0.0f;
    uint32 WavLoadedSamples = 0u;
    uint32 Pad0 = 0u;

    [[nodiscard]] std::string_view GetWavPathView() const { return FixedStringView(WavPath); }
    [[nodiscard]] std::string_view GetEndpointView() const { return FixedStringView(EndpointUrl); }

    void SetWavPath(std::string_view text)
    {
        const size_t n = std::min(text.size(), sizeof(WavPath) - 1u);
        std::memset(WavPath, 0, sizeof(WavPath));
        if (n > 0u)
            std::memcpy(WavPath, text.data(), n);
    }

    void SetEndpoint(std::string_view text)
    {
        const size_t n = std::min(text.size(), sizeof(EndpointUrl) - 1u);
        std::memset(EndpointUrl, 0, sizeof(EndpointUrl));
        if (n > 0u)
            std::memcpy(EndpointUrl, text.data(), n);
    }
};

static_assert(std::is_trivially_copyable_v<Audio2Face>,
              "Audio2Face must be trivially copyable for ECS");
static_assert(std::is_standard_layout_v<Audio2Face>,
              "Audio2Face must be standard layout for ECS");

} // namespace GameEngine::Components
