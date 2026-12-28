#include "Audio/AudioSystem.h"

#include "Audio/AudioDecoderConfig.h"
#include "Audio/ProceduralAudioSynth.h"
#include "Assets/AssetManager.h"
#include "Assets/AudioAsset.h"
#include "AssetCore/AssetTypes.h"
#include "Logger/Logger.h"
#include "Mathematics/Interpolation.h"
#include "Types/FlatMap.h"
#include "Types/StringUtils.h"

#include "AudioSlotVersion.h"
#include "MiniaudioBackend.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <future>
#include <limits>
#include <optional>
#include <mutex>
#include <string>
#include <string_view>
#include <typeinfo>
#include <vector>

namespace GameEngine::Audio
{

namespace
{
constexpr const char* kAudioOutputEnvVar = "GE_AUDIO_OUTPUT";

// Resolves the output for AudioSystem::Initialize. GE_AUDIO_OUTPUT=silent forces
// Silent; device or unset keeps configured. Any other value logs a warning.
AudioOutput ResolveAudioOutput(AudioOutput configured, const char* environmentValue)
{
    if (!environmentValue || environmentValue[0] == '\0')
        return configured;
    const std::string_view trimmed = TrimWhitespaceView(environmentValue);
    if (EqualsIgnoreCase(trimmed, "silent"))
        return AudioOutput::Silent;
    if (EqualsIgnoreCase(trimmed, "device"))
        return configured;
    Logger::Log::Warning(
        "Audio: {}='{}' is not an audio output; ignoring it and keeping the configured output. "
        "Recognized values: silent, device.",
        kAudioOutputEnvVar, environmentValue);
    return configured;
}

ma_attenuation_model ToMiniaudioModel(AudioAttenuationModel model)
{
    switch (model)
    {
    case AudioAttenuationModel::None:
        return ma_attenuation_model_none;
    case AudioAttenuationModel::Linear:
        return ma_attenuation_model_linear;
    case AudioAttenuationModel::Exponential:
        return ma_attenuation_model_exponential;
    case AudioAttenuationModel::Inverse:
        break;
    }
    return ma_attenuation_model_inverse;
}

AudioAttenuationModel FromMiniaudioModel(ma_attenuation_model model)
{
    switch (model)
    {
    case ma_attenuation_model_none:
        return AudioAttenuationModel::None;
    case ma_attenuation_model_linear:
        return AudioAttenuationModel::Linear;
    case ma_attenuation_model_exponential:
        return AudioAttenuationModel::Exponential;
    case ma_attenuation_model_inverse:
        break;
    }
    return AudioAttenuationModel::Inverse;
}

// The sanitizing rules documented on AudioFalloff.
AudioFalloff SanitizeFalloff(const AudioFalloff& falloff)
{
    const AudioFalloff defaults{};
    AudioFalloff out = falloff;
    out.maxDistance = std::isnan(falloff.maxDistance)
                          ? defaults.maxDistance
                          : std::min(falloff.maxDistance, std::numeric_limits<float>::max());
    out.maxDistance = std::max(out.maxDistance, out.minDistance);
    out.rolloff = std::isfinite(falloff.rolloff) ? std::max(falloff.rolloff, 0.0f) : defaults.rolloff;
    return out;
}

void ApplyFalloff(ma_sound& sound, const AudioFalloff& falloff)
{
    const AudioFalloff f = SanitizeFalloff(falloff);
    ma_sound_set_attenuation_model(&sound, ToMiniaudioModel(f.model));
    ma_sound_set_min_distance(&sound, f.minDistance);
    ma_sound_set_max_distance(&sound, f.maxDistance);
    ma_sound_set_rolloff(&sound, f.rolloff);
}

// Mirrors the AudioFalloff formulas documented in AudioTypes.h for binaural distance gain
// and voice-virtualization audibility scoring.
float EvaluateFalloffGain(const AudioFalloff& falloff, float distance)
{
    const AudioFalloff f = SanitizeFalloff(falloff);
    if (f.model == AudioAttenuationModel::None || f.maxDistance <= f.minDistance)
        return 1.0f;
    const float dc = std::clamp(std::isfinite(distance) ? distance : f.maxDistance, f.minDistance, f.maxDistance);
    switch (f.model)
    {
    case AudioAttenuationModel::None:
        return 1.0f;
    case AudioAttenuationModel::Inverse:
    {
        const float denom = f.minDistance + f.rolloff * (dc - f.minDistance);
        return (denom > 1.0e-6f) ? Math::Clamp01(f.minDistance / denom) : 1.0f;
    }
    case AudioAttenuationModel::Linear:
    {
        const float span = f.maxDistance - f.minDistance;
        return Math::Clamp01(1.0f - f.rolloff * ((dc - f.minDistance) / span));
    }
    case AudioAttenuationModel::Exponential:
    {
        const float ratio = std::max(dc / f.minDistance, 1.0e-6f);
        return Math::Clamp01(std::pow(ratio, -f.rolloff));
    }
    }
    return 1.0f;
}

// A non-finite volume, pitch or pan makes every sample of the mix non-finite, not only the
// voice's. False, with a warning naming the voice, for such a value.
bool IsFiniteVoiceValue(float value, const char* what, std::uint32_t voiceIndex)
{
    if (std::isfinite(value))
        return true;
    Logger::Log::Warning("Audio: voice {} ignored a non-finite {} ({})", voiceIndex, what, value);
    return false;
}

// A falloff's minimum distance must be finite and above 0: full volume holds inside it, and
// at 0 the voice is silent from the first unit out (Inverse and Exponential divide by it).
// False, with a warning naming the voice, otherwise.
bool IsUsableMinDistance(float minDistance, std::uint32_t voiceIndex)
{
    if (std::isfinite(minDistance) && minDistance > 0.0f)
        return true;
    Logger::Log::Warning("Audio: voice {} ignored a falloff with minimum distance {}; it must be above 0", voiceIndex,
                         minDistance);
    return false;
}

// PlayOptions as a voice keeps them: a non-finite volume, pitch or pan, or (on a spatialized
// voice) an unusable falloff minimum distance, takes its default.
PlayOptions SanitizePlayOptions(const PlayOptions& opts, bool spatialized, std::uint32_t voiceIndex)
{
    const PlayOptions defaults{};
    PlayOptions out = opts;
    if (!IsFiniteVoiceValue(opts.volume, "volume", voiceIndex))
        out.volume = defaults.volume;
    if (!IsFiniteVoiceValue(opts.pitch, "pitch", voiceIndex))
        out.pitch = defaults.pitch;
    if (!IsFiniteVoiceValue(opts.pan, "pan", voiceIndex))
        out.pan = defaults.pan;
    if (spatialized && !IsUsableMinDistance(opts.falloff.minDistance, voiceIndex))
        out.falloff.minDistance = defaults.falloff.minDistance;
    return out;
}
} // namespace

struct AudioSystem::Impl
{
    enum class ClipState : std::uint8_t
    {
        Empty = 0,
        Loading,
        ReadyPcm,
        ReadyEncoded,
        Failed
    };

    struct ClipSlot
    {
        std::uint32_t version = 1;
        bool alive = false;
        GUID guid{};
        ClipState state = ClipState::Empty;
        std::string error;

        // Async load (GUID path)
        std::optional<AssetFuture> future;

        // PCM path (owned storage; immutable while any voice plays)
        ma_format pcmFormat = ma_format_unknown;
        ma_uint32 channels = 0;
        ma_uint32 sampleRate = 0;
        ma_uint64 frameCount = 0;
        std::vector<float> pcmF32; // interleaved f32

        // Encoded path (owned storage; immutable while any voice plays)
        std::vector<std::uint8_t> encodedBytes;
    };

    static bool FillFromAudioAsset(const AudioAsset& a, ClipSlot& c)
    {
        c.error.clear();
        c.pcmF32.clear();
        c.encodedBytes.clear();

        c.channels = static_cast<ma_uint32>(static_cast<int>(a.GetChannels()));
        c.sampleRate = static_cast<ma_uint32>(a.GetSampleRate());

        if (a.GetPCMFormat() == AudioPCMFormat::F32 && a.GetPCMFloatData() != nullptr && a.GetPCMFrameCount() > 0 && c.channels != 0)
        {
            const ma_uint64 frames = static_cast<ma_uint64>(a.GetPCMFrameCount());
            const size_t samples = static_cast<size_t>(frames * c.channels);

            c.pcmF32.resize(samples);
            std::memcpy(c.pcmF32.data(), a.GetPCMFloatData(), samples * sizeof(float));

            c.pcmFormat = ma_format_f32;
            c.frameCount = frames;
            c.state = AudioSystem::Impl::ClipState::ReadyPcm;
            return true;
        }

        if (a.HasEncodedData() && a.GetEncodedData() != nullptr && a.GetEncodedDataSize() != 0)
        {
            c.encodedBytes.resize(static_cast<size_t>(a.GetEncodedDataSize()));
            std::memcpy(c.encodedBytes.data(), a.GetEncodedData(), c.encodedBytes.size());

            c.pcmFormat = ma_format_unknown;
            c.frameCount = 0;
            c.state = AudioSystem::Impl::ClipState::ReadyEncoded;
            return true;
        }

        c.pcmFormat = ma_format_unknown;
        c.frameCount = 0;
        c.state = AudioSystem::Impl::ClipState::Failed;
        c.error = "AudioAsset has no playable PCM or encoded data";
        return false;
    }

    enum class VoiceState : std::uint8_t
    {
        Empty = 0,
        Pending,
        Playing,
        Virtual
    };

    enum class SourceType : std::uint8_t
    {
        None = 0,
        PcmBufferRef,
        Decoder
    };

    // Real-time-safe custom node running BinauralSpatializer per spatialized voice when opted in.
    // Must keep ma_node_base as its first member for miniaudio's node graph C ABI.
    struct BinauralVoiceNode
    {
        ma_node_base base{};
        BinauralSpatializer spatializer{};
        std::atomic<bool> enabled{false};
        std::atomic<float> dirX{0.0f};
        std::atomic<float> dirY{0.0f};
        std::atomic<float> dirZ{1.0f};
        std::atomic<bool> snapPending{true};
    };

    static void BinauralNodeProcess(ma_node* pNode,
                                    const float** ppFramesIn,
                                    ma_uint32* pFrameCountIn,
                                    float** ppFramesOut,
                                    ma_uint32* pFrameCountOut)
    {
        auto* node = reinterpret_cast<BinauralVoiceNode*>(pNode);
        if (!node || !ppFramesIn || !ppFramesOut || !pFrameCountIn || !pFrameCountOut)
            return;
        const ma_uint32 frameCountIn = *pFrameCountIn;
        const ma_uint32 frameCountOutCap = *pFrameCountOut;
        if (frameCountIn == 0u || frameCountOutCap == 0u)
            return;
        const float* in = ppFramesIn[0];
        float* out = ppFramesOut[0];
        if (!in || !out)
            return;

        ma_uint32 channels = ma_node_get_input_channels(pNode, 0u);
        if (channels == 0u)
            channels = 1u;
        const ma_uint32 framesToCopy = (frameCountIn < frameCountOutCap) ? frameCountIn : frameCountOutCap;
        const std::size_t totalSamples = static_cast<std::size_t>(framesToCopy) * channels;
        std::memcpy(out, in, totalSamples * sizeof(float));

        if (node->enabled.load(std::memory_order_relaxed))
        {
            const Mathematics::Vector3 dir{
                node->dirX.load(std::memory_order_relaxed),
                node->dirY.load(std::memory_order_relaxed),
                node->dirZ.load(std::memory_order_relaxed),
            };
            const bool snap = node->snapPending.exchange(false, std::memory_order_relaxed);
            node->spatializer.SetDirection(dir, snap);
            node->spatializer.ProcessInterleavedStereo(std::span<float>(out, totalSamples), channels);
        }

        *pFrameCountIn = framesToCopy;
        *pFrameCountOut = framesToCopy;
    }

    static constexpr ma_node_vtable kBinauralNodeVtable = {
        &Impl::BinauralNodeProcess,
        nullptr,
        1u, // inputBusCount
        1u, // outputBusCount
        0u  // flags
    };

    struct VoiceSlot
    {
        std::uint32_t version = 1;
        bool alive = false;
        VoiceState state = VoiceState::Empty;
        bool paused = false; // Pause(): a pending voice does not start, a playing one is stopped in place
        std::uint64_t startSeq = 0; // monotonically increasing when a voice begins playing (for simple priority/stealing)

        AudioClipHandle clip{};
        PlayOptions opts{};
        float lowPassCutoffHz = 20000.0f;
        bool is3D = false;
        AudioWorldId world = 0;
        Mathematics::WorldPosition position;
        Mathematics::Vector3 velocity;

        // Virtual voice cursor tracking (in clip data-source PCM frames).
        double virtualCursorFrames = 0.0;
        std::uint64_t clipFrameCount = 0u;
        std::uint32_t clipSampleRate = 48000u;
        bool clipKnownLength = false;

        SourceType sourceType = SourceType::None;

        // Miniaudio objects
        ma_sound sound{};
        bool soundInit = false;

        std::unique_ptr<ma_lpf_node> lpfNode;
        bool lpfNodeInit = false;

        std::unique_ptr<BinauralVoiceNode> binauralNode;
        bool binauralNodeInit = false;

        ma_audio_buffer_ref bufferRef{};
        bool bufferRefInit = false;

        ma_decoder decoder{};
        bool decoderInit = false;
    };

    static void UninitVoiceResources(VoiceSlot& v)
    {
        if (v.soundInit)
        {
            ma_sound_stop(&v.sound);
            ma_sound_uninit(&v.sound);
            v.soundInit = false;
        }
        if (v.lpfNodeInit && v.lpfNode)
        {
            ma_lpf_node_uninit(v.lpfNode.get(), nullptr);
            v.lpfNodeInit = false;
        }
        if (v.binauralNodeInit && v.binauralNode)
        {
            ma_node_uninit(reinterpret_cast<ma_node*>(v.binauralNode.get()), nullptr);
            v.binauralNodeInit = false;
        }
        if (v.decoderInit)
        {
            ma_decoder_uninit(&v.decoder);
            v.decoderInit = false;
        }
        if (v.bufferRefInit)
        {
            ma_audio_buffer_ref_uninit(&v.bufferRef);
            v.bufferRefInit = false;
        }
    }

    static void ReconnectVoiceGraph(MiniaudioBackend& backend, VoiceSlot& v)
    {
        if (!v.soundInit)
            return;
        ma_engine* eng = backend.GetEngine();
        if (!eng)
            return;

        ma_sound_group* group = backend.GetBusGroup(v.opts.bus);
        ma_node* target = group ? reinterpret_cast<ma_node*>(group)
                                : reinterpret_cast<ma_node*>(ma_engine_get_endpoint(eng));
        if (!target)
            return;

        ma_node* tail = reinterpret_cast<ma_node*>(&v.sound);
        (void)ma_node_detach_output_bus(tail, 0u);
        if (v.lpfNodeInit && v.lpfNode)
        {
            ma_node* filterNode = reinterpret_cast<ma_node*>(v.lpfNode.get());
            (void)ma_node_detach_output_bus(filterNode, 0u);
            if (ma_node_attach_output_bus(tail, 0u, filterNode, 0u) == MA_SUCCESS)
                tail = filterNode;
        }
        if (v.binauralNodeInit && v.binauralNode && v.binauralNode->enabled.load(std::memory_order_relaxed))
        {
            ma_node* binNode = reinterpret_cast<ma_node*>(v.binauralNode.get());
            (void)ma_node_detach_output_bus(binNode, 0u);
            if (ma_node_attach_output_bus(tail, 0u, binNode, 0u) == MA_SUCCESS)
                tail = binNode;
        }
        (void)ma_node_attach_output_bus(tail, 0u, target, 0u);
    }

    static void ApplyVoiceLowPass(MiniaudioBackend& backend, VoiceSlot& v)
    {
        if (!v.soundInit)
            return;
        ma_engine* eng = backend.GetEngine();
        if (!eng)
            return;
        ma_uint32 sampleRate = ma_engine_get_sample_rate(eng);
        if (sampleRate == 0u)
            sampleRate = 48000u;
        ma_uint32 channels = ma_engine_get_channels(eng);
        if (channels == 0u)
            channels = 2u;

        const double maxSafeCutoff = std::min(19999.0, 0.45 * static_cast<double>(sampleRate));
        const double cutoff = std::clamp(static_cast<double>(v.lowPassCutoffHz), 150.0, maxSafeCutoff);

        if (!v.lpfNodeInit && v.lowPassCutoffHz >= 19500.0f)
            return;

        ma_lpf_node_config cfg = ma_lpf_node_config_init(channels, sampleRate, cutoff, 2u);
        if (!v.lpfNodeInit)
        {
            if (!v.lpfNode)
                v.lpfNode = std::make_unique<ma_lpf_node>();
            ma_node_graph* graph = ma_engine_get_node_graph(eng);
            if (!graph || ma_lpf_node_init(graph, &cfg, nullptr, v.lpfNode.get()) != MA_SUCCESS)
                return;

            v.lpfNodeInit = true;
            ReconnectVoiceGraph(backend, v);
        }
        else if (v.lpfNode)
        {
            (void)ma_lpf_node_reinit(&cfg.lpf, v.lpfNode.get());
        }
    }

    void ApplyVoiceSpatialization(MiniaudioBackend& backend,
                                  VoiceSlot& v,
                                  SpatializationMode mode,
                                  bool snapBinaural)
    {
        if (!v.soundInit)
            return;
        const bool spatialized = IsSpatialized(v);
        const bool useBinaural = spatialized && (mode == SpatializationMode::Binaural);

        if (useBinaural)
        {
            ma_engine* eng = backend.GetEngine();
            if (!eng)
                return;
            ma_uint32 channels = ma_engine_get_channels(eng);
            if (channels == 0u)
                channels = 2u;
            ma_uint32 sampleRate = ma_engine_get_sample_rate(eng);
            if (sampleRate == 0u)
                sampleRate = 48000u;

            const bool wasEnabled = v.binauralNodeInit && v.binauralNode &&
                                    v.binauralNode->enabled.load(std::memory_order_relaxed);
            if (!v.binauralNodeInit)
            {
                if (!v.binauralNode)
                    v.binauralNode = std::make_unique<BinauralVoiceNode>();
                BinauralConfig binCfg{};
                binCfg.SampleRate = sampleRate;
                v.binauralNode->spatializer.Configure(binCfg);
                v.binauralNode->spatializer.Reset();

                ma_node_config nodeCfg = ma_node_config_init();
                nodeCfg.vtable = &kBinauralNodeVtable;
                nodeCfg.pInputChannels = &channels;
                nodeCfg.pOutputChannels = &channels;
                ma_node_graph* graph = ma_engine_get_node_graph(eng);
                if (!graph ||
                    ma_node_init(graph, &nodeCfg, nullptr, reinterpret_cast<ma_node*>(v.binauralNode.get())) != MA_SUCCESS)
                    return;
                v.binauralNodeInit = true;
            }

            const ListenerState listener = listeners.empty() ? ListenerState{} : listeners[kAudioOriginListener];
            const Mathematics::Vector3 worldOffset = v.position - audioOrigin;
            const Mathematics::Vector3 localOffset =
                BinauralSpatializer::WorldOffsetToListenerLocal(worldOffset, listener.Forward, listener.Up);
            const float distance = worldOffset.Length();
            const float distGain = EvaluateFalloffGain(v.opts.falloff, distance);

            v.binauralNode->dirX.store(localOffset.x, std::memory_order_relaxed);
            v.binauralNode->dirY.store(localOffset.y, std::memory_order_relaxed);
            v.binauralNode->dirZ.store(localOffset.z, std::memory_order_relaxed);
            if (snapBinaural || !wasEnabled)
                v.binauralNode->snapPending.store(true, std::memory_order_relaxed);
            v.binauralNode->enabled.store(true, std::memory_order_relaxed);

            // Distance gain is handled manually when binaural replaces miniaudio's panner.
            ma_sound_set_spatialization_enabled(&v.sound, MA_FALSE);
            ma_sound_set_pan(&v.sound, 0.0f);
            ma_sound_set_volume(&v.sound, v.opts.volume * distGain);

            if (!wasEnabled)
                ReconnectVoiceGraph(backend, v);
            return;
        }

        const bool wasEnabled = v.binauralNodeInit && v.binauralNode &&
                                v.binauralNode->enabled.exchange(false, std::memory_order_relaxed);
        if (wasEnabled)
            ReconnectVoiceGraph(backend, v);

        if (spatialized)
        {
            ma_sound_set_spatialization_enabled(&v.sound, MA_TRUE);
            ma_sound_set_volume(&v.sound, v.opts.volume);
            HandVoicePosition(v);
            ma_sound_set_velocity(&v.sound, v.velocity.x, v.velocity.y, v.velocity.z);
            ApplyFalloff(v.sound, v.opts.falloff);
        }
    }

    float ComputeVoiceAudibility(const VoiceSlot& v) const
    {
        if (!IsSpatialized(v))
            return std::max(0.0f, v.opts.volume);
        const float dist = (v.position - audioOrigin).Length();
        return std::max(0.0f, v.opts.volume * EvaluateFalloffGain(v.opts.falloff, dist));
    }

    static void CaptureVirtualCursor(VoiceSlot& v)
    {
        if (!v.soundInit)
            return;
        ma_uint64 cursor = 0u;
        if (ma_sound_get_cursor_in_pcm_frames(&v.sound, &cursor) == MA_SUCCESS)
            v.virtualCursorFrames = static_cast<double>(cursor);

        ma_uint64 length = 0u;
        if (ma_sound_get_length_in_pcm_frames(&v.sound, &length) == MA_SUCCESS && length > 0u)
        {
            v.clipFrameCount = length;
            v.clipKnownLength = true;
        }
    }

    void DemoteVoiceToVirtual(VoiceSlot& v)
    {
        if (!v.soundInit)
        {
            v.state = VoiceState::Virtual;
            return;
        }
        CaptureVirtualCursor(v);
        UninitVoiceResources(v);
        v.sourceType = SourceType::None;
        v.state = VoiceState::Virtual;
    }

    bool IsClipReady(AudioClipHandle clip) const
    {
        if (!clip.IsValid() || clip.Index() >= clips.size())
            return false;
        const ClipSlot& c = clips[clip.Index()];
        return c.alive && c.version == clip.Version() &&
               (c.state == ClipState::ReadyPcm || c.state == ClipState::ReadyEncoded);
    }

    bool StartOrPromoteVoice(MiniaudioBackend& backend,
                             VoiceSlot& v,
                             std::uint32_t slot,
                             SpatializationMode spatializationMode,
                             std::uint64_t seekFrame,
                             bool& outShouldStop)
    {
        outShouldStop = false;
        if (!v.clip.IsValid() || v.clip.Index() >= clips.size())
        {
            outShouldStop = true;
            return false;
        }
        auto& c = clips[v.clip.Index()];
        if (!c.alive || c.version != v.clip.Version())
        {
            outShouldStop = true;
            return false;
        }
        if (c.state == ClipState::Failed)
        {
            Logger::Log::Warning("Audio: Cannot play clip - state is Failed, error='{}'",
                                 c.error.empty() ? "unknown" : c.error);
            outShouldStop = true;
            return false;
        }
        if (c.state != ClipState::ReadyPcm && c.state != ClipState::ReadyEncoded)
            return false;

        if (c.state == ClipState::ReadyPcm)
        {
            const ma_result br =
                ma_audio_buffer_ref_init(c.pcmFormat, c.channels, c.pcmF32.data(), c.frameCount, &v.bufferRef);
            if (br != MA_SUCCESS)
            {
                Logger::Log::Warning("Audio: ma_audio_buffer_ref_init failed (ma_result={})", (int)br);
                outShouldStop = true;
                return false;
            }
            v.bufferRef.sampleRate = c.sampleRate;
            v.bufferRefInit = true;
            v.sourceType = SourceType::PcmBufferRef;
            v.clipFrameCount = c.frameCount;
            v.clipSampleRate = c.sampleRate > 0u ? c.sampleRate : 48000u;
            v.clipKnownLength = c.frameCount > 0u;
        }
        else
        {
            ma_decoder_config cfg = MakeDecoderConfig();
            const ma_result dr =
                ma_decoder_init_memory(c.encodedBytes.data(), c.encodedBytes.size(), &cfg, &v.decoder);
            if (dr != MA_SUCCESS)
            {
                Logger::Log::Warning("Audio: ma_decoder_init_memory failed (ma_result={})", (int)dr);
                outShouldStop = true;
                return false;
            }
            v.decoderInit = true;
            v.sourceType = SourceType::Decoder;
            v.clipSampleRate = v.decoder.outputSampleRate > 0u ? v.decoder.outputSampleRate : 48000u;
            ma_uint64 len = 0u;
            if (ma_decoder_get_length_in_pcm_frames(&v.decoder, &len) == MA_SUCCESS && len > 0u)
            {
                v.clipFrameCount = len;
                v.clipKnownLength = true;
            }
        }

        ma_sound_group* group = backend.GetBusGroup(v.opts.bus);
        ma_uint32 flags = 0;
        if (!v.opts.spatialized && !v.is3D)
            flags |= MA_SOUND_FLAG_NO_SPATIALIZATION;
        if (v.opts.loop)
            flags |= MA_SOUND_FLAG_LOOPING;

        ma_engine* eng = backend.GetEngine();
        ma_data_source* ds = (v.sourceType == SourceType::PcmBufferRef)
                                 ? reinterpret_cast<ma_data_source*>(&v.bufferRef)
                                 : reinterpret_cast<ma_data_source*>(&v.decoder);

        const ma_result sr = ma_sound_init_from_data_source(eng, ds, flags, group, &v.sound);
        if (sr != MA_SUCCESS)
        {
            Logger::Log::Warning("Audio: ma_sound_init_from_data_source failed (ma_result={} '{}')",
                                 (int)sr, ma_result_description(sr));
            outShouldStop = true;
            return false;
        }
        v.soundInit = true;
        MiniaudioBackend::ApplySoundHandedness(v.sound);

        ma_sound_set_volume(&v.sound, v.opts.volume);
        ma_sound_set_pitch(&v.sound, v.opts.pitch);
        if (!IsSpatialized(v))
            ma_sound_set_pan(&v.sound, v.opts.pan);
        ApplyVoiceLowPass(backend, v);
        ApplyVoiceSpatialization(backend, v, spatializationMode, /*snapBinaural*/ true);

        if (seekFrame > 0u)
        {
            ma_uint64 targetFrame = seekFrame;
            if (v.clipKnownLength && v.clipFrameCount > 0u)
            {
                if (v.opts.loop)
                    targetFrame %= v.clipFrameCount;
                else if (targetFrame >= v.clipFrameCount)
                    targetFrame = v.clipFrameCount;
            }
            (void)ma_sound_seek_to_pcm_frame(&v.sound, targetFrame);
        }

        // Verify device is started before attempting to play sound
        ma_device* dev = ma_engine_get_device(eng);
        if (dev != nullptr)
        {
            const ma_device_state deviceState = ma_device_get_state(dev);
            if (deviceState != ma_device_state_started)
            {
                Logger::Log::Warning("Audio: Device not started (state={}) when attempting to play sound. Attempting to start...",
                                     (int)deviceState);
                const ma_result startResult = ma_device_start(dev);
                if (startResult != MA_SUCCESS)
                    Logger::Log::Error("Audio: Failed to start device for playback (ma_result={} '{}')",
                                       (int)startResult, ma_result_description(startResult));
                else
                    Logger::Log::Info("Audio: Device started successfully for playback");
            }
        }

        if (!v.paused)
        {
            const ma_result startResult = ma_sound_start(&v.sound);
            if (startResult != MA_SUCCESS)
                Logger::Log::Warning("Audio: ma_sound_start failed (ma_result={} '{}')",
                                     (int)startResult, ma_result_description(startResult));
            else
            {
                Logger::Log::Debug("Audio: Sound started successfully (clip={}, volume={:.2f}, loop={})",
                                   v.clip.Index(), v.opts.volume, v.opts.loop);
                backend.PeakBusMeter(v.opts.bus, v.opts.volume);
            }
        }

        (void)slot;
        v.state = VoiceState::Playing;
        if (v.startSeq == 0u)
            v.startSeq = nextVoiceStartSeq++;
        return true;
    }

    // The live slot a handle names, or nullptr for an invalid or stale handle.
    VoiceSlot* FindVoice(AudioEmitterHandle emitter)
    {
        if (!emitter.IsValid() || emitter.Index() >= voices.size())
            return nullptr;
        VoiceSlot& v = voices[emitter.Index()];
        return (v.alive && v.version == emitter.Version()) ? &v : nullptr;
    }

    const VoiceSlot* FindVoice(AudioEmitterHandle emitter) const
    {
        return const_cast<Impl*>(this)->FindVoice(emitter);
    }

    // The live voice that started first, or none. A pending voice (startSeq 0) counts as the oldest.
    std::optional<std::uint32_t> FindOldestVoice(bool allowLooping) const
    {
        std::optional<std::uint32_t> oldest;
        std::uint64_t oldestStartSeq = std::numeric_limits<std::uint64_t>::max();
        for (std::uint32_t slot = 0; slot < voices.size(); ++slot)
        {
            const VoiceSlot& voice = voices[slot];
            if (!voice.alive || (!allowLooping && voice.opts.loop) || voice.startSeq >= oldestStartSeq)
                continue;
            oldestStartSeq = voice.startSeq;
            oldest = slot;
        }
        return oldest;
    }

    // Matches the MA_SOUND_FLAG_NO_SPATIALIZATION choice made when the sound starts.
    static bool IsSpatialized(const VoiceSlot& v) { return v.is3D || v.opts.spatialized; }

    // Hands a voice's place to the mixer: its offset from the audio origin, subtracted in 64-bit
    // and rounded once. The voice's sound must be initialized.
    void HandVoicePosition(VoiceSlot& voice)
    {
        const Mathematics::Vector3 offset = voice.position - audioOrigin;
        ma_sound_set_position(&voice.sound, offset.x, offset.y, offset.z);
    }

    // The listener whose position is the audio origin. The mixer hears every sound from it.
    static constexpr std::uint32_t kAudioOriginListener = 0;
    // The mixer's space is the world moved by this point, so the values it gets stay small near
    // the listener. Equal to the position of listener kAudioOriginListener.
    Mathematics::WorldPosition audioOrigin;
    // The last state of each listener, so that each can be handed again when the origin moves.
    std::vector<ListenerState> listeners;

    // Asset hot-reload integration (queue-only callback)
    std::mutex assetEventMutex;
    std::vector<GUID> pendingAudioReloads;
    std::vector<GUID> pendingAudioDestroys;
    uint32 assetCallbackHandle = 0;

    FlatMap<GUID, AudioClipHandle> guidToClip;
    std::vector<ClipSlot> clips;

    std::vector<VoiceSlot> voices;
    std::vector<std::uint32_t> freeVoices;
    std::uint64_t nextVoiceStartSeq = 1;

    AudioClipHandle windClip{};
    AudioEmitterHandle windVoice{};
    float windTarget = 0.0f;
    float windLevel = 0.0f;

    MixerSnapshotManager snapshotManager;
    ReverbZoneManager reverbZones;
    ReverbZoneParameters baseReverb{};
    bool hasBaseReverb = false;
};

AudioSystem::AudioSystem(AssetManager& assets)
    : m_Assets(&assets)
{
    m_Impl = std::make_unique<Impl>();
}

AudioSystem::~AudioSystem()
{
    Shutdown();
}

bool AudioSystem::Initialize(const AudioSystemConfig& config)
{
    if (m_Initialized)
    {
        return true;
    }

    m_Config = config;
    m_Config.output = ResolveAudioOutput(config.output, std::getenv(kAudioOutputEnvVar));
    m_SpatializationMode = config.spatializationMode;

    m_Backend = std::make_unique<MiniaudioBackend>();
    if (!m_Backend->Initialize(m_Config))
    {
        Logger::Log::Warning("AudioSystem: backend init failed; audio disabled");
        m_Backend.reset();
        m_Initialized = false;
        return false;
    }

    m_Initialized = true;
    m_Backend->SetOutputMuted(m_MasterMuted);
    if (m_Impl)
    {
        const std::uint32_t totalVoiceCap = EffectiveTotalVoiceCap();
        m_Impl->clips.reserve(256);
        m_Impl->voices.reserve(totalVoiceCap);
        m_Impl->freeVoices.reserve(totalVoiceCap);
        m_Impl->audioOrigin = Mathematics::WorldPosition{};
        m_Impl->listeners.assign(ma_engine_get_listener_count(m_Backend->GetEngine()), ListenerState{});
    }

    // Install asset event callback (queue-only; may be called from non-main threads).
    if (m_Assets && m_Impl && m_Impl->assetCallbackHandle == 0)
    {
        m_Impl->assetCallbackHandle = m_Assets->GetEventDispatcher().AddCallback(
            [this](const AssetEvent& e)
            {
                if (!m_Impl)
                    return;
                if (e.Type != AssetType::Audio)
                    return;

                std::lock_guard<std::mutex> lk(m_Impl->assetEventMutex);
                if (e.EventType == AssetEventType::AssetReloaded)
                {
                    m_Impl->pendingAudioReloads.push_back(e.AssetGuid);
                }
                else if (e.EventType == AssetEventType::AssetDestroyed)
                {
                    m_Impl->pendingAudioDestroys.push_back(e.AssetGuid);
                }
            });
    }

    Logger::Log::Info("AudioSystem initialized");
    return true;
}

void AudioSystem::Shutdown()
{
    if (!m_Initialized)
    {
        return;
    }

    if (m_Backend)
    {
        // Stop and free all voices before tearing down engine.
        if (m_Impl)
        {
            for (auto& v : m_Impl->voices)
            {
                if (!v.alive)
                    continue;
                Impl::UninitVoiceResources(v);
                v.alive = false;
                v.state = Impl::VoiceState::Empty;
                v.startSeq = 0;
            }
        }

        m_Backend->Shutdown();
        m_Backend.reset();
    }

    if (m_Impl)
    {
        if (m_Assets && m_Impl->assetCallbackHandle != 0)
        {
            m_Assets->GetEventDispatcher().RemoveCallback(m_Impl->assetCallbackHandle);
            m_Impl->assetCallbackHandle = 0;
        }

        m_Impl->guidToClip.Clear();
        m_Impl->windClip = {};
        m_Impl->windVoice = {};
        m_Impl->windTarget = m_Impl->windLevel = 0.0f;
        m_Impl->clips.clear();
        m_Impl->voices.clear();
        m_Impl->freeVoices.clear();
        m_Impl->listeners.clear();
        m_Impl->snapshotManager.Clear();
        m_Impl->reverbZones.Clear();
        m_Impl->baseReverb = ReverbZoneParameters{};
        m_Impl->hasBaseReverb = false;
    }

    m_Initialized = false;
    Logger::Log::Info("AudioSystem shutdown");
}

void AudioSystem::SetListenerWind(float metersPerSecond)
{
    if (m_Initialized && std::isfinite(metersPerSecond))
        m_Impl->windTarget = Math::Clamp01(metersPerSecond / 14.0f);
}

void AudioSystem::Update(float dt)
{
    if (!m_Initialized || !m_Backend)
    {
        return;
    }
    m_Backend->Update(dt);

    if (!m_Impl)
        return;

    // Advance timed mixer snapshot crossfades (applied across bus gains, DSP racks, and reverb).
    bool snapshotUpdatedReverb = false;
    {
        MixerSnapshot blended{};
        if (m_Impl->snapshotManager.Advance(dt, blended))
        {
            ApplyMixerSnapshot(blended);
            snapshotUpdatedReverb = true;
        }
    }

    // Evaluate spatial reverb zones around listener 0 when registered.
    if (!snapshotUpdatedReverb && !m_Impl->reverbZones.Empty())
    {
        const Mathematics::WorldPosition lp = GetListenerPosition(0u);
        const Mathematics::Vector3 listenerVec{
            static_cast<float>(lp.X),
            static_cast<float>(lp.Y),
            static_cast<float>(lp.Z),
        };
        const ReverbZoneParameters fallback = m_Impl->hasBaseReverb ? m_Impl->baseReverb : ReverbZoneParameters{};
        const ReverbZoneParameters eval = m_Impl->reverbZones.Evaluate(listenerVec, fallback);
        m_Backend->SetReverbParameters(eval.ComputeEffectiveRoomSize(), eval.Damping, eval.WetMix);
    }

    // One ambient voice per mixer, independent of the number of views or overlapping zones.
    // Play2D pumps Update(0) to start pending voices. Only a timed tick consumes wind.
    if (dt > 0.0f && (m_Impl->windTarget > 0.0f || m_Impl->windLevel > 0.0f))
    {
        const float target = m_Impl->windTarget;
        m_Impl->windTarget = 0.0f;
        float& level = m_Impl->windLevel;
        level += (target - level) * (1.0f - std::exp(-dt * 6.0f));
        if (level < 0.001f && target == 0.0f)
        {
            Stop(m_Impl->windVoice);
            m_Impl->windVoice = {};
            level = 0.0f;
        }
        else
        {
            if (!m_Impl->windClip.IsValid())
            {
                const auto clip = SynthesizeWind();
                m_Impl->windClip = CreatePcmClip(clip.Samples, clip.SampleRate);
            }
            if (!IsAlive(m_Impl->windVoice) && GetAliveVoiceCount() < m_Config.maxVoices)
            {
                PlayOptions opts;
                opts.loop = true;
                opts.bus = 2u;
                opts.volume = 0.0f;
                m_Impl->windVoice = Play2D(m_Impl->windClip, opts);
            }
            SetVolume(m_Impl->windVoice, 0.38f * level);
            SetPitch(m_Impl->windVoice, 0.76f + 0.48f * level);
        }
    }

    // 0) Pump asset events (thread-safe queue). This is important for hot-reload:
    // we stop affected voices and refresh clip data from the reloaded asset.
    {
        std::vector<GUID> reloads;
        std::vector<GUID> destroys;
        {
            std::lock_guard<std::mutex> lk(m_Impl->assetEventMutex);
            reloads.swap(m_Impl->pendingAudioReloads);
            destroys.swap(m_Impl->pendingAudioDestroys);
        }

        auto dedupe = [](std::vector<GUID>& v)
        {
            if (v.size() <= 1)
                return;
            std::sort(v.begin(), v.end());
            v.erase(std::unique(v.begin(), v.end()), v.end());
        };

        dedupe(reloads);
        dedupe(destroys);

        for (const GUID& g : destroys)
        {
            const AudioClipHandle* known = m_Impl->guidToClip.Find(g);
            if (!known)
                continue;

            const AudioClipHandle clip = *known;
            const std::uint32_t slotIndex = clip.Index();
            if (slotIndex >= m_Impl->clips.size())
                continue;

            StopVoicesForClip(clip);

            auto& c = m_Impl->clips[slotIndex];
            c.future.reset();
            c.pcmF32.clear();
            c.encodedBytes.clear();
            c.pcmFormat = ma_format_unknown;
            c.channels = 0;
            c.sampleRate = 0;
            c.frameCount = 0;
            c.state = Impl::ClipState::Failed;
            c.error = "Audio asset destroyed";
        }

        for (const GUID& g : reloads)
        {
            const AudioClipHandle* known = m_Impl->guidToClip.Find(g);
            if (!known)
                continue;

            const AudioClipHandle clip = *known;
            const std::uint32_t slotIndex = clip.Index();
            if (slotIndex >= m_Impl->clips.size())
                continue;

            StopVoicesForClip(clip);

            auto& c = m_Impl->clips[slotIndex];
            c.future.reset();

            SharedPtr<Asset> base = m_Assets ? m_Assets->GetAsset(g) : nullptr;
            auto* a = base ? dynamic_cast<AudioAsset*>(base.get()) : nullptr;
            if (!a || !a->IsLoaded())
            {
                c.pcmF32.clear();
                c.encodedBytes.clear();
                c.pcmFormat = ma_format_unknown;
                c.channels = 0;
                c.sampleRate = 0;
                c.frameCount = 0;
                c.state = Impl::ClipState::Failed;
                c.error = "Reloaded audio asset not available/loaded";
                continue;
            }

            (void)Impl::FillFromAudioAsset(*a, c);
        }
    }

    // 1) Promote any loaded clips.
    for (auto& c : m_Impl->clips)
    {
        if (!c.alive)
            continue;

        // Handle async loading clips
        if (c.state == Impl::ClipState::Loading && c.future.has_value())
        {
            // Non-blocking poll.
            if (c.future->wait_for(std::chrono::milliseconds(0)) != std::future_status::ready)
                continue;

            SharedPtr<Asset> base = c.future->get();
            c.future.reset();

            SharedPtr<AudioAsset> a;
            if (base)
            {
                a = std::dynamic_pointer_cast<AudioAsset>(base);
                if (!a)
                {
                    // Fallback: try dynamic_cast on raw pointer
                    AudioAsset* rawPtr = dynamic_cast<AudioAsset*>(base.get());
                    if (rawPtr)
                    {
                        a = std::shared_ptr<AudioAsset>(base, rawPtr);
                    }
                    else if (base->GetType() == AssetType::Audio)
                    {
                        // Last resort: if asset type is Audio, use static_cast
                        a = std::static_pointer_cast<AudioAsset>(base);
                        Logger::Log::Debug("Audio: Used static_cast workaround for async load (GUID={})", c.guid.ToString());
                    }
                }
            }
            
            if (!a || !a->IsLoaded())
            {
                c.state = Impl::ClipState::Failed;
                c.error = "Asset load failed or asset is not AudioAsset";
                Logger::Log::Warning("Audio: Async load failed for GUID={}, a={}, loaded={}", 
                    c.guid.ToString(), (a != nullptr), (a ? a->IsLoaded() : false));
                continue;
            }

            if (!Impl::FillFromAudioAsset(*a, c))
            {
                Logger::Log::Warning("Audio: FillFromAudioAsset failed for async-loaded asset GUID={}, error='{}'", 
                    c.guid.ToString(), c.error);
            }
            continue;
        }

        // Retry failed clips if asset is now available and loaded
        if (c.state == Impl::ClipState::Failed && m_Assets)
        {
            SharedPtr<Asset> existing = m_Assets->GetAsset(c.guid);
            if (existing)
            {
                SharedPtr<AudioAsset> a = std::dynamic_pointer_cast<AudioAsset>(existing);
                if (!a)
                {
                    // Fallback: try dynamic_cast on raw pointer (workaround for RTTI issues)
                    AudioAsset* rawPtr = dynamic_cast<AudioAsset*>(existing.get());
                    if (rawPtr)
                    {
                        a = std::shared_ptr<AudioAsset>(existing, rawPtr);
                    }
                    else if (existing->GetType() == AssetType::Audio)
                    {
                        // Last resort: if asset type is Audio, use static_cast
                        a = std::static_pointer_cast<AudioAsset>(existing);
                        Logger::Log::Debug("Audio: Used static_cast workaround for retry (GUID={})", c.guid.ToString());
                    }
                }
                
                if (a && a->IsLoaded())
                {
                    Logger::Log::Debug("Audio: Retrying failed clip - asset is now loaded (GUID={})", c.guid.ToString());
                    c.error.clear();
                    if (Impl::FillFromAudioAsset(*a, c))
                    {
                        Logger::Log::Info("Audio: Successfully recovered failed clip (GUID={})", c.guid.ToString());
                    }
                    else
                    {
                        Logger::Log::Warning("Audio: Retry FillFromAudioAsset still failed for GUID={}, error='{}'", 
                            c.guid.ToString(), c.error);
                    }
                }
            }
        }
    }

    // 2) Advance virtual voice cursors and reap finished virtual one-shots.
    if (dt > 0.0f)
    {
        for (std::uint32_t slot = 0; slot < m_Impl->voices.size(); ++slot)
        {
            auto& v = m_Impl->voices[slot];
            if (!v.alive || v.state != Impl::VoiceState::Virtual || v.paused)
                continue;
            const double sr = static_cast<double>(std::max(1u, v.clipSampleRate));
            const double pitch = static_cast<double>(std::max(0.0f, v.opts.pitch));
            v.virtualCursorFrames += static_cast<double>(dt) * pitch * sr;
            if (v.clipKnownLength && v.clipFrameCount > 0u)
            {
                const double len = static_cast<double>(v.clipFrameCount);
                if (v.opts.loop)
                {
                    v.virtualCursorFrames = std::fmod(v.virtualCursorFrames, len);
                }
                else if (v.virtualCursorFrames >= len)
                {
                    v.alive = false;
                    v.state = Impl::VoiceState::Empty;
                    v.startSeq = 0;
                    v.sourceType = Impl::SourceType::None;
                    v.clip = AudioClipHandle{};
                    v.virtualCursorFrames = 0.0;
                    v.version = NextSlotVersion(v.version);
                    m_Impl->freeVoices.push_back(slot);
                }
            }
        }
    }

    // 3) Start pending voices or rebalance physical/virtual voice residency.
    if (IsVirtualizationEnabled())
    {
        RebalanceVoices();
    }
    else
    {
        for (std::uint32_t slot = 0; slot < m_Impl->voices.size(); ++slot)
        {
            auto& v = m_Impl->voices[slot];
            if (!v.alive || v.state != Impl::VoiceState::Pending || v.paused)
                continue;

            bool shouldStop = false;
            (void)m_Impl->StartOrPromoteVoice(*m_Backend, v, slot, m_SpatializationMode, 0u, shouldStop);
            if (shouldStop)
                Stop(AudioEmitterHandle(slot, v.version));
        }
    }

    // Keep binaural direction/distance gain fresh for active spatialized voices.
    if (m_SpatializationMode == SpatializationMode::Binaural)
    {
        for (auto& v : m_Impl->voices)
        {
            if (v.alive && v.state == Impl::VoiceState::Playing && v.soundInit && Impl::IsSpatialized(v))
                m_Impl->ApplyVoiceSpatialization(*m_Backend, v, m_SpatializationMode, /*snapBinaural*/ false);
        }
    }

    // 4) Reap finished physical voices (non-looping).
    for (std::uint32_t slot = 0; slot < m_Impl->voices.size(); ++slot)
    {
        auto& v = m_Impl->voices[slot];
        if (!v.alive || v.state != Impl::VoiceState::Playing || !v.soundInit || v.paused)
            continue;

        if (!v.opts.loop && ma_sound_at_end(&v.sound))
        {
            Impl::UninitVoiceResources(v);
            v.alive = false;
            v.state = Impl::VoiceState::Empty;
            v.startSeq = 0;
            v.sourceType = Impl::SourceType::None;
            v.clip = AudioClipHandle{};
            v.virtualCursorFrames = 0.0;
            v.version = NextSlotVersion(v.version);
            m_Impl->freeVoices.push_back(slot);
        }
    }

    // Per-bus VU: bus 0 from device callback; buses 1-5 from per-bus PCM meter nodes in the backend (no override here).
}

AudioClipHandle AudioSystem::ResolveClip(const GUID& guid)
{
    if (!m_Impl)
        return AudioClipHandle{};

    // Fast path: already known.
    if (const AudioClipHandle* known = m_Impl->guidToClip.Find(guid))
        return *known;

    // A new slot: a clip slot keeps its GUID until Shutdown, so clip slots are never reused.
    const std::uint32_t slotIndex = static_cast<std::uint32_t>(m_Impl->clips.size());
    m_Impl->clips.emplace_back();

    auto& slot = m_Impl->clips[slotIndex];
    slot.alive = true;
    slot.guid = guid;
    slot.state = Impl::ClipState::Loading;
    slot.error.clear();
    slot.future.reset();
    slot.pcmFormat = ma_format_unknown;
    slot.channels = 0;
    slot.sampleRate = 0;
    slot.frameCount = 0;
    slot.pcmF32.clear();
    slot.encodedBytes.clear();

    const AudioClipHandle handle(slotIndex, slot.version);
    m_Impl->guidToClip.InsertOrAssign(guid, handle);

    // If already loaded, populate immediately; otherwise kick async load.
    if (!m_Assets)
    {
        slot.state = Impl::ClipState::Failed;
        slot.error = "No AssetManager";
        return handle;
    }

    SharedPtr<Asset> existing = m_Assets->GetAsset(guid);
    if (existing)
    {
        Logger::Log::Debug("Audio: ResolveClip - Found existing asset for GUID={}, type={}, state={}", 
            guid.ToString(), 
            AssetTypeToString(existing->GetType()),
            AssetStateToString(existing->GetState()));
            
        // Try dynamic_pointer_cast first
        SharedPtr<AudioAsset> a = std::dynamic_pointer_cast<AudioAsset>(existing);
        if (!a)
        {
            // Fallback: try dynamic_cast on raw pointer and wrap if successful
            AudioAsset* rawPtr = dynamic_cast<AudioAsset*>(existing.get());
            if (rawPtr)
            {
                // If dynamic_cast works on raw pointer, the issue is with dynamic_pointer_cast
                // This can happen with some compiler/RTTI configurations
                // Create a new shared_ptr that shares ownership with the original
                a = std::shared_ptr<AudioAsset>(existing, rawPtr);
                Logger::Log::Debug("Audio: ResolveClip - Used raw pointer dynamic_cast workaround for GUID={}", guid.ToString());
            }
            else
            {
                // Last resort: if asset type is Audio, use static_cast
                // This is safe because we've verified the asset type is Audio
                // The dynamic_cast failure is likely due to RTTI issues across translation units
                if (existing->GetType() == AssetType::Audio)
                {
                    // Type matches, safe to use static_cast
                    a = std::static_pointer_cast<AudioAsset>(existing);
                    Logger::Log::Debug("Audio: ResolveClip - Used static_cast workaround for GUID={} (dynamic_cast failed but type is Audio)", guid.ToString());
                }
                else
                {
                    slot.state = Impl::ClipState::Failed;
                    slot.error = "Asset is not an AudioAsset";
                    const auto* existingAsset = existing.get();
                    Logger::Log::Warning("Audio: ResolveClip - Asset with GUID={} is not an AudioAsset (type={}, name={}, actual type={})", 
                        guid.ToString(), 
                        AssetTypeToString(existing->GetType()),
                        existing->GetName(),
                        typeid(*existingAsset).name());
                    return handle;
                }
            }
        }
        
        if (a->IsLoaded())
        {
            Logger::Log::Debug("Audio: ResolveClip - Asset is loaded, filling clip data (GUID={}, format={}, sampleRate={}, channels={})", 
                guid.ToString(),
                (int)a->GetFormat(),
                a->GetSampleRate(),
                (int)a->GetChannels());
                
            if (!Impl::FillFromAudioAsset(*a, slot))
            {
                Logger::Log::Warning("Audio: ResolveClip - FillFromAudioAsset failed for GUID={}, error='{}'", 
                    guid.ToString(), slot.error);
            }
            else
            {
                Logger::Log::Debug("Audio: ResolveClip - Successfully populated clip from loaded asset (GUID={}, state={})", 
                    guid.ToString(), (int)slot.state);
            }
            return handle;
        }
        else
        {
            // Asset exists but isn't loaded yet - kick async load and wait for it
            Logger::Log::Debug("Audio: ResolveClip - Asset exists but not loaded yet (state={}), requesting async load (GUID={})", 
                AssetStateToString(existing->GetState()), guid.ToString());
            slot.future.emplace(m_Assets->LoadAssetAsync(guid, AssetLoadPriority::High));
            return handle;
        }
    }

    // Not loaded yet. Request async load.
    slot.future.emplace(m_Assets->LoadAssetAsync(guid, AssetLoadPriority::Normal));
    return handle;
}

AudioClipHandle AudioSystem::ResolveClip(const GameEngine::AudioAsset& asset)
{
    const AudioClipHandle h = ResolveClip(asset.GetGUID());
    if (!m_Impl || !h.IsValid())
        return h;

    const std::uint32_t slotIndex = h.Index();
    if (slotIndex >= m_Impl->clips.size())
        return h;

    auto& slot = m_Impl->clips[slotIndex];
    if (!slot.alive || slot.version != h.Version())
        return h;

    if (asset.IsLoaded())
    {
        slot.future.reset();
        (void)Impl::FillFromAudioAsset(asset, slot);
    }

    return h;
}

AudioEmitterHandle AudioSystem::Play2D(const GUID& guid, const PlayOptions& opts)
{
    if (!m_Initialized || !m_Backend || !m_Impl)
    {
        Logger::Log::Warning("Audio: Play2D failed - AudioSystem not initialized (initialized={}, backend={}, impl={})", 
            m_Initialized, (m_Backend != nullptr), (m_Impl != nullptr));
        return AudioEmitterHandle{};
    }
    
    Logger::Log::Debug("Audio: Play2D requested for GUID={}", guid.ToString());
    AudioClipHandle clip = ResolveClip(guid);
    if (!clip.IsValid())
    {
        Logger::Log::Warning("Audio: Play2D failed - ResolveClip returned invalid handle for GUID={}", guid.ToString());
        return AudioEmitterHandle{};
    }
    
    return Play2D(clip, opts);
}

AudioEmitterHandle AudioSystem::Play2D(const GameEngine::AudioAsset& asset, const PlayOptions& opts)
{
    return Play2D(asset.GetGUID(), opts);
}

AudioEmitterHandle AudioSystem::Play2D(AudioClipHandle clip, const PlayOptions& opts)
{
    if (!m_Initialized || !m_Backend || !m_Impl)
    {
        Logger::Log::Warning("Audio: Play2D failed - AudioSystem not initialized");
        return AudioEmitterHandle{};
    }
    if (!clip.IsValid())
    {
        Logger::Log::Warning("Audio: Play2D failed - invalid clip handle");
        return AudioEmitterHandle{};
    }
    
    // Check clip state
    const std::uint32_t clipIdx = clip.Index();
    if (clipIdx < m_Impl->clips.size())
    {
        const auto& c = m_Impl->clips[clipIdx];
        if (c.alive && c.version == clip.Version())
        {
            Logger::Log::Debug("Audio: Play2D - clip state={}, error='{}'", 
                (int)c.state, c.error.empty() ? "none" : c.error);
        }
    }

    const std::optional<std::uint32_t> slotIndex = TakeVoiceSlot();
    if (!slotIndex)
        return AudioEmitterHandle{};

    auto& v = m_Impl->voices[*slotIndex];
    v.alive = true;
    v.state = Impl::VoiceState::Pending;
    v.paused = false;
    v.startSeq = 0;
    v.clip = clip;
    v.opts = SanitizePlayOptions(opts, opts.spatialized, *slotIndex);
    v.lowPassCutoffHz = 20000.0f;
    v.is3D = false;
    v.world = 0;
    v.position = Mathematics::WorldPosition{};
    v.velocity = Mathematics::Vector3{};
    v.virtualCursorFrames = 0.0;
    v.clipFrameCount = 0u;
    v.clipSampleRate = 48000u;
    v.clipKnownLength = false;
    v.sourceType = Impl::SourceType::None;
    v.soundInit = false;
    v.lpfNodeInit = false;
    v.binauralNodeInit = false;
    v.bufferRefInit = false;
    v.decoderInit = false;

    const AudioEmitterHandle handle(*slotIndex, v.version);

    // Start immediately if possible to avoid 1-frame latency for callers like the Inspector.
    Update(0.0f);

    return handle;
}

std::optional<std::uint32_t> AudioSystem::TakeVoiceSlot()
{
    const std::uint32_t totalCap = EffectiveTotalVoiceCap();
    if (m_Impl->freeVoices.empty() && m_Impl->voices.size() < totalCap)
    {
        m_Impl->voices.emplace_back();
        return static_cast<std::uint32_t>(m_Impl->voices.size() - 1);
    }

    if (m_Impl->freeVoices.empty())
    {
        std::optional<std::uint32_t> victim;
        if (IsVirtualizationEnabled())
        {
            // When even virtual slots are saturated, evict the lowest-priority/quietest virtualizable voice.
            std::uint8_t worstPrio = 255u;
            float worstAud = std::numeric_limits<float>::infinity();
            for (std::uint32_t slot = 0; slot < m_Impl->voices.size(); ++slot)
            {
                const Impl::VoiceSlot& voice = m_Impl->voices[slot];
                if (!voice.alive || !voice.opts.allowVirtualization)
                    continue;
                const float aud = m_Impl->ComputeVoiceAudibility(voice);
                if (!victim || voice.opts.priority < worstPrio ||
                    (voice.opts.priority == worstPrio && aud < worstAud))
                {
                    victim = slot;
                    worstPrio = voice.opts.priority;
                    worstAud = aud;
                }
            }
        }
        if (!victim)
            victim = m_Impl->FindOldestVoice(/*allowLooping*/ false);
        if (!victim)
            victim = m_Impl->FindOldestVoice(/*allowLooping*/ true);
        if (!victim)
            return std::nullopt;
        Stop(AudioEmitterHandle(*victim, m_Impl->voices[*victim].version));
        if (m_Impl->freeVoices.empty())
            return std::nullopt;
    }

    const std::uint32_t slotIndex = m_Impl->freeVoices.back();
    m_Impl->freeVoices.pop_back();
    return slotIndex;
}

void AudioSystem::StopVoicesForClip(AudioClipHandle clip)
{
    if (!clip.IsValid())
        return;
    for (std::uint32_t slot = 0; slot < m_Impl->voices.size(); ++slot)
    {
        const Impl::VoiceSlot& voice = m_Impl->voices[slot];
        if (!voice.alive || voice.clip != clip)
            continue;
        Stop(AudioEmitterHandle(slot, voice.version));
    }
}

AudioEmitterHandle AudioSystem::Play3D(const GameEngine::AudioAsset& asset,
                                       AudioWorldId world,
                                       const Mathematics::WorldPosition& position,
                                       const Mathematics::Vector3& velocity,
                                       const PlayOptions& opts)
{
    return Play3D(asset.GetGUID(), world, position, velocity, opts);
}

AudioEmitterHandle AudioSystem::Play3D(const GUID& guid,
                                       AudioWorldId world,
                                       const Mathematics::WorldPosition& position,
                                       const Mathematics::Vector3& velocity,
                                       const PlayOptions& opts)
{
    if (!m_Initialized || !m_Backend || !m_Impl)
        return AudioEmitterHandle{};
    return Play3D(ResolveClip(guid), world, position, velocity, opts);
}

AudioEmitterHandle AudioSystem::Play3D(AudioClipHandle clip,
                                       AudioWorldId world,
                                       const Mathematics::WorldPosition& position,
                                       const Mathematics::Vector3& velocity,
                                       const PlayOptions& opts)
{
    if (!m_Initialized || !m_Backend || !m_Impl)
        return AudioEmitterHandle{};
    if (!clip.IsValid())
        return AudioEmitterHandle{};

    const std::optional<std::uint32_t> slotIndex = TakeVoiceSlot();
    if (!slotIndex)
        return AudioEmitterHandle{};

    auto& v = m_Impl->voices[*slotIndex];
    v.alive = true;
    v.state = Impl::VoiceState::Pending;
    v.paused = false;
    v.startSeq = 0;
    v.clip = clip;
    v.opts = SanitizePlayOptions(opts, /*spatialized*/ true, *slotIndex);
    v.lowPassCutoffHz = 20000.0f;
    v.is3D = true;
    v.world = world;
    v.position = position;
    v.velocity = velocity;
    v.virtualCursorFrames = 0.0;
    v.clipFrameCount = 0u;
    v.clipSampleRate = 48000u;
    v.clipKnownLength = false;
    v.sourceType = Impl::SourceType::None;
    v.soundInit = false;
    v.lpfNodeInit = false;
    v.binauralNodeInit = false;
    v.bufferRefInit = false;
    v.decoderInit = false;

    const AudioEmitterHandle handle(*slotIndex, v.version);

    Update(0.0f);
    return handle;
}

void AudioSystem::SetListener(AudioWorldId /*world*/, std::uint32_t listenerIndex, const ListenerState& state)
{
    if (!m_Initialized || !m_Backend || listenerIndex >= m_Impl->listeners.size())
        return;

    m_Impl->listeners[listenerIndex] = state;
    if (listenerIndex == Impl::kAudioOriginListener && state.Position != m_Impl->audioOrigin)
    {
        MoveAudioOrigin(state.Position);
        return;
    }
    m_Backend->SetListener(listenerIndex, state.Position - m_Impl->audioOrigin, state);
}

void AudioSystem::MoveAudioOrigin(const Mathematics::WorldPosition& origin)
{
    m_Impl->audioOrigin = origin;
    for (std::uint32_t listener = 0; listener < m_Impl->listeners.size(); ++listener)
    {
        const ListenerState& state = m_Impl->listeners[listener];
        m_Backend->SetListener(listener, state.Position - origin, state);
    }
    for (Impl::VoiceSlot& voice : m_Impl->voices)
    {
        if (voice.alive && voice.soundInit && Impl::IsSpatialized(voice))
        {
            if (m_SpatializationMode == SpatializationMode::Binaural)
                m_Impl->ApplyVoiceSpatialization(*m_Backend, voice, m_SpatializationMode, /*snapBinaural*/ false);
            else
                m_Impl->HandVoicePosition(voice);
        }
    }
}

void AudioSystem::SetEmitter3D(AudioEmitterHandle emitter,
                               AudioWorldId world,
                               const Mathematics::WorldPosition& position,
                               const Mathematics::Vector3& velocity)
{
    if (!m_Initialized || !m_Impl)
        return;
    if (!emitter.IsValid())
        return;

    const std::uint32_t slotIndex = emitter.Index();
    if (slotIndex >= m_Impl->voices.size())
        return;

    auto& v = m_Impl->voices[slotIndex];
    if (!v.alive || v.version != emitter.Version())
        return;

    v.is3D = true;
    v.world = world;
    v.position = position;
    v.velocity = velocity;

    if (v.soundInit)
    {
        if (m_SpatializationMode == SpatializationMode::Binaural && m_Backend)
        {
            m_Impl->ApplyVoiceSpatialization(*m_Backend, v, m_SpatializationMode, /*snapBinaural*/ false);
        }
        else
        {
            m_Impl->HandVoicePosition(v);
            ma_sound_set_velocity(&v.sound, v.velocity.x, v.velocity.y, v.velocity.z);
        }
    }
}

void AudioSystem::Stop(AudioEmitterHandle emitter)
{
    if (!m_Impl)
        return;
    if (!emitter.IsValid())
        return;

    const std::uint32_t slotIndex = emitter.Index();
    if (slotIndex >= m_Impl->voices.size())
        return;

    auto& v = m_Impl->voices[slotIndex];
    if (!v.alive || v.version != emitter.Version())
        return;

    Impl::UninitVoiceResources(v);

    v.alive = false;
    v.state = Impl::VoiceState::Empty;
    v.startSeq = 0;
    v.sourceType = Impl::SourceType::None;
    v.clip = AudioClipHandle{};
    v.virtualCursorFrames = 0.0;
    v.clipFrameCount = 0u;
    v.clipKnownLength = false;

    v.version = NextSlotVersion(v.version);
    m_Impl->freeVoices.push_back(slotIndex);
}

void AudioSystem::StopAllVoices()
{
    if (!m_Impl)
        return;

    m_Impl->windTarget = m_Impl->windLevel = 0.0f;
    m_Impl->windVoice = {};
    // Walk the slots, not the free list: Stop() raises each slot's version and frees the slot.
    for (std::uint32_t slot = 0; slot < m_Impl->voices.size(); ++slot)
    {
        auto& v = m_Impl->voices[slot];
        if (!v.alive)
            continue;
        AudioEmitterHandle h(slot, v.version);
        Stop(h);
    }
}

bool AudioSystem::IsAlive(AudioEmitterHandle emitter) const
{
    if (!m_Impl)
        return false;
    if (!emitter.IsValid())
        return false;

    const std::uint32_t slotIndex = emitter.Index();
    if (slotIndex >= m_Impl->voices.size())
        return false;

    const auto& v = m_Impl->voices[slotIndex];
    return v.alive && v.version == emitter.Version();
}

bool AudioSystem::IsPlaying(AudioEmitterHandle emitter) const
{
    if (!IsAlive(emitter))
        return false;

    const std::uint32_t slotIndex = emitter.Index();
    const auto& v = m_Impl->voices[slotIndex];
    if (!v.soundInit)
        return false;

    return ma_sound_is_playing(&v.sound) != MA_FALSE;
}

void AudioSystem::SetVolume(AudioEmitterHandle emitter, float linearVolume)
{
    Impl::VoiceSlot* v = m_Impl ? m_Impl->FindVoice(emitter) : nullptr;
    if (!v || !IsFiniteVoiceValue(linearVolume, "volume", emitter.Index()))
        return;
    v->opts.volume = std::max(linearVolume, 0.0f);
    if (v->soundInit)
    {
        if (m_SpatializationMode == SpatializationMode::Binaural && Impl::IsSpatialized(*v))
        {
            const float dist = (v->position - m_Impl->audioOrigin).Length();
            ma_sound_set_volume(&v->sound, v->opts.volume * EvaluateFalloffGain(v->opts.falloff, dist));
        }
        else
        {
            ma_sound_set_volume(&v->sound, v->opts.volume);
        }
    }
}

void AudioSystem::SetPitch(AudioEmitterHandle emitter, float pitch)
{
    Impl::VoiceSlot* v = m_Impl ? m_Impl->FindVoice(emitter) : nullptr;
    if (!v || !IsFiniteVoiceValue(pitch, "pitch", emitter.Index()) || !(pitch > 0.0f))
        return;
    v->opts.pitch = pitch;
    if (v->soundInit)
        ma_sound_set_pitch(&v->sound, pitch);
}

void AudioSystem::SetPan(AudioEmitterHandle emitter, float pan)
{
    Impl::VoiceSlot* v = m_Impl ? m_Impl->FindVoice(emitter) : nullptr;
    if (!v || Impl::IsSpatialized(*v) || !IsFiniteVoiceValue(pan, "pan", emitter.Index()))
        return;
    v->opts.pan = std::clamp(pan, -1.0f, 1.0f);
    if (v->soundInit)
        ma_sound_set_pan(&v->sound, v->opts.pan);
}

float AudioSystem::GetVolume(AudioEmitterHandle emitter) const
{
    const Impl::VoiceSlot* v = m_Impl ? m_Impl->FindVoice(emitter) : nullptr;
    if (!v)
        return 0.0f;
    if (m_SpatializationMode == SpatializationMode::Binaural && Impl::IsSpatialized(*v))
        return v->opts.volume;
    return v->soundInit ? ma_sound_get_volume(&v->sound) : v->opts.volume;
}

float AudioSystem::GetPitch(AudioEmitterHandle emitter) const
{
    const Impl::VoiceSlot* v = m_Impl ? m_Impl->FindVoice(emitter) : nullptr;
    if (!v)
        return 0.0f;
    return v->soundInit ? ma_sound_get_pitch(&v->sound) : v->opts.pitch;
}

float AudioSystem::GetPan(AudioEmitterHandle emitter) const
{
    const Impl::VoiceSlot* v = m_Impl ? m_Impl->FindVoice(emitter) : nullptr;
    if (!v)
        return 0.0f;
    return v->soundInit ? ma_sound_get_pan(&v->sound) : v->opts.pan;
}

void AudioSystem::Pause(AudioEmitterHandle emitter)
{
    Impl::VoiceSlot* v = m_Impl ? m_Impl->FindVoice(emitter) : nullptr;
    if (!v || v->paused)
        return;
    v->paused = true;
    // ma_sound_stop halts the node in place; the data source keeps its cursor.
    if (v->soundInit)
        ma_sound_stop(&v->sound);
}

void AudioSystem::Resume(AudioEmitterHandle emitter)
{
    Impl::VoiceSlot* v = m_Impl ? m_Impl->FindVoice(emitter) : nullptr;
    if (!v || !v->paused)
        return;
    v->paused = false;
    if (!v->soundInit)
    {
        // A virtual one-shot already past its clip length is left for the reaper on the next Update.
        return;
    }
    // ma_sound_start rewinds a sound sitting at its end; a finished one-shot
    // is left for the reaper instead of replaying.
    if (!v->opts.loop && ma_sound_at_end(&v->sound))
        return;
    ma_sound_start(&v->sound);
}

bool AudioSystem::IsPaused(AudioEmitterHandle emitter) const
{
    const Impl::VoiceSlot* v = m_Impl ? m_Impl->FindVoice(emitter) : nullptr;
    return v && v->paused;
}

void AudioSystem::SetFalloff(AudioEmitterHandle emitter, const AudioFalloff& falloff)
{
    Impl::VoiceSlot* v = m_Impl ? m_Impl->FindVoice(emitter) : nullptr;
    if (!v || !Impl::IsSpatialized(*v) || !IsUsableMinDistance(falloff.minDistance, emitter.Index()))
        return;
    v->opts.falloff = SanitizeFalloff(falloff);
    if (v->soundInit)
    {
        if (m_SpatializationMode == SpatializationMode::Binaural)
        {
            const float dist = (v->position - m_Impl->audioOrigin).Length();
            ma_sound_set_volume(&v->sound, v->opts.volume * EvaluateFalloffGain(v->opts.falloff, dist));
        }
        else
        {
            ApplyFalloff(v->sound, v->opts.falloff);
        }
    }
}

AudioFalloff AudioSystem::GetFalloff(AudioEmitterHandle emitter) const
{
    const Impl::VoiceSlot* v = m_Impl ? m_Impl->FindVoice(emitter) : nullptr;
    if (!v || !Impl::IsSpatialized(*v))
        return {};
    if (!v->soundInit || m_SpatializationMode == SpatializationMode::Binaural)
        return SanitizeFalloff(v->opts.falloff);
    AudioFalloff f{};
    f.model = FromMiniaudioModel(ma_sound_get_attenuation_model(&v->sound));
    f.minDistance = ma_sound_get_min_distance(&v->sound);
    f.maxDistance = ma_sound_get_max_distance(&v->sound);
    f.rolloff = ma_sound_get_rolloff(&v->sound);
    return f;
}

std::size_t AudioSystem::GetAliveVoiceCount() const
{
    if (!m_Impl)
        return 0;

    std::size_t count = 0;
    for (const auto& v : m_Impl->voices)
    {
        if (v.alive)
            ++count;
    }
    return count;
}

void AudioSystem::SetBusVolume(AudioBusId bus, float linearVolume)
{
    if (!m_Backend || !m_Initialized)
        return;
    m_Backend->SetBusVolume(bus, linearVolume);
}

float AudioSystem::GetBusVolume(AudioBusId bus) const
{
    if (!m_Backend || !m_Initialized)
        return 1.0f;
    return m_Backend->GetBusVolume(bus);
}

void AudioSystem::SetMasterMuted(bool muted)
{
    m_MasterMuted = muted;
    if (!m_Backend || !m_Initialized)
        return;
    m_Backend->SetOutputMuted(muted);
}

float AudioSystem::GetBusMeterLevel(AudioBusId bus) const
{
    if (!m_Backend || !m_Initialized)
        return 0.0f;
    return m_Backend->GetBusMeterLevel(bus);
}

float AudioSystem::GetOutputLatencyMs() const
{
    if (!m_Backend || !m_Initialized)
        return 0.0f;
    return m_Backend->GetOutputLatencyMs();
}

void AudioSystem::SetOutputCaptureCallback(OutputCaptureCallback callback)
{
    if (!m_Backend || !m_Initialized)
        return;
    m_Backend->SetOutputCaptureCallback(std::move(callback));
}

AudioClipHandle AudioSystem::CreatePcmClip(std::span<const float> samples,
                                           std::uint32_t sampleRate,
                                           std::uint32_t channels)
{
    if (!m_Impl || samples.empty() || sampleRate == 0u || channels == 0u)
        return AudioClipHandle{};
    if (samples.size() % channels != 0u)
        return AudioClipHandle{};

    std::uint32_t slotIndex = static_cast<std::uint32_t>(m_Impl->clips.size());
    for (std::uint32_t i = 0; i < m_Impl->clips.size(); ++i)
    {
        if (!m_Impl->clips[i].alive)
        {
            slotIndex = i;
            break;
        }
    }
    if (slotIndex == m_Impl->clips.size())
        m_Impl->clips.emplace_back();

    auto& slot = m_Impl->clips[slotIndex];
    slot.alive = true;
    slot.guid = GUID{};
    slot.error.clear();
    slot.future.reset();
    slot.encodedBytes.clear();
    slot.pcmFormat = ma_format_f32;
    slot.channels = static_cast<ma_uint32>(channels);
    slot.sampleRate = static_cast<ma_uint32>(sampleRate);
    slot.frameCount = static_cast<ma_uint64>(samples.size() / channels);
    slot.pcmF32.assign(samples.begin(), samples.end());
    slot.state = Impl::ClipState::ReadyPcm;

    return AudioClipHandle(slotIndex, slot.version);
}

void AudioSystem::ReleaseClip(AudioClipHandle clip)
{
    if (!m_Impl || !clip.IsValid() || clip.Index() >= m_Impl->clips.size())
        return;

    auto& slot = m_Impl->clips[clip.Index()];
    if (!slot.alive || slot.version != clip.Version())
        return;

    StopVoicesForClip(clip);
    if (!slot.guid.IsNull())
        m_Impl->guidToClip.Erase(slot.guid);

    slot.alive = false;
    slot.guid = GUID{};
    slot.future.reset();
    slot.pcmF32.clear();
    slot.encodedBytes.clear();
    slot.pcmFormat = ma_format_unknown;
    slot.channels = 0;
    slot.sampleRate = 0;
    slot.frameCount = 0;
    slot.state = Impl::ClipState::Empty;
    slot.version = NextSlotVersion(slot.version);
}

void AudioSystem::SetLowPassCutoffHz(AudioEmitterHandle emitter, float cutoffHz)
{
    Impl::VoiceSlot* v = m_Impl ? m_Impl->FindVoice(emitter) : nullptr;
    if (!v || !IsFiniteVoiceValue(cutoffHz, "lowPassCutoffHz", emitter.Index()))
        return;
    v->lowPassCutoffHz = std::clamp(cutoffHz, 150.0f, 20000.0f);
    if (v->soundInit && m_Backend)
        Impl::ApplyVoiceLowPass(*m_Backend, *v);
}

float AudioSystem::GetLowPassCutoffHz(AudioEmitterHandle emitter) const
{
    const Impl::VoiceSlot* v = m_Impl ? m_Impl->FindVoice(emitter) : nullptr;
    return v ? v->lowPassCutoffHz : 20000.0f;
}

void AudioSystem::SetReverbParameters(float roomSize, float damping, float wetMix)
{
    if (m_Backend && m_Initialized)
        m_Backend->SetReverbParameters(roomSize, damping, wetMix);
}

void AudioSystem::GetReverbParameters(float& roomSize, float& damping, float& wetMix) const
{
    if (!m_Backend || !m_Initialized)
    {
        roomSize = 0.55f;
        damping = 0.35f;
        wetMix = 0.0f;
        return;
    }
    m_Backend->GetReverbParameters(roomSize, damping, wetMix);
}

Mathematics::WorldPosition AudioSystem::GetListenerPosition(std::uint32_t listenerIndex) const
{
    if (!m_Impl || listenerIndex >= m_Impl->listeners.size())
        return Mathematics::WorldPosition{};
    return m_Impl->listeners[listenerIndex].Position;
}

std::size_t AudioSystem::GetPhysicalVoiceCount() const
{
    if (!m_Impl)
        return 0u;
    std::size_t count = 0u;
    for (const auto& v : m_Impl->voices)
    {
        if (v.alive && v.state == Impl::VoiceState::Playing)
            ++count;
    }
    return count;
}

std::size_t AudioSystem::GetVirtualVoiceCount() const
{
    if (!m_Impl)
        return 0u;
    std::size_t count = 0u;
    for (const auto& v : m_Impl->voices)
    {
        if (v.alive && v.state == Impl::VoiceState::Virtual)
            ++count;
    }
    return count;
}

void AudioSystem::SetPriority(AudioEmitterHandle emitter, std::uint8_t priority)
{
    Impl::VoiceSlot* v = m_Impl ? m_Impl->FindVoice(emitter) : nullptr;
    if (!v)
        return;
    v->opts.priority = priority;
}

std::uint8_t AudioSystem::GetPriority(AudioEmitterHandle emitter) const
{
    const Impl::VoiceSlot* v = m_Impl ? m_Impl->FindVoice(emitter) : nullptr;
    return v ? v->opts.priority : 0u;
}

bool AudioSystem::IsVirtual(AudioEmitterHandle emitter) const
{
    const Impl::VoiceSlot* v = m_Impl ? m_Impl->FindVoice(emitter) : nullptr;
    return v && v->state == Impl::VoiceState::Virtual;
}

std::uint64_t AudioSystem::GetVoiceCursorFrames(AudioEmitterHandle emitter) const
{
    const Impl::VoiceSlot* v = m_Impl ? m_Impl->FindVoice(emitter) : nullptr;
    if (!v)
        return 0u;
    if (v->soundInit)
    {
        ma_uint64 cursor = 0u;
        if (ma_sound_get_cursor_in_pcm_frames(&v->sound, &cursor) == MA_SUCCESS)
            return static_cast<std::uint64_t>(cursor);
    }
    return static_cast<std::uint64_t>(std::max(0.0, v->virtualCursorFrames));
}

void AudioSystem::SetMaxPhysicalVoices(std::uint32_t maxPhysicalVoices)
{
    if (m_Initialized && m_Impl)
    {
        const std::uint32_t maxAllowed = static_cast<std::uint32_t>(m_Impl->voices.capacity());
        if (maxPhysicalVoices > maxAllowed)
        {
            Logger::Log::Warning(
                "Audio: SetMaxPhysicalVoices({}) exceeded reserved voice capacity ({}); clamping.",
                maxPhysicalVoices, maxAllowed);
            maxPhysicalVoices = maxAllowed;
        }
    }
    m_Config.maxPhysicalVoices = maxPhysicalVoices;
    if (maxPhysicalVoices > 0u)
        m_Config.enableVoiceVirtualization = true;
    if (m_Initialized && m_Backend && m_Impl && IsVirtualizationEnabled())
        RebalanceVoices();
}

std::uint32_t AudioSystem::GetMaxPhysicalVoices() const
{
    return EffectivePhysicalVoiceCap();
}

bool AudioSystem::IsVirtualizationEnabled() const
{
    return m_Config.enableVoiceVirtualization || m_Config.maxPhysicalVoices > 0u;
}

std::uint32_t AudioSystem::EffectivePhysicalVoiceCap() const
{
    if (!IsVirtualizationEnabled())
        return m_Config.maxVoices;
    if (m_Config.maxPhysicalVoices > 0u)
        return m_Config.maxPhysicalVoices;
    return m_Config.maxVoices;
}

std::uint32_t AudioSystem::EffectiveTotalVoiceCap() const
{
    if (!IsVirtualizationEnabled())
        return m_Config.maxVoices;
    const std::uint64_t combined =
        static_cast<std::uint64_t>(EffectivePhysicalVoiceCap()) +
        static_cast<std::uint64_t>(m_Config.maxVirtualVoices);
    const std::uint32_t desired = static_cast<std::uint32_t>(
        std::min<std::uint64_t>(std::max<std::uint64_t>(m_Config.maxVoices, combined),
                                std::numeric_limits<std::uint32_t>::max()));
    if (m_Initialized && m_Impl && m_Impl->voices.capacity() > 0u)
        return std::min(desired, static_cast<std::uint32_t>(m_Impl->voices.capacity()));
    return desired;
}

void AudioSystem::RebalanceVoices()
{
    if (!m_Backend || !m_Impl)
        return;

    struct Candidate
    {
        std::uint32_t slot = 0u;
        bool pinned = false;
        bool isPaused = false;
        std::uint8_t priority = 0u;
        float audibility = 0.0f;
        std::uint64_t seq = 0u;
    };

    auto beats = [](const Candidate& a, const Candidate& b) -> bool {
        if (a.pinned != b.pinned)
            return a.pinned;
        if (a.isPaused != b.isPaused)
            return !a.isPaused;
        if (a.priority != b.priority)
            return a.priority > b.priority;
        if (a.audibility != b.audibility)
            return a.audibility > b.audibility;
        return a.seq > b.seq;
    };

    const std::uint32_t physicalCap = EffectivePhysicalVoiceCap();
    std::vector<Candidate> candidates;
    candidates.reserve(m_Impl->voices.size());
    std::uint32_t physicalCount = 0u;

    for (std::uint32_t slot = 0u; slot < m_Impl->voices.size(); ++slot)
    {
        Impl::VoiceSlot& v = m_Impl->voices[slot];
        if (!v.alive)
            continue;
        if (v.state == Impl::VoiceState::Pending && !m_Impl->IsClipReady(v.clip))
        {
            if (!v.clip.IsValid() || v.clip.Index() >= m_Impl->clips.size())
            {
                Stop(AudioEmitterHandle(slot, v.version));
                continue;
            }
            const auto& c = m_Impl->clips[v.clip.Index()];
            if (!c.alive || c.version != v.clip.Version() || c.state == Impl::ClipState::Failed)
                Stop(AudioEmitterHandle(slot, v.version));
            continue;
        }
        if (v.state == Impl::VoiceState::Playing)
            ++physicalCount;

        candidates.push_back(Candidate{
            slot,
            !v.opts.allowVirtualization,
            v.paused,
            v.opts.priority,
            m_Impl->ComputeVoiceAudibility(v),
            (v.startSeq > 0u) ? v.startSeq : (m_Impl->nextVoiceStartSeq + slot),
        });
    }

    std::sort(candidates.begin(), candidates.end(), beats);

    // Phase 1: demote excess physical virtualizable voices (weakest first).
    if (physicalCount > physicalCap)
    {
        for (auto it = candidates.rbegin(); it != candidates.rend() && physicalCount > physicalCap; ++it)
        {
            Impl::VoiceSlot& v = m_Impl->voices[it->slot];
            if (!v.alive || v.state != Impl::VoiceState::Playing || it->pinned)
                continue;
            m_Impl->DemoteVoiceToVirtual(v);
            --physicalCount;
        }
    }

    // Phase 2: promote or start highest-scoring waiting voices into free physical slots.
    for (const Candidate& cand : candidates)
    {
        if (physicalCount >= physicalCap)
            break;
        Impl::VoiceSlot& v = m_Impl->voices[cand.slot];
        if (!v.alive || v.state == Impl::VoiceState::Playing)
            continue;
        if (v.paused && !cand.pinned)
            continue;
        const std::uint64_t seekFrame =
            (v.state == Impl::VoiceState::Virtual)
                ? static_cast<std::uint64_t>(std::max(0.0, v.virtualCursorFrames))
                : 0u;
        bool shouldStop = false;
        if (m_Impl->StartOrPromoteVoice(*m_Backend, v, cand.slot, m_SpatializationMode, seekFrame, shouldStop))
            ++physicalCount;
        else if (shouldStop)
            Stop(AudioEmitterHandle(cand.slot, v.version));
    }

    // Phase 3: swap waiting higher-priority/more-audible voices over weaker physical voices.
    for (std::size_t iter = 0u; iter < candidates.size(); ++iter)
    {
        const Candidate* bestVirt = nullptr;
        const Candidate* worstPhys = nullptr;

        for (const Candidate& cand : candidates)
        {
            const Impl::VoiceSlot& v = m_Impl->voices[cand.slot];
            if (!v.alive)
                continue;
            if ((v.state == Impl::VoiceState::Virtual || v.state == Impl::VoiceState::Pending) &&
                (!v.paused || cand.pinned))
            {
                if (!bestVirt)
                    bestVirt = &cand;
            }
            else if (v.state == Impl::VoiceState::Playing && !cand.pinned)
            {
                worstPhys = &cand;
            }
        }

        if (!bestVirt || !worstPhys)
            break;

        const bool strictlyHigherPriority = bestVirt->priority > worstPhys->priority;
        const bool equalPriorityAudibilityWin =
            bestVirt->priority == worstPhys->priority &&
            bestVirt->audibility > worstPhys->audibility * 1.05f + 0.01f;
        const bool pinOverride = bestVirt->pinned && !worstPhys->pinned;
        const bool activeOverPaused = !bestVirt->isPaused && worstPhys->isPaused;

        if (!pinOverride && !activeOverPaused && !strictlyHigherPriority && !equalPriorityAudibilityWin)
            break;

        Impl::VoiceSlot& demoteSlot = m_Impl->voices[worstPhys->slot];
        Impl::VoiceSlot& promoteSlot = m_Impl->voices[bestVirt->slot];
        m_Impl->DemoteVoiceToVirtual(demoteSlot);

        const std::uint64_t seekFrame =
            (promoteSlot.state == Impl::VoiceState::Virtual)
                ? static_cast<std::uint64_t>(std::max(0.0, promoteSlot.virtualCursorFrames))
                : 0u;
        bool shouldStop = false;
        if (!m_Impl->StartOrPromoteVoice(*m_Backend, promoteSlot, bestVirt->slot,
                                         m_SpatializationMode, seekFrame, shouldStop))
        {
            if (shouldStop)
                Stop(AudioEmitterHandle(bestVirt->slot, promoteSlot.version));
            break;
        }
    }

    // Phase 4: park any remaining ready Pending voices in Virtual state so IsAlive/IsVirtual hold.
    for (const Candidate& cand : candidates)
    {
        Impl::VoiceSlot& v = m_Impl->voices[cand.slot];
        if (!v.alive || v.state != Impl::VoiceState::Pending)
            continue;
        if (!m_Impl->IsClipReady(v.clip))
            continue;

        const auto& c = m_Impl->clips[v.clip.Index()];
        v.state = Impl::VoiceState::Virtual;
        v.virtualCursorFrames = 0.0;
        v.clipSampleRate = c.sampleRate > 0u ? c.sampleRate : 48000u;
        v.clipFrameCount = c.frameCount;
        v.clipKnownLength = (c.state == Impl::ClipState::ReadyPcm && c.frameCount > 0u);
        if (v.startSeq == 0u)
            v.startSeq = m_Impl->nextVoiceStartSeq++;
    }
}

void AudioSystem::SetSpatializationMode(SpatializationMode mode)
{
    if (m_SpatializationMode == mode)
        return;
    m_SpatializationMode = mode;
    if (!m_Initialized || !m_Backend || !m_Impl)
        return;
    for (auto& v : m_Impl->voices)
    {
        if (v.alive && v.state == Impl::VoiceState::Playing && v.soundInit && Impl::IsSpatialized(v))
            m_Impl->ApplyVoiceSpatialization(*m_Backend, v, m_SpatializationMode, /*snapBinaural*/ true);
    }
}

void AudioSystem::SetBusDspSettings(AudioBusId bus, const BusDspSettings& settings)
{
    if (!m_Backend || !m_Initialized)
        return;
    m_Backend->SetBusDspSettings(bus, settings);
}

BusDspSettings AudioSystem::GetBusDspSettings(AudioBusId bus) const
{
    if (!m_Backend || !m_Initialized)
        return BusDspSettings{};
    return m_Backend->GetBusDspSettings(bus);
}

float AudioSystem::GetBusGainReductionDb(AudioBusId bus) const
{
    if (!m_Backend || !m_Initialized)
        return 0.0f;
    return m_Backend->GetBusGainReductionDb(bus);
}

MixerSnapshot AudioSystem::CaptureMixerSnapshot(std::string_view name) const
{
    MixerSnapshot snap{};
    snap.Name = String(name);
    for (AudioBusId bus = 0u; bus < kMixerBusCount; ++bus)
    {
        snap.Buses[bus] = GetBusDspSettings(bus);
        snap.Buses[bus].Volume = GetBusVolume(bus);
    }
    GetReverbParameters(snap.ReverbRoomSize, snap.ReverbDamping, snap.ReverbWetMix);
    return snap;
}

void AudioSystem::SaveMixerSnapshot(const MixerSnapshot& snapshot)
{
    if (m_Impl)
        m_Impl->snapshotManager.SaveSnapshot(snapshot);
}

bool AudioSystem::TransitionToMixerSnapshot(std::string_view name, float durationSeconds)
{
    if (!m_Impl)
        return false;
    const MixerSnapshot current = CaptureMixerSnapshot("current");
    if (!m_Impl->snapshotManager.TransitionTo(name, durationSeconds, current))
        return false;
    if (!(durationSeconds > 0.0f))
    {
        MixerSnapshot snapped{};
        if (m_Impl->snapshotManager.Advance(0.0f, snapped))
            ApplyMixerSnapshot(snapped);
    }
    return true;
}

void AudioSystem::ApplyMixerSnapshot(const MixerSnapshot& snapshot)
{
    if (!m_Backend || !m_Initialized)
        return;
    for (AudioBusId bus = 0u; bus < kMixerBusCount; ++bus)
    {
        SetBusVolume(bus, snapshot.Buses[bus].Volume);
        SetBusDspSettings(bus, snapshot.Buses[bus]);
    }
    SetReverbParameters(snapshot.ReverbRoomSize, snapshot.ReverbDamping, snapshot.ReverbWetMix);
}

MixerSnapshotManager& AudioSystem::GetSnapshotManager()
{
    return m_Impl->snapshotManager;
}

const MixerSnapshotManager& AudioSystem::GetSnapshotManager() const
{
    return m_Impl->snapshotManager;
}

ReverbZoneManager& AudioSystem::GetReverbZoneManager()
{
    return m_Impl->reverbZones;
}

const ReverbZoneManager& AudioSystem::GetReverbZoneManager() const
{
    return m_Impl->reverbZones;
}

void AudioSystem::UpdateReverbFromZones(const Mathematics::Vector3& listenerPosition,
                                        const ReverbZoneParameters& baseParameters)
{
    if (!m_Impl)
        return;
    m_Impl->baseReverb = baseParameters;
    m_Impl->hasBaseReverb = true;
    const ReverbZoneParameters blended = m_Impl->reverbZones.Evaluate(listenerPosition, baseParameters);
    SetReverbParameters(blended.ComputeEffectiveRoomSize(), blended.Damping, blended.WetMix);
}

} // namespace GameEngine::Audio

