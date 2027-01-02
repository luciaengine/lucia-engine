#pragma once

#include "Audio2FaceBridge.h"
#include "Audio2FaceComponent.h"

#include "Animation/Facial/FacialPose.h"
#include "Types/Types.h"

#include <array>
#include <vector>

namespace GameEngine::Audio2Face
{

struct LoadedWavAudio;

inline constexpr size_t kEmotionChannelCount = 10u;

/// Upstream 10-axis Audio2Emotion channel indices (alphabetical order).
enum class Audio2EmotionChannel : uint8
{
    Amazement = 0,
    Anger,
    Cheekiness,
    Disgust,
    Fear,
    Grief,
    Joy,
    OutOfBreath,
    Pain,
    Sadness,
    Count
};

static_assert(static_cast<size_t>(Audio2EmotionChannel::Count) == kEmotionChannelCount,
              "Audio2EmotionChannel must enumerate exactly 10 upstream emotions");

/// Returns the canonical camelCase name of an upstream Audio2Emotion channel.
const char* EmotionChannelToString(Audio2EmotionChannel channel);

/// Ten-axis Audio2Emotion weights driving brow, eye, cheek, nose, jaw, mouth, and tongue expressions.
struct Audio2EmotionWeights
{
    float Amazement = 0.0f;
    float Anger = 0.0f;
    float Cheekiness = 0.0f;
    float Disgust = 0.0f;
    float Fear = 0.0f;
    float Grief = 0.0f;
    float Joy = 0.25f;
    float OutOfBreath = 0.0f;
    float Pain = 0.0f;
    float Sadness = 0.0f;

    std::array<float, kEmotionChannelCount> ToArray() const;
    static Audio2EmotionWeights FromArray(const std::array<float, kEmotionChannelCount>& values);

    void Sanitize();
    void Normalize();
};

/// Upstream Audio2Emotion post-processing parameters (mirrors nva2e::PostProcessParams).
struct EmotionPostProcessParams
{
    float EmotionStrength = 0.6f;          // [0.0, 1.0]
    float EmotionContrast = 1.0f;          // [0.1, 3.0]
    int32 MaxEmotions = 3;                 // [1, 10]
    float LiveBlendCoef = 0.7f;            // [0.0, 1.0]
    float LiveTransitionTime = 0.5f;       // [0.001, 3.0] s
    bool EnablePreferredEmotion = false;
    float PreferredEmotionStrength = 0.5f; // [0.0, 1.0]
};

/// Upstream skin animation / post-processing parameters (mirrors nva2f::AnimatorSkinParams).
struct AnimatorSkinParams
{
    float SkinStrength = 1.0f;         // [0.0, 2.0]
    float UpperFaceStrength = 1.0f;    // [0.0, 2.0]
    float LowerFaceStrength = 1.0f;    // [0.0, 2.0]
    float UpperFaceSmoothing = 0.001f; // [0.001, 0.1] s
    float LowerFaceSmoothing = 0.0023f;// [0.001, 0.1] s
    float FaceMaskLevel = 0.6f;        // [0.0, 1.0]
    float FaceMaskSoftness = 0.0085f;  // [0.001, 0.5]
    float BlinkStrength = 1.0f;        // [0.0, 2.0]
    float BlinkOffset = 0.0f;          // [0.0, 1.0]
    float EyelidOpenOffset = 0.0f;     // [-1.0, 1.0]
    float LipOpenOffset = 0.0f;        // [-0.2, 0.2]
};

/// Upstream tongue animation / post-processing parameters (mirrors nva2f::AnimatorTongueParams).
struct AnimatorTongueParams
{
    float TongueStrength = 1.0f;     // [0.0, 3.0]
    float TongueHeightOffset = 0.0f; // [-3.0, 3.0]
    float TongueDepthOffset = 0.0f;  // [-3.0, 3.0]
};

/// Upstream teeth animation / post-processing parameters (mirrors nva2f::AnimatorTeethParams).
struct AnimatorTeethParams
{
    float LowerTeethStrength = 1.0f;     // [0.0, 2.0]
    float LowerTeethHeightOffset = 0.0f; // [-3.0, 3.0]
    float LowerTeethDepthOffset = 0.0f;  // [-3.0, 3.0]
};

/// Upstream eyes animation / post-processing parameters (mirrors nva2f::AnimatorEyesParams + blink/saccade controls).
struct AnimatorEyesParams
{
    float EyeballsStrength = 1.0f;   // [0.0, 2.0]
    float SaccadeStrength = 0.6f;    // [0.0, 2.0]
    float LeftEyeRotOffsetX = 0.0f;  // [-10.0, 10.0] deg
    float LeftEyeRotOffsetY = 0.0f;  // [-10.0, 10.0] deg
    float RightEyeRotOffsetX = 0.0f; // [-10.0, 10.0] deg
    float RightEyeRotOffsetY = 0.0f; // [-10.0, 10.0] deg
    int32 SaccadeSeed = 0;           // [0, 4999]
    float BlinkRatePerMin = 16.0f;   // [0.0, 40.0]
    bool EnableMicroSaccades = true;
};

/// Auxiliary non-blendshape rig outputs produced alongside the 52-channel FacialPose.
struct AnimatorAuxOutputs
{
    float LeftEyeYawDeg = 0.0f;
    float LeftEyePitchDeg = 0.0f;
    float RightEyeYawDeg = 0.0f;
    float RightEyePitchDeg = 0.0f;
    float LowerTeethOffsetY = 0.0f;
    float LowerTeethOffsetZ = 0.0f;
    float TongueOffsetY = 0.0f;
    float TongueOffsetZ = 0.0f;
};

/// Configuration for the clean-room formant viseme analyzer, PGD blendshape solver, and upstream post-processing.
struct Audio2FaceSolverConfig
{
    float Gain = 3.2f;
    float RegularizationL1 = 0.05f;
    float RegularizationL2 = 0.08f;
    float SymmetryCoupling = 0.65f;
    float TemporalSmoothing = 0.15f;
    float TemplateBBSize = 54.7f;
    float StrengthLiveliness = 1.0f;
    float AttackSmoothing = 0.25f;
    float ReleaseSmoothing = 0.55f;
    uint32 PgdIterations = 6u;

    AnimatorSkinParams Skin{};
    AnimatorTongueParams Tongue{};
    AnimatorTeethParams Teeth{};
    AnimatorEyesParams Eyes{};
    EmotionPostProcessParams EmotionPostProcess{};
};

/// Spectral/formant energy ratios extracted via Goertzel DFT filterbank.
struct AudioSpectralFeatures
{
    float RmsEnergy = 0.0f;
    float ZeroCrossingRate = 0.0f;
    float LowBandEnergy = 0.0f;
    float MidBandEnergy = 0.0f;
    float HighBandEnergy = 0.0f;
    float VoicingScore = 0.0f;
    float OpennessScore = 0.0f;
    float RoundingScore = 0.0f;
    float SpreadScore = 0.0f;
    float FricativeScore = 0.0f;
};

/// Stateful Audio2Emotion post-processor applying contrast power curve, top-K MaxEmotions pruning,
/// live blend inertia, preferred-emotion blending, transition smoothing, and emotion strength scaling.
class EmotionPostProcessor
{
  public:
    void Reset();

    Audio2EmotionWeights Process(const Audio2EmotionWeights& inputEmotions,
                                 const Audio2EmotionWeights& preferredEmotions,
                                 const EmotionPostProcessParams& params,
                                 float dtSeconds);

  private:
    std::array<float, kEmotionChannelCount> m_PrevEmotion{};
    std::array<float, kEmotionChannelCount> m_PrevBlended{};
    bool m_FirstFrame = true;
};

/// Extracts RMS, zero-crossing rate, and F1/F2/F3 formant energies using a Goertzel DFT bank.
AudioSpectralFeatures AnalyzeAudioFormants(const AudioPcmFrame& frame);

/// Derives live 10-axis acoustic emotion cues from spectral formant and energy features.
Audio2EmotionWeights InferAcousticEmotion(const AudioSpectralFeatures& features, float gain);

/// Maps spectral formant scores to phoneme/viseme weights across the 52 standard ARKit channels.
void MapFormantsToVisemes(const AudioSpectralFeatures& features,
                          float gain,
                          Animation::FacialPose& outPose);

/// Layers 10-axis Audio2Emotion expression weights onto a FacialPose and clamps to [0, 1].
void ApplyEmotionModulation(const Audio2EmotionWeights& emotion,
                            float blendStrength,
                            Animation::FacialPose& inOutPose);

/// Adds periodic natural blinks, seeded micro-saccades, eyeball strength, and per-eye rotation offsets.
void ApplyBlinksAndEyesPostProcess(float timeSeconds,
                                   const AnimatorEyesParams& params,
                                   Animation::FacialPose& inOutPose,
                                   AnimatorAuxOutputs* outAux = nullptr);

/// Convenience overload for basic blink and micro-saccade modulation.
void ApplyBlinksAndMicroSaccades(float timeSeconds,
                                 float blinkRatePerMin,
                                 bool enableMicroSaccades,
                                 Animation::FacialPose& inOutPose);

/// Applies upper/lower face mask split, separate exponential smoothing, skin/upper/lower strength,
/// blink strength/offset, eyelid open offset, and lip open offset across all 52 channels.
void ApplySkinPostProcess(const Animation::FacialPose& previousPose,
                          const AnimatorSkinParams& params,
                          float dtSeconds,
                          Animation::FacialPose& inOutPose);

/// Applies tongue articulation strength/height/depth offsets and lower teeth strength/height/depth offsets.
void ApplyTongueAndTeethPostProcess(const AudioSpectralFeatures& features,
                                    float gain,
                                    const AnimatorTongueParams& tongue,
                                    const AnimatorTeethParams& teeth,
                                    Animation::FacialPose& inOutPose,
                                    AnimatorAuxOutputs* outAux = nullptr);

/// Proximal/projected gradient descent (PGD) regularized blendshape solver enforcing [0, 1] box bounds,
/// L1 sparsity soft-thresholding, L2 ridge shrinkage, temporal regularization, template bounding-box scaling,
/// bilateral left/right symmetry coupling, strength liveliness, and asymmetric attack/release smoothing.
void SolveBlendshapesPgd(const Animation::FacialPose& target,
                         const Animation::FacialPose& previous,
                         const Audio2FaceSolverConfig& config,
                         Animation::FacialPose& outSolved);

/// Builds a solver configuration struct directly from an ECS Audio2Face component.
Audio2FaceSolverConfig BuildSolverConfigFromComponent(const Components::Audio2Face& comp);

/// Extracts the 10-axis emotion weights directly from an ECS Audio2Face component.
Audio2EmotionWeights BuildEmotionWeightsFromComponent(const Components::Audio2Face& comp);

/// Populates runtime readout fields on an ECS Audio2Face component from a solved pose and aux outputs.
void FillComponentReadouts(const Animation::FacialPose& pose,
                           const AudioSpectralFeatures& features,
                           const AnimatorAuxOutputs& aux,
                           Components::Audio2Face& comp);

/// Samples a multi-frame 52-channel animation curve from component settings and optional WAV audio.
std::vector<Animation::FacialPose> SampleFacialAnimationCurve(const Components::Audio2Face& comp,
                                                              float durationSeconds,
                                                              float fps,
                                                              const LoadedWavAudio* wavAudio = nullptr);

/// Clean-room full 52-channel formant + 10-emotion post-process + PGD + skin/eyes/tongue/teeth solver provider.
class FormantAudio2FaceProvider final : public IAudio2FaceProvider
{
  public:
    FormantAudio2FaceProvider() = default;

    void SetConfig(const Audio2FaceSolverConfig& config) { m_Config = config; }
    const Audio2FaceSolverConfig& GetConfig() const { return m_Config; }

    void SetEmotion(const Audio2EmotionWeights& emotion) { m_Emotion = emotion; }
    const Audio2EmotionWeights& GetEmotion() const { return m_Emotion; }

    void SetPreferredEmotion(const Audio2EmotionWeights& emotion)
    {
        m_PreferredEmotion = emotion;
        m_HasExplicitPreferred = true;
    }
    void ClearPreferredEmotion() { m_HasExplicitPreferred = false; }

    void SetTimeSeconds(float timeSeconds) { m_TimeSeconds = timeSeconds; }
    void SetDeltaTimeSeconds(float dtSeconds) { m_DeltaTimeSeconds = dtSeconds; }

    const AudioSpectralFeatures& GetLastFeatures() const { return m_LastFeatures; }
    const Audio2EmotionWeights& GetLastPostProcessedEmotion() const { return m_LastPostProcessedEmotion; }
    const AnimatorAuxOutputs& GetLastAuxOutputs() const { return m_LastAuxOutputs; }

    bool Evaluate(const AudioPcmFrame& frame, Animation::FacialPose& outPose) override;
    void Reset();

  private:
    Audio2FaceSolverConfig m_Config{};
    Audio2EmotionWeights m_Emotion{};
    Audio2EmotionWeights m_PreferredEmotion{};
    bool m_HasExplicitPreferred = false;
    Audio2EmotionWeights m_LastPostProcessedEmotion{};
    AudioSpectralFeatures m_LastFeatures{};
    AnimatorAuxOutputs m_LastAuxOutputs{};
    EmotionPostProcessor m_EmotionPostProcessor{};
    Animation::FacialPose m_PreviousSolvedPose{};
    Animation::FacialPose m_PreviousPose{};
    bool m_HasPreviousPose = false;
    float m_TimeSeconds = 0.0f;
    float m_DeltaTimeSeconds = 1.0f / 30.0f;
};

} // namespace GameEngine::Audio2Face
