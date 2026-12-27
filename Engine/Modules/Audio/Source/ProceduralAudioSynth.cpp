// Procedural audio synthesis adapted from Falcon (MIT, Copyright (c) 2026 Tebarem,
// https://github.com/Tebarem/falcon).

#include "Audio/ProceduralAudioSynth.h"

#include "Mathematics/Interpolation.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace GameEngine::Audio
{
namespace
{

constexpr float32 kTwoPi = 2.0f * std::numbers::pi_v<float32>;

struct XorShift32
{
    uint32 State = 1u;

    explicit XorShift32(uint32 seed) : State(seed != 0u ? seed : 0xA3C59AC3u) {}

    uint32 NextU32()
    {
        uint32 x = State;
        x ^= x << 13u;
        x ^= x >> 17u;
        x ^= x << 5u;
        State = x;
        return x;
    }

    float32 NextFloat01()
    {
        return static_cast<float32>(NextU32() >> 8u) / static_cast<float32>(1u << 24u);
    }

    float32 NextSigned() { return NextFloat01() * 2.0f - 1.0f; }
};

float32 OnePoleLowPassCoeff(float32 cutoffHz, uint32 sampleRate)
{
    const float32 clamped = std::clamp(cutoffHz, 20.0f, static_cast<float32>(sampleRate) * 0.45f);
    const float32 dt = 1.0f / static_cast<float32>(sampleRate);
    const float32 rc = 1.0f / (kTwoPi * clamped);
    return dt / (rc + dt);
}

float32 OnePoleHighPassCoeff(float32 cutoffHz, uint32 sampleRate)
{
    const float32 clamped = std::clamp(cutoffHz, 20.0f, static_cast<float32>(sampleRate) * 0.45f);
    const float32 dt = 1.0f / static_cast<float32>(sampleRate);
    const float32 rc = 1.0f / (kTwoPi * clamped);
    return rc / (rc + dt);
}

void NormalizePeak(std::vector<float32>& samples, float32 targetPeak)
{
    float32 maxAbs = 0.0f;
    for (float32 s : samples)
        maxAbs = std::max(maxAbs, std::fabs(s));
    if (maxAbs > 1.0e-6f)
    {
        const float32 scale = targetPeak / maxAbs;
        for (float32& s : samples)
            s = std::clamp(s * scale, -1.0f, 1.0f);
    }
}

void ApplyAttackRamp(std::vector<float32>& samples, uint32 rampSamples)
{
    const uint32 count = std::min<uint32>(rampSamples, static_cast<uint32>(samples.size()));
    for (uint32 i = 0; i < count; ++i)
        samples[i] *= static_cast<float32>(i) / static_cast<float32>(std::max(1u, count));
}

} // namespace

void AudioClipBuffer::MakeLoopable(uint32 crossfadeSamples)
{
    if (Samples.size() < 64u || crossfadeSamples < 8u)
        return;
    const uint32 fade = std::min<uint32>(crossfadeSamples, static_cast<uint32>(Samples.size() / 4u));
    const size_t bodyLen = Samples.size() - fade;
    for (uint32 i = 0; i < fade; ++i)
    {
        const float32 t = static_cast<float32>(i) / static_cast<float32>(fade);
        const float32 fadeIn = std::sin(t * std::numbers::pi_v<float32> * 0.5f);
        const float32 fadeOut = std::cos(t * std::numbers::pi_v<float32> * 0.5f);
        Samples[i] = Samples[i] * fadeIn + Samples[bodyLen + i] * fadeOut;
    }
    Samples.resize(bodyLen);
}

AudioClipBuffer SynthesizeWind()
{
    AudioClipBuffer clip;
    clip.SampleRate = 24000u;
    clip.Samples.resize(clip.SampleRate * 6u);
    XorShift32 rng(719u);
    const float rumble = OnePoleLowPassCoeff(180.0f, clip.SampleRate);
    const float air = OnePoleLowPassCoeff(1450.0f, clip.SampleRate);
    const float cutoff = OnePoleLowPassCoeff(42.0f, clip.SampleRate);
    float low = 0.0f, high = 0.0f, sub = 0.0f;
    for (float& sample : clip.Samples)
    {
        const float noise = rng.NextSigned();
        low += rumble * (noise - low);
        high += air * (noise - high);
        sub += cutoff * (low - sub);
        sample = std::clamp(1.7f * (low - sub) + 0.16f * (high - low), -1.0f, 1.0f);
    }
    clip.MakeLoopable();
    return clip;
}

AudioClipBuffer SynthesizeImpact(const SurfaceAudioProfile& surface, uint32 seed)
{
    AudioClipBuffer clip;
    clip.SampleRate = kProceduralSynthSampleRate;
    const float32 hardness = Math::Clamp01(surface.Hardness);
    const float32 duration = std::clamp(surface.DecaySeconds * (0.6f + 0.8f * hardness), 0.12f, 1.2f);
    const uint32 totalSamples = static_cast<uint32>(duration * static_cast<float32>(clip.SampleRate));
    clip.Samples.assign(totalSamples, 0.0f);

    XorShift32 rng(seed);
    const float32 baseHz = std::clamp(surface.ResonanceHz * surface.Pitch, 60.0f, 2400.0f);
    const float32* ratios = nullptr;
    static constexpr float32 kSoftRatios[5] = {1.0f, 2.57f, 4.86f, 7.9f, 11.3f};
    static constexpr float32 kHardRatios[5] = {1.0f, 2.76f, 5.40f, 8.93f, 13.3f};
    ratios = hardness > 0.8f ? kHardRatios : kSoftRatios;
    const uint32 modeCount = 2u + static_cast<uint32>(hardness * 3.0f);

    const float32 lpAlpha = OnePoleLowPassCoeff(900.0f + hardness * 6500.0f, clip.SampleRate);
    float32 lpState = 0.0f;
    const float32 thudHz = 70.0f + (1.0f - hardness) * 80.0f;

    for (uint32 i = 0; i < totalSamples; ++i)
    {
        const float32 t = static_cast<float32>(i) / static_cast<float32>(clip.SampleRate);
        float32 modal = 0.0f;
        for (uint32 m = 0; m < modeCount; ++m)
        {
            const float32 freq = baseHz * ratios[m];
            if (freq > static_cast<float32>(clip.SampleRate) * 0.45f)
                continue;
            const float32 amp = 1.0f / (1.0f + static_cast<float32>(m) * (1.4f - 0.6f * hardness));
            const float32 decay = (6.0f + static_cast<float32>(m) * 4.5f) * (1.5f - 0.8f * hardness);
            modal += amp * std::exp(-t * decay) * std::sin(kTwoPi * freq * t);
        }

        const float32 noise = rng.NextSigned();
        lpState += lpAlpha * (noise - lpState);
        const float32 transient = lpState * std::exp(-t * (45.0f - 20.0f * hardness)) * 0.65f;
        const float32 thud =
            (1.0f - hardness * 0.7f) * 0.5f * std::exp(-t * 28.0f) * std::sin(kTwoPi * thudHz * t);

        clip.Samples[i] = modal * (0.35f + 0.55f * hardness) + transient + thud;
    }

    ApplyAttackRamp(clip.Samples, clip.SampleRate / 1000u); // 1 ms attack ramp
    NormalizePeak(clip.Samples, 0.9f);
    return clip;
}

AudioClipBuffer SynthesizeScrape(const SurfaceAudioProfile& surface, uint32 seed)
{
    AudioClipBuffer clip;
    clip.SampleRate = kProceduralSynthSampleRate;
    const uint32 fadeSamples = 2048u;
    const uint32 totalSamples = clip.SampleRate * 2u + fadeSamples;
    clip.Samples.assign(totalSamples, 0.0f);

    XorShift32 rng(seed);
    const float32 roughness = Math::Clamp01(surface.Roughness);
    const float32 hardness = Math::Clamp01(surface.Hardness);
    const float32 hpCoeff = OnePoleHighPassCoeff(250.0f + hardness * 900.0f, clip.SampleRate);
    const float32 lpCoeff = OnePoleLowPassCoeff(1600.0f + roughness * 4200.0f, clip.SampleRate);
    const float32 grainRateHz = 40.0f + roughness * 500.0f;
    const float32 grainProb = grainRateHz / static_cast<float32>(clip.SampleRate);

    float32 prevIn = 0.0f;
    float32 hpState = 0.0f;
    float32 lpState = 0.0f;
    float32 grainEnv = 0.0f;

    for (uint32 i = 0; i < totalSamples; ++i)
    {
        const float32 white = rng.NextSigned();
        hpState = hpCoeff * (hpState + white - prevIn);
        prevIn = white;
        lpState += lpCoeff * (hpState - lpState);

        if (rng.NextFloat01() < grainProb)
            grainEnv = 0.6f + 0.4f * rng.NextFloat01();
        grainEnv *= 0.992f;

        clip.Samples[i] = lpState * (0.45f + 0.85f * grainEnv);
    }

    NormalizePeak(clip.Samples, 0.75f);
    clip.MakeLoopable(fadeSamples);
    return clip;
}

AudioClipBuffer SynthesizeRoll(const SurfaceAudioProfile& surface, uint32 seed)
{
    AudioClipBuffer clip;
    clip.SampleRate = kProceduralSynthSampleRate;
    const uint32 fadeSamples = 2048u;
    const uint32 totalSamples = clip.SampleRate * 2u + fadeSamples;
    clip.Samples.assign(totalSamples, 0.0f);

    XorShift32 rng(seed);
    const float32 roughness = Math::Clamp01(surface.Roughness);
    const float32 lpCoeff1 = OnePoleLowPassCoeff(60.0f + roughness * 120.0f, clip.SampleRate);
    const float32 lpCoeff2 = OnePoleLowPassCoeff(120.0f + roughness * 140.0f, clip.SampleRate);
    const float32 texHp = OnePoleHighPassCoeff(650.0f, clip.SampleRate);
    const float32 texLp = OnePoleLowPassCoeff(2800.0f, clip.SampleRate);
    const float32 bumpProb = (8.0f + roughness * 60.0f) / static_cast<float32>(clip.SampleRate);

    float32 lp1 = 0.0f;
    float32 lp2 = 0.0f;
    float32 prevTex = 0.0f;
    float32 hpTex = 0.0f;
    float32 lpTex = 0.0f;
    float32 bump = 0.0f;

    for (uint32 i = 0; i < totalSamples; ++i)
    {
        const float32 n = rng.NextSigned();
        lp1 += lpCoeff1 * (n - lp1);
        lp2 += lpCoeff2 * (lp1 - lp2);

        if (rng.NextFloat01() < bumpProb)
            bump = 0.8f + 0.4f * rng.NextFloat01();
        bump *= 0.9975f;

        hpTex = texHp * (hpTex + n - prevTex);
        prevTex = n;
        lpTex += texLp * (hpTex - lpTex);

        clip.Samples[i] = lp2 * (1.2f + 1.4f * bump) + lpTex * (0.12f + 0.28f * roughness);
    }

    NormalizePeak(clip.Samples, 0.78f);
    clip.MakeLoopable(fadeSamples);
    return clip;
}

AudioClipBuffer SynthesizeSplash(float32 objectSizeMeters, uint32 seed)
{
    AudioClipBuffer clip;
    clip.SampleRate = kProceduralSynthSampleRate;
    const float32 size = std::clamp(objectSizeMeters, 0.04f, 1.3f);
    const float32 normSize = (size - 0.04f) / (1.3f - 0.04f);
    const float32 duration = 0.3f + normSize * 1.4f;
    const uint32 totalSamples = static_cast<uint32>(duration * static_cast<float32>(clip.SampleRate));
    clip.Samples.assign(totalSamples, 0.0f);

    XorShift32 rng(seed);
    const float32 slapLpCoeff = OnePoleLowPassCoeff(3500.0f - normSize * 1800.0f, clip.SampleRate);
    float32 slapLp = 0.0f;

    struct Bubble
    {
        uint32 StartSample = 0;
        uint32 DurationSamples = 0;
        float32 FreqHz = 500.0f;
        float32 Amp = 0.2f;
    };
    const uint32 bubbleCount = 12u + static_cast<uint32>(normSize * 24.0f);
    std::vector<Bubble> bubbles;
    bubbles.reserve(bubbleCount);
    for (uint32 b = 0; b < bubbleCount; ++b)
    {
        const float32 radiusMm = 1.8f + rng.NextFloat01() * (4.0f + normSize * 10.0f);
        const float32 f0 = std::clamp(3260.0f / radiusMm, 180.0f, 2400.0f);
        Bubble bub;
        bub.StartSample = static_cast<uint32>(
            (0.03f + rng.NextFloat01() * (duration * 0.75f)) * static_cast<float32>(clip.SampleRate));
        bub.DurationSamples = static_cast<uint32>((0.025f + rng.NextFloat01() * 0.06f) *
                                                  static_cast<float32>(clip.SampleRate));
        bub.FreqHz = f0;
        bub.Amp = 0.12f + 0.18f * rng.NextFloat01();
        bubbles.push_back(bub);
    }

    const float32 thumpHz = 55.0f + (1.0f - normSize) * 30.0f;
    for (uint32 i = 0; i < totalSamples; ++i)
    {
        const float32 t = static_cast<float32>(i) / static_cast<float32>(clip.SampleRate);
        const float32 noise = rng.NextSigned();
        slapLp += slapLpCoeff * (noise - slapLp);

        const float32 slap = slapLp * std::exp(-t * (16.0f - 9.0f * normSize)) * 0.9f;
        const float32 churn = slapLp * std::exp(-t * (4.0f - 1.5f * normSize)) * 0.35f;
        const float32 thump = normSize > 0.35f
                                  ? normSize * 0.55f * std::exp(-t * 14.0f) *
                                        std::sin(kTwoPi * thumpHz * t)
                                  : 0.0f;
        clip.Samples[i] = slap + churn + thump;
    }

    for (const Bubble& bub : bubbles)
    {
        const uint32 end = std::min<uint32>(totalSamples, bub.StartSample + bub.DurationSamples);
        for (uint32 i = bub.StartSample; i < end; ++i)
        {
            const float32 lt =
                static_cast<float32>(i - bub.StartSample) / static_cast<float32>(clip.SampleRate);
            const float32 freq = bub.FreqHz * (1.0f + 0.35f * (lt / 0.06f)); // rising Minnaert chirp
            const float32 env = std::exp(-lt * 45.0f);
            clip.Samples[i] += bub.Amp * env * std::sin(kTwoPi * freq * lt);
        }
    }

    ApplyAttackRamp(clip.Samples, clip.SampleRate / 1000u);
    NormalizePeak(clip.Samples, 0.9f);
    return clip;
}

AudioClipBuffer SynthesizeSlosh(uint32 seed)
{
    AudioClipBuffer clip;
    clip.SampleRate = kProceduralSynthSampleRate;
    const uint32 fadeSamples = 2048u;
    const uint32 totalSamples = clip.SampleRate * 3u + fadeSamples;
    clip.Samples.assign(totalSamples, 0.0f);

    XorShift32 rng(seed);
    const float32 hpCoeff = OnePoleHighPassCoeff(180.0f, clip.SampleRate);
    const float32 lpCoeff = OnePoleLowPassCoeff(1400.0f, clip.SampleRate);
    float32 prev = 0.0f;
    float32 hp = 0.0f;
    float32 lp = 0.0f;

    for (uint32 i = 0; i < totalSamples; ++i)
    {
        const float32 t = static_cast<float32>(i) / static_cast<float32>(clip.SampleRate);
        const float32 n = rng.NextSigned();
        hp = hpCoeff * (hp + n - prev);
        prev = n;
        lp += lpCoeff * (hp - lp);
        const float32 swell = 0.55f + 0.45f * std::sin(kTwoPi * 0.66f * t);
        clip.Samples[i] = lp * swell;
    }

    for (uint32 b = 0; b < 18u; ++b)
    {
        const uint32 start = static_cast<uint32>(rng.NextFloat01() * static_cast<float32>(totalSamples - 4096u));
        const float32 f0 = 260.0f + rng.NextFloat01() * 520.0f;
        const uint32 len = 2400u;
        for (uint32 k = 0; k < len; ++k)
        {
            const float32 lt = static_cast<float32>(k) / static_cast<float32>(clip.SampleRate);
            clip.Samples[start + k] +=
                0.15f * std::exp(-lt * 40.0f) * std::sin(kTwoPi * f0 * (1.0f + 5.0f * lt) * lt);
        }
    }

    NormalizePeak(clip.Samples, 0.72f);
    clip.MakeLoopable(fadeSamples);
    return clip;
}

AudioClipBuffer SynthesizeUnderwater(uint32 seed)
{
    AudioClipBuffer clip;
    clip.SampleRate = kProceduralSynthSampleRate;
    const uint32 fadeSamples = 4096u;
    const uint32 totalSamples = clip.SampleRate * 6u + fadeSamples;
    clip.Samples.assign(totalSamples, 0.0f);

    XorShift32 rng(seed);
    const float32 lp1Coeff = OnePoleLowPassCoeff(180.0f, clip.SampleRate);
    const float32 lp2Coeff = OnePoleLowPassCoeff(160.0f, clip.SampleRate);
    float32 lp1 = 0.0f;
    float32 lp2 = 0.0f;

    for (uint32 i = 0; i < totalSamples; ++i)
    {
        const float32 t = static_cast<float32>(i) / static_cast<float32>(clip.SampleRate);
        const float32 n = rng.NextSigned();
        lp1 += lp1Coeff * (n - lp1);
        lp2 += lp2Coeff * (lp1 - lp2);
        const float32 swell = 0.7f + 0.3f * std::sin(kTwoPi * 0.25f * t);
        clip.Samples[i] = lp2 * swell;
    }

    for (uint32 b = 0; b < 6u; ++b)
    {
        const uint32 start = static_cast<uint32>(rng.NextFloat01() * static_cast<float32>(totalSamples - 8192u));
        const float32 f0 = 95.0f + rng.NextFloat01() * 110.0f;
        const uint32 len = 4800u;
        for (uint32 k = 0; k < len; ++k)
        {
            const float32 lt = static_cast<float32>(k) / static_cast<float32>(clip.SampleRate);
            clip.Samples[start + k] +=
                0.2f * std::exp(-lt * 22.0f) * std::sin(kTwoPi * f0 * (1.0f + 2.5f * lt) * lt);
        }
    }

    NormalizePeak(clip.Samples, 0.65f);
    clip.MakeLoopable(fadeSamples);
    return clip;
}

} // namespace GameEngine::Audio
