#include "Audio/ProceduralAudioCache.h"

#include "Audio/AudioSystem.h"
#include "Audio/ProceduralAudioSynth.h"
#include "Types/Fnv1a.h"

#include <algorithm>
#include <cmath>

namespace GameEngine::Audio
{

namespace
{

uint32 QuantizeFloat(float32 v, float32 minVal, float32 maxVal, float32 scale)
{
    const float32 clamped = std::clamp(v, minVal, maxVal);
    return static_cast<uint32>(std::llround(clamped * scale));
}

uint64 MakeSurfaceKey(PhysicsAudioKind kind, const SurfaceAudioProfile& surface)
{
    uint64 h = Hashing::kFnv1a64OffsetBasis;
    h = Hashing::Fnv1a64Value(h, static_cast<uint8>(kind));
    h = Hashing::Fnv1a64Value(h, QuantizeFloat(surface.Hardness, 0.0f, 1.0f, 32.0f));
    h = Hashing::Fnv1a64Value(h, QuantizeFloat(surface.Roughness, 0.0f, 1.0f, 32.0f));
    h = Hashing::Fnv1a64Value(h, QuantizeFloat(surface.ResonanceHz, 40.0f, 4000.0f, 0.25f));
    h = Hashing::Fnv1a64Value(h, QuantizeFloat(surface.DecaySeconds, 0.02f, 2.0f, 20.0f));
    h = Hashing::Fnv1a64(std::string_view(surface.SurfaceTag), h);
    return h;
}

uint64 MakeLiquidKey(LiquidSoundKind kind, float32 objectSizeMeters)
{
    uint64 h = Hashing::kFnv1a64OffsetBasis;
    h = Hashing::Fnv1a64Value(h, static_cast<uint8>(0xF0u + static_cast<uint8>(kind)));
    h = Hashing::Fnv1a64Value(h, QuantizeFloat(objectSizeMeters, 0.05f, 4.0f, 10.0f));
    return h;
}

} // namespace

AudioClipHandle ProceduralAudioCache::GetOrSynthesize(AudioSystem& audio, PhysicsAudioKind kind,
                                                      const SurfaceAudioProfile& surface)
{
    const uint64 key = MakeSurfaceKey(kind, surface);
    if (const AudioClipHandle* existing = m_Clips.Find(key))
    {
        if (existing->IsValid())
            return *existing;
    }

    const uint32 seed = static_cast<uint32>(key ^ (key >> 32)) | 1u;
    AudioClipBuffer buffer;
    switch (kind)
    {
    case PhysicsAudioKind::Impact:
        buffer = SynthesizeImpact(surface, seed);
        break;
    case PhysicsAudioKind::Scrape:
        buffer = SynthesizeScrape(surface, seed);
        break;
    case PhysicsAudioKind::Roll:
        buffer = SynthesizeRoll(surface, seed);
        break;
    }

    if (buffer.Empty())
        return AudioClipHandle{};

    const AudioClipHandle handle = audio.CreatePcmClip(buffer.Samples, buffer.SampleRate, 1u);
    if (handle.IsValid())
        m_Clips.InsertOrAssign(key, handle);
    return handle;
}

AudioClipHandle ProceduralAudioCache::GetOrSynthesizeLiquid(AudioSystem& audio, LiquidSoundKind kind,
                                                            float32 objectSizeMeters)
{
    const uint64 key = MakeLiquidKey(kind, objectSizeMeters);
    if (const AudioClipHandle* existing = m_Clips.Find(key))
    {
        if (existing->IsValid())
            return *existing;
    }

    const uint32 seed = static_cast<uint32>(key ^ (key >> 32)) | 1u;
    AudioClipBuffer buffer;
    switch (kind)
    {
    case LiquidSoundKind::Splash:
        buffer = SynthesizeSplash(objectSizeMeters, seed);
        break;
    case LiquidSoundKind::Slosh:
        buffer = SynthesizeSlosh(seed);
        break;
    case LiquidSoundKind::Underwater:
        buffer = SynthesizeUnderwater(seed);
        break;
    }

    if (buffer.Empty())
        return AudioClipHandle{};

    const AudioClipHandle handle = audio.CreatePcmClip(buffer.Samples, buffer.SampleRate, 1u);
    if (handle.IsValid())
        m_Clips.InsertOrAssign(key, handle);
    return handle;
}

void ProceduralAudioCache::Clear(AudioSystem* audio)
{
    if (audio && audio->IsInitialized())
    {
        for (const auto& [key, handle] : m_Clips)
        {
            (void)key;
            if (handle.IsValid())
                audio->ReleaseClip(handle);
        }
    }
    m_Clips.Clear();
}

} // namespace GameEngine::Audio
