#pragma once

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <vector>

struct ma_device;

namespace GameEngine::ThreeJsRuntime
{

enum class AudioNodeType : uint8_t
{
    Destination = 0,
    Gain,
    StereoPanner,
    BiquadFilter,
    DynamicsCompressor,
    Oscillator,
    BufferSource,
    WorkletStream,
};

enum class OscillatorWaveform : uint8_t
{
    Sine = 0,
    Square,
    Sawtooth,
    Triangle,
};

enum class BiquadFilterMode : uint8_t
{
    Lowpass = 0,
    Highpass,
    Bandpass,
    Lowshelf,
    Highshelf,
    Peaking,
    Notch,
    Allpass,
};

enum class AudioParamId : uint8_t
{
    Gain = 0,
    Frequency,
    Detune,
    Q,
    Pan,
    PlaybackRate,
    Threshold,
    Knee,
    Ratio,
    Attack,
    Release,
};

enum class ParamEventKind : uint8_t
{
    SetValue = 0,
    LinearRamp,
    ExponentialRamp,
    SetTarget,
};

/// Native stereo Web Audio DSP graph engine backed by miniaudio for hardware playback and
/// deterministic offline rendering for headless tests.
class WebAudioEngine
{
public:
    WebAudioEngine();
    ~WebAudioEngine();

    WebAudioEngine(const WebAudioEngine&) = delete;
    WebAudioEngine& operator=(const WebAudioEngine&) = delete;

    bool Initialize(bool enableHardwareOutput, uint32_t sampleRate = 48000);
    void Shutdown();

    bool Resume();
    bool Suspend();
    void Close();

    void SetOutputMuted(bool muted);
    bool IsOutputMuted() const { return m_OutputMuted.load(std::memory_order_acquire); }
    void ClearOutputRms() { m_LastOutputRms.store(0.0f, std::memory_order_release); }

    bool IsRunning() const { return m_State.load(std::memory_order_acquire) == 1; }
    bool IsClosed() const { return m_State.load(std::memory_order_acquire) == 2; }
    uint32_t SampleRate() const { return m_SampleRate; }
    double CurrentTime() const;
    float LastOutputRms() const { return m_LastOutputRms.load(std::memory_order_acquire); }
    size_t ActiveNodeCount() const;
    size_t ActiveSourceCount() const;

    uint32_t CreateBuffer(uint32_t channels, uint32_t length, uint32_t sampleRate);
    void DestroyBuffer(uint32_t bufferId);
    bool SetBufferChannelData(uint32_t bufferId, uint32_t channel, const float* samples, size_t count);

    uint32_t CreateNode(AudioNodeType type);
    uint32_t DestinationNodeId() const { return m_DestinationId; }
    void Connect(uint32_t srcNodeId, uint32_t dstNodeId);
    void ConnectToParam(uint32_t srcNodeId, uint32_t dstNodeId, AudioParamId param);
    void Disconnect(uint32_t srcNodeId, uint32_t dstNodeId);

    void SetParamValue(uint32_t nodeId, AudioParamId param, float value);
    void SetParamEvent(uint32_t nodeId, AudioParamId param, ParamEventKind kind, double timeSec, float value,
                       double timeConstant = 0.0);
    void CancelScheduledValues(uint32_t nodeId, AudioParamId param, double startTimeSec, bool hold);

    void SetOscillatorType(uint32_t nodeId, OscillatorWaveform waveform);
    void SetBiquadType(uint32_t nodeId, BiquadFilterMode mode);
    void SetSourceBuffer(uint32_t nodeId, uint32_t bufferId);
    void SetSourceLoop(uint32_t nodeId, bool loop, double loopStartSec, double loopEndSec);
    void StartSource(uint32_t nodeId, double whenSec, double offsetSec = 0.0, double durationSec = -1.0);
    void StopSource(uint32_t nodeId, double whenSec);
    void PushWorkletSamples(uint32_t nodeId, const float* left, const float* right, uint32_t frameCount);

    /// Advances the DSP graph by `frameCount` frames (interleaved stereo L/R) deterministically.
    void RenderFrames(float* outInterleavedStereo, uint32_t frameCount);

private:
    struct ParamEvent
    {
        ParamEventKind Kind = ParamEventKind::SetValue;
        double Time = 0.0;
        float Value = 0.0f;
        double TimeConstant = 0.0;
        bool Applied = false;
    };

    struct ParamTrack
    {
        float CurrentValue = 0.0f;
        std::vector<ParamEvent> Events;
        std::vector<uint32_t> ModulatorNodeIds;
        bool IsConstant() const { return Events.empty() && ModulatorNodeIds.empty(); }
        float EvaluateAt(double t, double dt);
    };

    struct AudioBufferData
    {
        uint32_t Id = 0;
        uint32_t SampleRate = 48000;
        std::vector<std::vector<float>> Channels;
    };

    struct DspNode
    {
        uint32_t Id = 0;
        AudioNodeType Type = AudioNodeType::Gain;
        std::vector<uint32_t> Inputs;

        ParamTrack Gain;
        ParamTrack Frequency;
        ParamTrack Detune;
        ParamTrack Q;
        ParamTrack Pan;
        ParamTrack PlaybackRate;
        ParamTrack Threshold;
        ParamTrack Knee;
        ParamTrack Ratio;
        ParamTrack Attack;
        ParamTrack Release;

        OscillatorWaveform OscType = OscillatorWaveform::Sine;
        BiquadFilterMode FilterMode = BiquadFilterMode::Lowpass;
        uint32_t BufferId = 0;
        bool Loop = false;
        double LoopStart = 0.0;
        double LoopEnd = 0.0;

        bool Started = false;
        bool Stopped = false;
        double StartTime = 0.0;
        double StopTime = -1.0;
        double StartOffset = 0.0;
        double PlayDuration = -1.0;
        double Phase = 0.0;
        double SampleCursor = 0.0;
        double RemainingDuration = -1.0;

        // Stereo biquad state (2 channels)
        double Z1[2] = {0.0, 0.0};
        double Z2[2] = {0.0, 0.0};
        // DynamicsCompressor envelope state
        float Envelope = 0.0f;

        // Per-quantum scratch stereo buffers
        std::vector<float> Left;
        std::vector<float> Right;
        std::vector<float> WorkletRingL;
        std::vector<float> WorkletRingR;
        uint64_t LastEvalQuantum = 0;
        bool Visiting = false;
    };

    void RenderQuantumLocked(uint32_t quantumFrames, float* outStereo);
    void EvaluateNodeLocked(uint32_t nodeId, uint32_t quantumFrames, double quantumTime, double dtPerFrame);
    void UpdateBiquadCoefficients(DspNode& node, float freq, float q, float gainDb, double& b0, double& b1, double& b2,
                                  double& a1, double& a2) const;

    static constexpr uint32_t kQuantumSize = 128;

    mutable std::mutex m_Mutex;
    std::unique_ptr<ma_device> m_Device;
    bool m_HardwareEnabled = false;
    bool m_DeviceInitialized = false;
    uint32_t m_SampleRate = 48000;
    std::atomic<int> m_State{0}; // 0 = suspended, 1 = running, 2 = closed
    std::atomic<bool> m_OutputMuted{false};
    std::atomic<uint64_t> m_RenderedSamples{0};
    std::atomic<float> m_LastOutputRms{0.0f};
    uint64_t m_QuantumCounter = 0;

    uint32_t m_NextId = 1;
    uint32_t m_DestinationId = 0;
    std::unordered_map<uint32_t, AudioBufferData> m_Buffers;
    std::unordered_map<uint32_t, DspNode> m_Nodes;
};

} // namespace GameEngine::ThreeJsRuntime
