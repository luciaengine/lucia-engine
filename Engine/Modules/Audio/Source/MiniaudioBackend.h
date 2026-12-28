#pragma once

#include "Audio/AudioMixerDsp.h"
#include "Audio/AudioSystem.h"
#include "Audio/AcousticScene.h"

#include <miniaudio.h>
#include <array>
#include <atomic>
#include <cstddef>
#include <mutex>
#include <vector>

namespace GameEngine::Audio
{

/** Per-bus DSP and VU meter node (3-band EQ, compressor/limiter/sidechain, peak meter). Must have ma_node_base as first member. */
struct BusMeterNode
{
    ma_node_base base;
    std::atomic<float>* pPeak;
    std::atomic<float>* pEnvelopePeak;
    std::atomic<float>* pGainReductionDb;
    std::atomic<bool>* pCallbackSeen;
    std::atomic<bool>* pDspDirty;
    std::mutex* pDspMutex;
    BusDspSettings* pPendingDsp;
    BusDspRack* pDspRack;
    const std::array<std::atomic<float>, kMixerBusCount>* pAllEnvelopePeaks;
    std::uint32_t busIndex;
};

// Private implementation. Defined here so AudioSystem.cpp can call methods without exposing miniaudio headers.
class AudioSystem::MiniaudioBackend
{
public:
    bool Initialize(const AudioSystemConfig& config);
    void Shutdown();
    void Update(float dt);

    // Hands a listener to the mixer. `offsetFromOrigin` is its place in the mixer's space: its
    // position minus the audio origin. `state.Position` is not read.
    void SetListener(std::uint32_t listenerIndex,
                     const Mathematics::Vector3& offsetFromOrigin,
                     const ListenerState& state);

    // Engine world is LH +Z. miniaudio defaults to RH; flip the derived right
    // axis so world +X pans to the right ear. Call after engine/sound init.
    void ApplyListenerHandedness();
    static void ApplySoundHandedness(ma_sound& sound);

    ma_engine* GetEngine() { return &m_Engine; }
    ma_sound_group* GetBusGroup(AudioBusId bus);

    void SetBusVolume(AudioBusId bus, float linearVolume);
    float GetBusVolume(AudioBusId bus) const;
    void SetBusDspSettings(AudioBusId bus, const BusDspSettings& settings);
    BusDspSettings GetBusDspSettings(AudioBusId bus) const;
    float GetBusGainReductionDb(AudioBusId bus) const;
    void SetOutputMuted(bool muted);
    float GetBusMeterLevel(AudioBusId bus) const;
    /** Buffer latency in ms (period frames / sample rate). 0 when device not initialized. */
    float GetOutputLatencyMs() const;
    /** Set bus meter level (e.g. from AudioSystem when that bus has playing voices). */
    void SetBusMeterLevel(AudioBusId bus, float level);
    /** Peak the bus meter (e.g. when a sound starts) for VU display. */
    void PeakBusMeter(AudioBusId bus, float level);

    /** Called from device data callback (audio thread): update master meter peak from mixed PCM. */
    void OnDeviceDataCallback(ma_device* pDevice, void* pOutput, ma_uint32 frameCount);
    void SetOutputCaptureCallback(OutputCaptureCallback callback);
    void SetReverbParameters(float roomSize, float damping, float wetMix);
    void GetReverbParameters(float& roomSize, float& damping, float& wetMix) const;

    /** Static device callback for miniaudio (needs to be callable with backend as pUserData). */
    static void DataCallback(ma_device* pDevice, void* pOutput, const void* pInput, ma_uint32 frameCount);

private:
    /** Device lifecycle events (start/stop/reroute/interruption/unlock) logged for diagnostics. */
    static void NotificationCallback(const ma_device_notification* pNotification);

    ma_engine m_Engine{};
    bool m_EngineInitialized = false;
    ma_context m_Context{};
    ma_device m_Device{};
    bool m_DeviceOwned = false;  // true if we created the device (custom callback for metering)

    // Every voice is fed from a per-voice buffer ref or in-memory decoder, never
    // through resource-manager file loading, so the manager runs with no job
    // thread: the only threads alive are the platform's own audio thread(s).
    ma_resource_manager m_ResourceManager{};
    bool m_ResourceManagerInit = false;

    // Simple fixed buses for MVP:
    // 0=Master, 1=Music, 2=SFX, 3=UI, 4=VO, 5=Aux (so mixer CH5 is independent from CH4)
    ma_sound_group m_BusMaster{};
    ma_sound_group m_BusMusic{};
    ma_sound_group m_BusSfx{};
    ma_sound_group m_BusUi{};
    ma_sound_group m_BusVo{};
    ma_sound_group m_BusAux{};
    bool m_BusMasterInit = false;
    bool m_BusMusicInit = false;
    bool m_BusSfxInit = false;
    bool m_BusUiInit = false;
    bool m_BusVoInit = false;
    bool m_BusAuxInit = false;

    // Per-bus meter level (0..1) for VU. Bus 0 from device callback; buses 1–5 from per-bus PCM meter nodes.
    static constexpr unsigned kMaxBuses = kMixerBusCount;
    std::array<float, kMaxBuses> m_BusMeterLevels{};
    std::atomic<bool> m_OutputMuted{false};
    std::atomic<float> m_MasterMeterPeak{0.0f};  // written in device callback, read in Update()
    std::mutex m_OutputCaptureMutex;
    OutputCaptureCallback m_OutputCaptureCallback;

    // Per-bus DSP racks (0 = Master processed in device callback, 1..5 processed in bus nodes).
    mutable std::mutex m_DspParamsMutex;
    std::array<BusDspSettings, kMaxBuses> m_AuthoredBusDsp{};
    std::array<BusDspSettings, kMaxBuses> m_PendingBusDsp{};
    std::array<std::atomic<bool>, kMaxBuses> m_BusDspDirty{};
    std::array<BusDspRack, kMaxBuses> m_BusDspRacks;
    std::array<std::atomic<float>, kMaxBuses> m_BusEnvelopePeaks{};
    std::array<std::atomic<float>, kMaxBuses> m_BusGainReductionDb{};
    std::array<std::atomic<bool>, kMaxBuses> m_BusCallbackSeen{};

    // Live stereo room reverb applied on the device audio thread before final metering/capture.
    ReverbProcessor m_Reverb{48000u};
    std::vector<float> m_ReverbMonoIn;
    std::vector<float> m_ReverbWetL;
    std::vector<float> m_ReverbWetR;
    std::atomic<float> m_ReverbRoomSize{0.55f};
    std::atomic<float> m_ReverbDamping{0.35f};
    std::atomic<float> m_ReverbWetMix{0.0f};
    float m_AppliedReverbRoomSize = 0.55f;
    float m_AppliedReverbDamping = 0.35f;

    // Per-bus PCM metering & DSP: one node per bus 1..5.
    static constexpr unsigned kNumChildBuses = kMaxBuses - 1u;
    BusMeterNode m_BusMeterNodes[kNumChildBuses] = {};
    std::array<std::atomic<float>, kNumChildBuses> m_BusMeterPeaks{};
    bool m_BusMeterNodesInit = false;

    static void BusMeterNodeProcess(ma_node* pNode, const float** ppFramesIn, ma_uint32* pFrameCountIn, float** ppFramesOut, ma_uint32* pFrameCountOut);

    static const ma_node_vtable kBusMeterNodeVtable;
};

} // namespace GameEngine::Audio

