// Procedural audio synthesis adapted from Falcon (MIT, Copyright (c) 2026 Tebarem,
// https://github.com/Tebarem/falcon).

#pragma once

#include "Audio/SurfaceAudioProfile.h"
#include "Types/Types.h"

#include <vector>

namespace GameEngine::Audio
{

inline constexpr uint32 kProceduralSynthSampleRate = 48000u;

struct AudioClipBuffer
{
    uint32 SampleRate = kProceduralSynthSampleRate;
    std::vector<float32> Samples; // Mono float32 PCM in [-1, 1]

    bool Empty() const { return Samples.empty(); }
    float32 DurationSeconds() const
    {
        return SampleRate > 0u
                   ? static_cast<float32>(Samples.size()) / static_cast<float32>(SampleRate)
                   : 0.0f;
    }

    // Overlaps the tail over the head with an equal-power raised-cosine crossfade
    // so looping playback produces zero boundary click.
    void MakeLoopable(uint32 crossfadeSamples = 2048u);
};

AudioClipBuffer SynthesizeWind();
AudioClipBuffer SynthesizeImpact(const SurfaceAudioProfile& surface, uint32 seed = 1u);
AudioClipBuffer SynthesizeScrape(const SurfaceAudioProfile& surface, uint32 seed = 1u);
AudioClipBuffer SynthesizeRoll(const SurfaceAudioProfile& surface, uint32 seed = 1u);
AudioClipBuffer SynthesizeSplash(float32 objectSizeMeters = 0.35f, uint32 seed = 1u);
AudioClipBuffer SynthesizeSlosh(uint32 seed = 1u);
AudioClipBuffer SynthesizeUnderwater(uint32 seed = 1u);

} // namespace GameEngine::Audio
