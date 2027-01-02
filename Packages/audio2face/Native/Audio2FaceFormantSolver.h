#pragma once

#include "Audio2FaceBridge.h"

#include "Animation/Facial/FacialPose.h"
#include "Types/Types.h"

namespace GameEngine::Audio2Face
{

/// Six-axis emotion modulator driving brow, eye, cheek, nose, and mouth posture offsets.
struct Audio2EmotionWeights
{
    float Neutral = 0.60f;
    float Joy = 0.0f;
    float Anger = 0.0f;
    float Sadness = 0.0f;
    float Fear = 0.0f;
    float Surprise = 0.0f;

    void Sanitize();
    void Normalize();
};

/// Configuration for the clean-room formant viseme analyzer and PGD blendshape solver.
struct Audio2FaceSolverConfig
{
    float Gain = 3.2f;
    float AttackSmoothing = 0.25f;
    float ReleaseSmoothing = 0.55f;
    float RegularizationL2 = 0.08f;
    float SymmetryCoupling = 0.65f;
    float BlinkRatePerMin = 16.0f;
    float EmotionBlend = 0.75f;
    bool EnableMicroSaccades = true;
    uint32 PgdIterations = 4u;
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

/// Extracts RMS, zero-crossing rate, and F1/F2/F3 formant energies using a Goertzel DFT bank.
AudioSpectralFeatures AnalyzeAudioFormants(const AudioPcmFrame& frame);

/// Maps spectral formant scores to phoneme/viseme weights across the 52 standard ARKit channels.
void MapFormantsToVisemes(const AudioSpectralFeatures& features,
                          float gain,
                          Animation::FacialPose& outPose);

/// Layers six-axis emotion expression weights onto a FacialPose and clamps to [0, 1].
void ApplyEmotionModulation(const Audio2EmotionWeights& emotion,
                            float blendStrength,
                            Animation::FacialPose& inOutPose);

/// Adds periodic natural blinks and subtle gaze micro-saccades across eyelid and eye-look channels.
void ApplyBlinksAndMicroSaccades(float timeSeconds,
                                 float blinkRatePerMin,
                                 bool enableMicroSaccades,
                                 Animation::FacialPose& inOutPose);

/// Projected gradient descent (PGD) regularized blendshape solver enforcing [0, 1] box bounds,
/// L2 ridge shrinkage, bilateral left/right symmetry coupling, and asymmetric attack/release smoothing.
void SolveBlendshapesPgd(const Animation::FacialPose& target,
                         const Animation::FacialPose& previous,
                         const Audio2FaceSolverConfig& config,
                         Animation::FacialPose& outSolved);

/// Clean-room full 52-channel formant + emotion + PGD solver provider (no bundled neural weights).
class FormantAudio2FaceProvider final : public IAudio2FaceProvider
{
  public:
    FormantAudio2FaceProvider() = default;

    void SetConfig(const Audio2FaceSolverConfig& config) { m_Config = config; }
    const Audio2FaceSolverConfig& GetConfig() const { return m_Config; }

    void SetEmotion(const Audio2EmotionWeights& emotion) { m_Emotion = emotion; }
    const Audio2EmotionWeights& GetEmotion() const { return m_Emotion; }

    void SetTimeSeconds(float timeSeconds) { m_TimeSeconds = timeSeconds; }
    const AudioSpectralFeatures& GetLastFeatures() const { return m_LastFeatures; }

    bool Evaluate(const AudioPcmFrame& frame, Animation::FacialPose& outPose) override;
    void Reset();

  private:
    Audio2FaceSolverConfig m_Config{};
    Audio2EmotionWeights m_Emotion{};
    AudioSpectralFeatures m_LastFeatures{};
    Animation::FacialPose m_PreviousPose{};
    float m_TimeSeconds = 0.0f;
};

} // namespace GameEngine::Audio2Face
