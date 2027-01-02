#pragma once

#include "Types/StringUtils.h"
#include "Types/Types.h"

#include <string_view>
#include <type_traits>

namespace GameEngine::Components
{

/// Trivially copyable ECS component driving 52-channel facial animation weights
/// onto MorphTargetWeights and optional articulated face indicator transforms,
/// exposing full upstream Audio2Face-3D skin, tongue, teeth, eyes, 10-axis
/// Audio2Emotion post-processing, and PGD blendshape solver parameters.
struct Audio2Face
{
    // Transport, audio input, and feature switches (8 bytes packed, no padding holes).
    bool Enabled = true;
    bool Playing = true;
    bool Looping = true;
    bool UseSyntheticSpeech = true;
    bool DriveChildFaceRig = true;
    bool EnableMicroSaccades = true;
    bool EnablePreferredEmotion = false;
    uint8 PadFlags = 0u;

    // Transport and export timing.
    float PlaybackTime = 0.0f;
    float ExportFps = 30.0f;

    // Skin Post-Processing (AnimatorSkinParams).
    float SkinStrength = 1.0f;
    float UpperFaceStrength = 1.0f;
    float LowerFaceStrength = 1.0f;
    float UpperFaceSmoothing = 0.001f;
    float LowerFaceSmoothing = 0.0023f;
    float FaceMaskLevel = 0.6f;
    float FaceMaskSoftness = 0.0085f;
    float BlinkStrength = 1.0f;
    float BlinkOffset = 0.0f;
    float EyelidOpenOffset = 0.0f;
    float LipOpenOffset = 0.0f;

    // Tongue & Teeth Post-Processing (AnimatorTongueParams & AnimatorTeethParams).
    float TongueStrength = 1.0f;
    float TongueHeightOffset = 0.0f;
    float TongueDepthOffset = 0.0f;
    float LowerTeethStrength = 1.0f;
    float LowerTeethHeightOffset = 0.0f;
    float LowerTeethDepthOffset = 0.0f;

    // Eyes Post-Processing (AnimatorEyesParams).
    float EyeballsStrength = 1.0f;
    float SaccadeStrength = 0.6f;
    float LeftEyeRotOffsetX = 0.0f;
    float LeftEyeRotOffsetY = 0.0f;
    float RightEyeRotOffsetX = 0.0f;
    float RightEyeRotOffsetY = 0.0f;
    int32 SaccadeSeed = 0;
    float BlinkRatePerMin = 16.0f;

    // Audio2Emotion Post-Processing (PostProcessParams) + all 10 upstream emotions.
    float EmotionStrength = 0.6f;
    float EmotionContrast = 1.0f;
    int32 MaxEmotions = 3;
    float LiveBlendCoef = 0.7f;
    float LiveTransitionTime = 0.5f;
    float PreferredEmotionStrength = 0.5f;

    float EmotionAmazement = 0.0f;
    float EmotionAnger = 0.0f;
    float EmotionCheekiness = 0.0f;
    float EmotionDisgust = 0.0f;
    float EmotionFear = 0.0f;
    float EmotionGrief = 0.0f;
    float EmotionJoy = 0.25f;
    float EmotionOutOfBreath = 0.0f;
    float EmotionPain = 0.0f;
    float EmotionSadness = 0.0f;

    // Blendshape Solver (BlendshapeSolver).
    float Gain = 3.2f;
    float RegularizationL1 = 0.05f;
    float RegularizationL2 = 0.08f;
    float SymmetryCoupling = 0.65f;
    float TemporalSmoothing = 0.15f;
    float TemplateBBSize = 54.7f;
    float StrengthLiveliness = 1.0f;
    float AttackSmoothing = 0.25f;
    float ReleaseSmoothing = 0.55f;

    // File and external microservice bridge paths.
    char WavPath[256] = "";
    char EndpointUrl[128] = "";

    // Runtime-updated readouts (not serialized).
    float OutJawOpen = 0.0f;
    float OutMouthFunnel = 0.0f;
    float OutMouthPucker = 0.0f;
    float OutSmileAvg = 0.0f;
    float OutFrownAvg = 0.0f;
    float OutMouthClose = 0.0f;
    float OutBlinkAvg = 0.0f;
    float OutEyeWideAvg = 0.0f;
    float OutEyeSquintAvg = 0.0f;
    float OutLeftEyeYaw = 0.0f;
    float OutLeftEyePitch = 0.0f;
    float OutRightEyeYaw = 0.0f;
    float OutRightEyePitch = 0.0f;
    float OutBrowInnerUp = 0.0f;
    float OutBrowOuterUpAvg = 0.0f;
    float OutBrowDownAvg = 0.0f;
    float OutCheekPuff = 0.0f;
    float OutCheekSquintAvg = 0.0f;
    float OutNoseSneerAvg = 0.0f;
    float OutTongueOut = 0.0f;
    float OutEnergyRms = 0.0f;
    float OutLowerTeethOffsetY = 0.0f;
    float OutLowerTeethOffsetZ = 0.0f;
    float WavDurationSeconds = 0.0f;
    uint32 WavLoadedSamples = 0u;
    uint32 Pad0 = 0u;

    [[nodiscard]] std::string_view GetWavPathView() const { return FixedStringView(WavPath); }
    [[nodiscard]] std::string_view GetEndpointView() const { return FixedStringView(EndpointUrl); }

    void SetWavPath(std::string_view text) { CopyToFixedString(WavPath, text); }
    void SetEndpoint(std::string_view text) { CopyToFixedString(EndpointUrl, text); }
};

static_assert(std::is_trivially_copyable_v<Audio2Face>,
              "Audio2Face must be trivially copyable for ECS");
static_assert(std::is_standard_layout_v<Audio2Face>,
              "Audio2Face must be standard layout for ECS");

} // namespace GameEngine::Components
