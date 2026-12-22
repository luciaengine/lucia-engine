#pragma once

// The Audio script API: runtime 2D and 3D playback, live voice control, bus mixer volumes,
// master mute, metering, and master stereo reverb. Every marked declaration is generated into
// the C# class Audio; a native script calls the same functions.

#include "AssetCore/GUID.h"
#include "Mathematics/Vector3.h"
#include "Mathematics/WorldPosition.h"

#include <cstdint>

namespace GameEngine::Audio
{
class AudioSystem;
} // namespace GameEngine::Audio

namespace GameEngine::Audio::Script
{

/// Distance attenuation curve for a spatialized voice; 2D voices ignore it.
// @ge-script
enum class AudioAttenuation : std::uint8_t
{
    /// No distance attenuation.
    None = 0,
    /// Inverse 1/d falloff from minDistance to maxDistance.
    Inverse = 1,
    /// Linear ramp from full gain at minDistance to silent at maxDistance (at rolloff 1).
    Linear = 2,
    /// Exponential (d / minDistance)^-rolloff falloff.
    Exponential = 3,
};

/// Handle to a playing or pending audio voice. A value of 0 names no voice.
// @ge-script
struct AudioVoice
{
    /// Packed slot index and generation counter; 0 means none.
    std::uint64_t id = 0;
};

/// Options used when starting a 2D or 3D voice.
// @ge-script
struct AudioPlayOptions
{
    /// Linear gain; negative values clamp to 0.
    float volume = 1.0f;
    /// Playback rate multiplier (1 is normal speed).
    float pitch = 1.0f;
    /// Stereo pan from -1 (left) to 1 (right); applies to 2D voices only.
    float pan = 0.0f;
    /// Loops the clip until Stop is called when true.
    bool loop = false;
    /// Mixer bus index (0 is the Master bus).
    std::uint16_t bus = 0;
    /// Distance attenuation curve for 3D voices.
    AudioAttenuation attenuation = AudioAttenuation::Inverse;
    /// Distance in meters inside which a 3D voice plays at full volume.
    float minDistance = 1.0f;
    /// Distance in meters past which attenuation holds constant.
    float maxDistance = 10000.0f;
    /// Attenuation rolloff factor (0 or higher).
    float rolloff = 1.0f;
};

/// Live master stereo reverb parameters.
// @ge-script
struct ReverbParameters
{
    /// Room size from 0 to 1.
    float roomSize = 0.5f;
    /// High-frequency damping from 0 to 1.
    float damping = 0.5f;
    /// Wet mix from 0 to 1 (values at or below 1e-4 bypass reverb).
    float wetMix = 0.0f;
};

/// Starts playing a non-spatialized (2D) audio clip asset and returns its voice handle.
// @ge-script @ge-context
AudioVoice Play2D(AudioSystem& audio, GUID clipGuid, AudioPlayOptions options = {});

/// Starts playing a spatialized (3D) audio clip asset at position (meters) and velocity (meters per second).
// @ge-script @ge-context
AudioVoice Play3D(AudioSystem& audio, GUID clipGuid, Mathematics::WorldPosition position,
                  Mathematics::Vector3 velocity, AudioPlayOptions options = {}, std::uint16_t worldId = 0);

/// Stops a voice immediately. An invalid or finished voice handle is ignored.
// @ge-script @ge-context
void Stop(AudioSystem& audio, AudioVoice voice);

/// Stops all currently alive voices.
// @ge-script @ge-context
void StopAll(AudioSystem& audio);

/// Pauses a voice while preserving its playback position.
// @ge-script @ge-context
void Pause(AudioSystem& audio, AudioVoice voice);

/// Resumes a paused voice from its paused position.
// @ge-script @ge-context
void Resume(AudioSystem& audio, AudioVoice voice);

/// True while the voice slot is still alive (pending, playing, or paused).
// @ge-script @ge-context
bool IsAlive(AudioSystem& audio, AudioVoice voice);

/// True while the voice is actively playing (false while pending or paused).
// @ge-script @ge-context
bool IsPlaying(AudioSystem& audio, AudioVoice voice);

/// True while the voice is paused.
// @ge-script @ge-context
bool IsPaused(AudioSystem& audio, AudioVoice voice);

/// Updates the world-space position (meters) and velocity (meters per second) of a 3D voice.
// @ge-script @ge-context
void SetVoice3D(AudioSystem& audio, AudioVoice voice, Mathematics::WorldPosition position,
                Mathematics::Vector3 velocity, std::uint16_t worldId = 0);

/// Sets a live voice's linear gain (negative values clamp to 0).
// @ge-script @ge-context
void SetVoiceVolume(AudioSystem& audio, AudioVoice voice, float linearVolume);

/// Returns a live voice's linear gain, or 0 for an invalid or finished voice.
// @ge-script @ge-context
float GetVoiceVolume(AudioSystem& audio, AudioVoice voice);

/// Sets a live voice's playback rate multiplier (1 is normal speed; non-positive values are ignored).
// @ge-script @ge-context
void SetVoicePitch(AudioSystem& audio, AudioVoice voice, float pitch);

/// Returns a live voice's playback rate multiplier, or 0 for an invalid or finished voice.
// @ge-script @ge-context
float GetVoicePitch(AudioSystem& audio, AudioVoice voice);

/// Sets a live 2D voice's stereo pan from -1 (left) to 1 (right). Ignored for 3D voices.
// @ge-script @ge-context
void SetVoicePan(AudioSystem& audio, AudioVoice voice, float pan);

/// Returns a live voice's stereo pan, or 0 for an invalid or finished voice.
// @ge-script @ge-context
float GetVoicePan(AudioSystem& audio, AudioVoice voice);

/// Sets a live voice's acoustic occlusion low-pass cutoff in Hz (clamped to 150..20000).
// @ge-script @ge-context
void SetVoiceLowPassCutoffHz(AudioSystem& audio, AudioVoice voice, float cutoffHz);

/// Returns a live voice's low-pass cutoff in Hz (20000 Hz by default or for an invalid voice).
// @ge-script @ge-context
float GetVoiceLowPassCutoffHz(AudioSystem& audio, AudioVoice voice);

/// Sets the linear volume (0..1, clamped) of an audio mixer bus.
// @ge-script @ge-context
void SetBusVolume(AudioSystem& audio, std::uint16_t bus, float linearVolume);

/// Returns the linear volume (0..1) of an audio mixer bus.
// @ge-script @ge-context
float GetBusVolume(AudioSystem& audio, std::uint16_t bus);

/// Returns the current peak/meter level (0..1) of an audio mixer bus for VU meters.
// @ge-script @ge-context
float GetBusMeterLevel(AudioSystem& audio, std::uint16_t bus);

/// Mutes or unmutes speaker output without stopping voices or changing bus volumes.
// @ge-script @ge-context
void SetMasterMuted(AudioSystem& audio, bool muted);

/// True while master output is muted.
// @ge-script @ge-context
bool IsMasterMuted(AudioSystem& audio);

/// Sets live master stereo reverb parameters.
// @ge-script @ge-context
void SetReverb(AudioSystem& audio, ReverbParameters parameters);

/// Returns the current master stereo reverb parameters.
// @ge-script @ge-context
ReverbParameters GetReverb(AudioSystem& audio);

/// Returns the number of currently alive voices (pending, playing, or paused).
// @ge-script @ge-context
std::uint32_t GetAliveVoiceCount(AudioSystem& audio);

/// Returns approximate hardware output buffer latency in milliseconds (0 if unavailable).
// @ge-script @ge-context
float GetOutputLatencyMs(AudioSystem& audio);

} // namespace GameEngine::Audio::Script
