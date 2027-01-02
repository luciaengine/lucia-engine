// Adapted from Aureliengmz/Glowing-plankton, MIT, Copyright (c) 2027 Lumaris. See ../Licenses/LICENSE.txt.
#include "GlowingPlanktonAudio.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace GameEngine::GlowingPlankton
{
namespace
{

constexpr double kTwoPi = 2.0 * std::numbers::pi_v<double>;

struct Rng
{
    std::uint32_t state = 1u;
    explicit Rng(std::uint32_t seed) : state(seed ? seed : 1u) {}
    double Next() noexcept
    {
        state += 0x6d2b79f5u;
        std::uint32_t t = state;
        t = (t ^ (t >> 15u)) * (1u | t);
        t = (t + ((t ^ (t >> 7u)) * (61u | t))) ^ t;
        return static_cast<double>(t ^ (t >> 14u)) / 4294967296.0;
    }
};

struct OnePoleLowpass
{
    double y = 0.0;
    double Process(double x, double cutoffHz, double sampleRate) noexcept
    {
        const double alpha = 1.0 - std::exp(-kTwoPi * cutoffHz / sampleRate);
        y += alpha * (x - y);
        return y;
    }
};

} // namespace

Audio::AudioClipBuffer SynthesizePlanktonAmbience(std::uint32_t seed)
{
    Audio::AudioClipBuffer clip{};
    clip.SampleRate = Audio::kProceduralSynthSampleRate;
    const double sr = static_cast<double>(clip.SampleRate);
    const std::size_t n = static_cast<std::size_t>(sr * 6.0);
    clip.Samples.resize(n, 0.0f);

    Rng rng(seed);
    OnePoleLowpass lpLow;
    OnePoleLowpass lpHi;
    double b = 0.0;
    for (std::size_t i = 0u; i < n; ++i)
    {
        const double t = static_cast<double>(i) / sr;
        const double white = rng.Next() * 2.0 - 1.0;
        b = (b + 0.025 * white) / 1.02;
        const double brown = b * 3.2;

        const double mod1 = 0.20 + 0.09 * std::sin(kTwoPi * 0.093 * t) + 0.05 * std::sin(kTwoPi * 0.061 * t);
        const double mod2 = 0.05 + 0.035 * std::sin(kTwoPi * 0.117 * t);
        const double s1 = lpLow.Process(brown, 420.0, sr) * mod1;
        const double s2 = (brown - lpHi.Process(brown, 1500.0, sr)) * mod2;
        clip.Samples[i] = static_cast<float>(std::clamp(s1 + s2, -1.0, 1.0));
    }

    clip.MakeLoopable(4000u);
    return clip;
}

Audio::AudioClipBuffer SynthesizePlanktonPlop(float strength, std::uint32_t seed)
{
    Audio::AudioClipBuffer clip{};
    clip.SampleRate = Audio::kProceduralSynthSampleRate;
    const double sr = static_cast<double>(clip.SampleRate);
    const float k = std::clamp(strength, 0.15f, 2.0f);
    const std::size_t n = static_cast<std::size_t>(sr * 0.48);
    clip.Samples.resize(n, 0.0f);

    Rng rng(seed);
    double curStart = 0.0;
    for (int i = 0; i < 3; ++i)
    {
        const double start = curStart;
        curStart += 0.045 + rng.Next() * 0.05;
        const double f0 = (300.0 + rng.Next() * 260.0) / (i == 0 ? 1.35 : 1.0);
        const double peak = (0.16 * static_cast<double>(k)) / static_cast<double>(1 + i);
        double phase = 0.0;
        const std::size_t iStart = static_cast<std::size_t>(start * sr);
        const std::size_t iEnd = std::min(n, iStart + static_cast<std::size_t>(0.20 * sr));
        for (std::size_t s = iStart; s < iEnd; ++s)
        {
            const double dt = static_cast<double>(s - iStart) / sr;
            const double ratio = std::min(1.0, dt / 0.09);
            const double freq = f0 * std::pow(2.1, ratio);
            phase += kTwoPi * freq / sr;

            double env = 0.0;
            if (dt < 0.008)
            {
                env = peak * (dt / 0.008);
            }
            else if (dt < 0.16)
            {
                const double u = (dt - 0.008) / (0.16 - 0.008);
                env = peak * std::pow(0.0004 / std::max(peak, 1e-4), u);
            }
            clip.Samples[s] = static_cast<float>(std::clamp(clip.Samples[s] + std::sin(phase) * env, -1.0, 1.0));
        }
    }
    return clip;
}

Audio::AudioClipBuffer SynthesizePlanktonStirLoop(std::uint32_t seed)
{
    Audio::AudioClipBuffer clip{};
    clip.SampleRate = Audio::kProceduralSynthSampleRate;
    const double sr = static_cast<double>(clip.SampleRate);
    const std::size_t n = static_cast<std::size_t>(sr * 2.5);
    clip.Samples.resize(n, 0.0f);

    Rng rng(seed);
    OnePoleLowpass lp;
    OnePoleLowpass hp;
    double b = 0.0;
    for (std::size_t i = 0u; i < n; ++i)
    {
        const double white = rng.Next() * 2.0 - 1.0;
        b = (b + 0.025 * white) / 1.02;
        const double low = lp.Process(b * 3.2, 1400.0, sr);
        const double band = low - hp.Process(low, 320.0, sr);
        clip.Samples[i] = static_cast<float>(std::clamp(band * 1.6, -1.0, 1.0));
    }
    clip.MakeLoopable(2048u);
    return clip;
}

} // namespace GameEngine::GlowingPlankton
