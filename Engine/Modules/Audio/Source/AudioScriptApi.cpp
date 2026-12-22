#include "Audio/AudioScriptApi.h"

#include "Audio/AudioHandles.h"
#include "Audio/AudioSystem.h"
#include "Audio/AudioTypes.h"

namespace GameEngine::Audio::Script
{
namespace
{

AudioVoice PackVoice(AudioEmitterHandle handle)
{
    if (!handle.IsValid())
        return {};
    const std::uint64_t packed =
        (static_cast<std::uint64_t>(handle.Version()) << 32u) | static_cast<std::uint64_t>(handle.Index());
    return AudioVoice{packed};
}

AudioEmitterHandle UnpackVoice(AudioVoice voice)
{
    const auto version = static_cast<std::uint32_t>(voice.id >> 32u);
    if (version == 0u)
        return {};
    const auto index = static_cast<std::uint32_t>(voice.id & 0xFFFFFFFFu);
    return AudioEmitterHandle(index, version);
}

PlayOptions ToPlayOptions(const AudioPlayOptions& options, bool spatialized)
{
    PlayOptions out;
    out.volume = options.volume;
    out.pitch = options.pitch;
    out.pan = options.pan;
    out.loop = options.loop;
    out.spatialized = spatialized;
    out.bus = options.bus;
    switch (options.attenuation)
    {
    case AudioAttenuation::None:
        out.falloff.model = AudioAttenuationModel::None;
        break;
    case AudioAttenuation::Inverse:
        out.falloff.model = AudioAttenuationModel::Inverse;
        break;
    case AudioAttenuation::Linear:
        out.falloff.model = AudioAttenuationModel::Linear;
        break;
    case AudioAttenuation::Exponential:
        out.falloff.model = AudioAttenuationModel::Exponential;
        break;
    }
    out.falloff.minDistance = options.minDistance;
    out.falloff.maxDistance = options.maxDistance;
    out.falloff.rolloff = options.rolloff;
    return out;
}

} // namespace

AudioVoice Play2D(AudioSystem& audio, GUID clipGuid, AudioPlayOptions options)
{
    return PackVoice(audio.Play2D(clipGuid, ToPlayOptions(options, false)));
}

AudioVoice Play3D(AudioSystem& audio, GUID clipGuid, Mathematics::WorldPosition position,
                  Mathematics::Vector3 velocity, AudioPlayOptions options, std::uint16_t worldId)
{
    return PackVoice(audio.Play3D(clipGuid, worldId, position, velocity, ToPlayOptions(options, true)));
}

void Stop(AudioSystem& audio, AudioVoice voice)
{
    audio.Stop(UnpackVoice(voice));
}

void StopAll(AudioSystem& audio)
{
    audio.StopAllVoices();
}

void Pause(AudioSystem& audio, AudioVoice voice)
{
    audio.Pause(UnpackVoice(voice));
}

void Resume(AudioSystem& audio, AudioVoice voice)
{
    audio.Resume(UnpackVoice(voice));
}

bool IsAlive(AudioSystem& audio, AudioVoice voice)
{
    return audio.IsAlive(UnpackVoice(voice));
}

bool IsPlaying(AudioSystem& audio, AudioVoice voice)
{
    return audio.IsPlaying(UnpackVoice(voice));
}

bool IsPaused(AudioSystem& audio, AudioVoice voice)
{
    return audio.IsPaused(UnpackVoice(voice));
}

void SetVoice3D(AudioSystem& audio, AudioVoice voice, Mathematics::WorldPosition position,
                Mathematics::Vector3 velocity, std::uint16_t worldId)
{
    audio.SetEmitter3D(UnpackVoice(voice), worldId, position, velocity);
}

void SetVoiceVolume(AudioSystem& audio, AudioVoice voice, float linearVolume)
{
    audio.SetVolume(UnpackVoice(voice), linearVolume);
}

float GetVoiceVolume(AudioSystem& audio, AudioVoice voice)
{
    return audio.GetVolume(UnpackVoice(voice));
}

void SetVoicePitch(AudioSystem& audio, AudioVoice voice, float pitch)
{
    audio.SetPitch(UnpackVoice(voice), pitch);
}

float GetVoicePitch(AudioSystem& audio, AudioVoice voice)
{
    return audio.GetPitch(UnpackVoice(voice));
}

void SetVoicePan(AudioSystem& audio, AudioVoice voice, float pan)
{
    audio.SetPan(UnpackVoice(voice), pan);
}

float GetVoicePan(AudioSystem& audio, AudioVoice voice)
{
    return audio.GetPan(UnpackVoice(voice));
}

void SetVoiceLowPassCutoffHz(AudioSystem& audio, AudioVoice voice, float cutoffHz)
{
    audio.SetLowPassCutoffHz(UnpackVoice(voice), cutoffHz);
}

float GetVoiceLowPassCutoffHz(AudioSystem& audio, AudioVoice voice)
{
    return audio.GetLowPassCutoffHz(UnpackVoice(voice));
}

void SetBusVolume(AudioSystem& audio, std::uint16_t bus, float linearVolume)
{
    audio.SetBusVolume(bus, linearVolume);
}

float GetBusVolume(AudioSystem& audio, std::uint16_t bus)
{
    return audio.GetBusVolume(bus);
}

float GetBusMeterLevel(AudioSystem& audio, std::uint16_t bus)
{
    return audio.GetBusMeterLevel(bus);
}

void SetMasterMuted(AudioSystem& audio, bool muted)
{
    audio.SetMasterMuted(muted);
}

bool IsMasterMuted(AudioSystem& audio)
{
    return audio.IsMasterMuted();
}

void SetReverb(AudioSystem& audio, ReverbParameters parameters)
{
    audio.SetReverbParameters(parameters.roomSize, parameters.damping, parameters.wetMix);
}

ReverbParameters GetReverb(AudioSystem& audio)
{
    ReverbParameters params;
    audio.GetReverbParameters(params.roomSize, params.damping, params.wetMix);
    return params;
}

std::uint32_t GetAliveVoiceCount(AudioSystem& audio)
{
    return static_cast<std::uint32_t>(audio.GetAliveVoiceCount());
}

float GetOutputLatencyMs(AudioSystem& audio)
{
    return audio.GetOutputLatencyMs();
}

} // namespace GameEngine::Audio::Script
