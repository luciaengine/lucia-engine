#pragma once

#include "Animation/Facial/FacialPose.h"
#include "Types/Types.h"

#include <array>
#include <filesystem>
#include <functional>
#include <span>
#include <string>
#include <string_view>

namespace GameEngine::Audio2Face
{

struct Audio2EmotionWeights;

/// Non-owning view of interleaved float PCM audio samples in [-1, 1].
struct AudioPcmFrame
{
    std::span<const float> Samples;
    uint32 SampleRateHz = 16000u;
    uint32 ChannelCount = 1u;
};

/// Provider interface producing 52-channel FacialPose weights from audio frames.
class IAudio2FaceProvider
{
  public:
    virtual ~IAudio2FaceProvider() = default;
    virtual bool Evaluate(const AudioPcmFrame& frame, Animation::FacialPose& outPose) = 0;
};

/// Deterministic RMS envelope fallback driving jaw and mouth opening without model weights.
class EnvelopeLipSyncProvider final : public IAudio2FaceProvider
{
  public:
    explicit EnvelopeLipSyncProvider(float gain = 3.0f);

    bool Evaluate(const AudioPcmFrame& frame, Animation::FacialPose& outPose) override;

  private:
    float m_Gain = 3.0f;
};

/// Smooths and clamps output from an IAudio2FaceProvider into a reusable FacialPose.
class Audio2FaceEvaluator
{
  public:
    explicit Audio2FaceEvaluator(float smoothing = 0.35f);

    bool Update(IAudio2FaceProvider& provider, const AudioPcmFrame& frame, Animation::FacialPose& outPose);
    void Reset();

    const Animation::FacialPose& GetCurrentPose() const { return m_CurrentPose; }

  private:
    float m_Smoothing = 0.35f;
    Animation::FacialPose m_CurrentPose;
};

/// Connection configuration for an optional external user-run Audio2Face microservice.
struct Audio2FaceEndpointConfig
{
    std::string EndpointUrl;
    uint32 TimeoutMs = 8000u;
    bool Enabled = false;
    // [Amazement, Anger, Cheekiness, Disgust, Fear, Grief, Joy, OutOfBreath, Pain, Sadness]
    std::array<float, 10> Emotion = {0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.25f, 0.0f, 0.0f, 0.0f};
};

/// Serializes an AudioPcmFrame + 10-axis upstream emotion weights to a JSON microservice request payload.
std::string SerializeAudio2FaceRequestJson(const AudioPcmFrame& frame,
                                           const std::array<float, 10>& emotionWeights);

/// Convenience overload using Audio2EmotionWeights.
std::string SerializeAudio2FaceRequestJson(const AudioPcmFrame& frame,
                                           const Audio2EmotionWeights& emotion);

/// Serializes a single 52-channel FacialPose frame to JSON.
std::string SerializeFacialPoseJson(const Animation::FacialPose& pose, float timestampSeconds = 0.0f);

/// Serializes a sequence of 52-channel FacialPose frames as a timed JSON animation curve.
std::string SerializeFacialPoseStreamJson(std::span<const Animation::FacialPose> frames, float fps);

/// Serializes a sequence of 52-channel FacialPose frames as a CSV animation curve (time + 52 channels).
std::string SerializeFacialPoseStreamCsv(std::span<const Animation::FacialPose> frames, float fps);

/// Writes a 52-channel animation curve stream as JSON or CSV to `outputPath`.
bool ExportFacialPoseStreamFile(const std::filesystem::path& outputPath,
                                std::span<const Animation::FacialPose> frames,
                                float fps,
                                bool asCsv,
                                std::string* outError = nullptr);

/// Parses a 52-channel FacialPose from a JSON response object (`{"blendshapes":{...}}` or flat map).
bool ParseAudio2FaceResponseJson(std::string_view json,
                                 Animation::FacialPose& outPose,
                                 std::string* outError = nullptr);

/// Pluggable microservice client seam with fallback to a caller-supplied local IAudio2FaceProvider.
/// No pretrained neural weights or proprietary SDK binaries are bundled.
class RemoteAudio2FaceProvider final : public IAudio2FaceProvider
{
  public:
    using TransportFn = std::function<bool(const std::string& endpointUrl,
                                           const std::string& requestJson,
                                           std::string& outResponseJson,
                                           std::string& outError)>;

    explicit RemoteAudio2FaceProvider(Audio2FaceEndpointConfig config = {},
                                      IAudio2FaceProvider* fallbackProvider = nullptr);

    void SetConfig(Audio2FaceEndpointConfig config) { m_Config = std::move(config); }
    const Audio2FaceEndpointConfig& GetConfig() const { return m_Config; }

    void SetTransport(TransportFn transport) { m_Transport = std::move(transport); }
    void SetFallbackProvider(IAudio2FaceProvider* fallback) { m_Fallback = fallback; }

    bool Evaluate(const AudioPcmFrame& frame, Animation::FacialPose& outPose) override;
    bool UsedRemoteLastCall() const { return m_UsedRemoteLastCall; }

  private:
    Audio2FaceEndpointConfig m_Config;
    TransportFn m_Transport;
    IAudio2FaceProvider* m_Fallback = nullptr;
    EnvelopeLipSyncProvider m_DefaultFallback;
    bool m_UsedRemoteLastCall = false;
};

} // namespace GameEngine::Audio2Face
