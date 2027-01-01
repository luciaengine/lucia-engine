// Audio regression analysis & WAV diff utilities adapted from Falcon (MIT, Copyright (c) 2026 Tebarem,
// https://github.com/Tebarem/falcon).

#include "Audio/AudioDiff.h"

#include "Mathematics/Interpolation.h"

#include "Types/LittleEndianReader.h"
#include "Types/LittleEndianWriter.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <numbers>

namespace GameEngine::Audio
{

float32 ComputeRms(std::span<const float32> samples)
{
    if (samples.empty())
        return 0.0f;
    float64 sumSq = 0.0;
    for (float32 s : samples)
        sumSq += static_cast<float64>(s) * static_cast<float64>(s);
    return static_cast<float32>(std::sqrt(sumSq / static_cast<float64>(samples.size())));
}

float32 ComputePeakAbs(std::span<const float32> samples)
{
    float32 peak = 0.0f;
    for (float32 s : samples)
        peak = std::max(peak, std::fabs(s));
    return peak;
}

float32 ComputeBandEnergy(std::span<const float32> samples, uint32 sampleRate,
                          float32 minHz, float32 maxHz)
{
    if (samples.empty() || sampleRate == 0u || maxHz <= minHz)
        return 0.0f;

    const size_t n = std::min<size_t>(samples.size(), 4096u);
    const float32 nyquist = static_cast<float32>(sampleRate) * 0.5f;
    const float32 lo = std::max(1.0f, minHz);
    const float32 hi = std::min(nyquist, maxHz);
    if (hi <= lo)
        return 0.0f;

    const uint32 bins = 32u;
    float64 energy = 0.0;
    for (uint32 b = 0; b < bins; ++b)
    {
        const float32 frac = (static_cast<float32>(b) + 0.5f) / static_cast<float32>(bins);
        const float32 freq = Math::Lerp(lo, hi, frac);
        const float64 omega =
            2.0 * std::numbers::pi_v<float64> * static_cast<float64>(freq) /
            static_cast<float64>(sampleRate);
        const float64 coeff = 2.0 * std::cos(omega);
        float64 s0 = 0.0;
        float64 s1 = 0.0;
        float64 s2 = 0.0;
        for (size_t i = 0; i < n; ++i)
        {
            s0 = static_cast<float64>(samples[i]) + coeff * s1 - s2;
            s2 = s1;
            s1 = s0;
        }
        const float64 power = s1 * s1 + s2 * s2 - coeff * s1 * s2;
        energy += std::max(0.0, power) / static_cast<float64>(n * n);
    }
    return static_cast<float32>(energy / static_cast<float64>(bins));
}

float32 EstimateDominantFrequency(std::span<const float32> samples, uint32 sampleRate)
{
    if (samples.size() < 32u || sampleRate == 0u)
        return 0.0f;

    const size_t n = std::min<size_t>(samples.size(), 4096u);
    float32 bestFreq = 0.0f;
    float64 bestPower = -1.0;

    // Coarse-to-fine Goertzel sweep from 40 Hz to 6000 Hz.
    const float32 maxHz = std::min(6000.0f, static_cast<float32>(sampleRate) * 0.45f);
    for (float32 freq = 40.0f; freq <= maxHz; freq += 10.0f)
    {
        const float64 omega =
            2.0 * std::numbers::pi_v<float64> * static_cast<float64>(freq) /
            static_cast<float64>(sampleRate);
        const float64 coeff = 2.0 * std::cos(omega);
        float64 s1 = 0.0;
        float64 s2 = 0.0;
        for (size_t i = 0; i < n; ++i)
        {
            const float64 s0 = static_cast<float64>(samples[i]) + coeff * s1 - s2;
            s2 = s1;
            s1 = s0;
        }
        const float64 power = s1 * s1 + s2 * s2 - coeff * s1 * s2;
        if (power > bestPower)
        {
            bestPower = power;
            bestFreq = freq;
        }
    }
    return bestFreq;
}

PcmComparison ComparePcm(std::span<const float32> a, std::span<const float32> b,
                         float32 tolerance)
{
    PcmComparison out;
    out.RmsA = ComputeRms(a);
    out.RmsB = ComputeRms(b);
    if (a.size() != b.size())
    {
        out.Matches = false;
        out.PeakAbsDiff = 1.0f;
        out.RmsDiff = 1.0f;
        return out;
    }

    float64 sumSqDiff = 0.0;
    float32 peak = 0.0f;
    for (size_t i = 0; i < a.size(); ++i)
    {
        const float32 diff = std::fabs(a[i] - b[i]);
        peak = std::max(peak, diff);
        sumSqDiff += static_cast<float64>(diff) * static_cast<float64>(diff);
    }
    out.PeakAbsDiff = peak;
    out.RmsDiff = a.empty()
                      ? 0.0f
                      : static_cast<float32>(std::sqrt(sumSqDiff / static_cast<float64>(a.size())));
    out.Matches = peak <= tolerance;
    return out;
}

std::vector<uint8> EncodeWavPcm16(std::span<const float32> monoSamples, uint32 sampleRate)
{
    if (sampleRate == 0u || sampleRate > UINT32_MAX / 2 || monoSamples.size() > (UINT32_MAX - 44u) / sizeof(int16))
        return {};
    const uint32 dataBytes = static_cast<uint32>(monoSamples.size() * sizeof(int16));
    std::vector<uint8> wav;
    wav.reserve(44u + dataBytes);
    LittleEndianWriter w(wav);

    // RIFF header
    wav.insert(wav.end(), {'R', 'I', 'F', 'F'});
    w.Write<uint32>(36u + dataBytes);
    wav.insert(wav.end(), {'W', 'A', 'V', 'E'});

    // fmt chunk
    wav.insert(wav.end(), {'f', 'm', 't', ' '});
    w.Write<uint32>(16u);
    w.Write<uint16>(1u); // PCM
    w.Write<uint16>(1u); // mono
    w.Write<uint32>(sampleRate);
    w.Write<uint32>(sampleRate * 2u);
    w.Write<uint16>(2u);
    w.Write<uint16>(16u);

    // data chunk
    wav.insert(wav.end(), {'d', 'a', 't', 'a'});
    w.Write<uint32>(dataBytes);
    for (float32 s : monoSamples)
    {
        const float32 clamped = std::clamp(s, -1.0f, 1.0f);
        const int16 pcm = static_cast<int16>(std::lround(clamped * 32767.0f));
        w.Write<uint16>(static_cast<uint16>(pcm));
    }

    return wav;
}

bool WriteWavPcm16(const std::filesystem::path& path, std::span<const float32> monoSamples,
                   uint32 sampleRate)
{
    const auto wav = EncodeWavPcm16(monoSamples, sampleRate);
    if (wav.empty())
        return false;
    std::ofstream file(path, std::ios::binary);
    if (!file)
        return false;
    file.write(reinterpret_cast<const char*>(wav.data()), static_cast<std::streamsize>(wav.size()));
    return static_cast<bool>(file);
}

bool ReadWavPcm16(const std::filesystem::path& path, std::vector<float32>& outSamples,
                  uint32& outSampleRate)
{
    std::ifstream file(path, std::ios::binary);
    if (!file)
        return false;
    const std::vector<uint8> bytes((std::istreambuf_iterator<char>(file)),
                                   std::istreambuf_iterator<char>());
    if (bytes.size() < 44u)
        return false;

    LittleEndianReader r(bytes);
    const uint8* tag = nullptr;
    uint32 riffSize = 0;
    if (!r.Take(4u, tag) || std::string_view(reinterpret_cast<const char*>(tag), 4u) != "RIFF" ||
        !r.Read(riffSize) || !r.Take(4u, tag) ||
        std::string_view(reinterpret_cast<const char*>(tag), 4u) != "WAVE")
    {
        return false;
    }

    uint16 channels = 0;
    uint32 sampleRate = 0;
    uint16 bitsPerSample = 0;
    bool gotFmt = false;
    bool gotData = false;

    while (!r.AtEnd())
    {
        uint32 chunkSize = 0;
        if (!r.Take(4u, tag) || !r.Read(chunkSize))
            return false;
        const std::string_view chunkId(reinterpret_cast<const char*>(tag), 4u);
        const uint8* chunkData = nullptr;
        if (!r.Take(chunkSize, chunkData))
            return false;

        if (chunkId == "fmt " && chunkSize >= 16u)
        {
            LittleEndianReader fr(std::span<const uint8>(chunkData, chunkSize));
            uint16 format = 0;
            uint32 byteRate = 0;
            uint16 blockAlign = 0;
            if (!fr.Read(format) || format != 1u || !fr.Read(channels) || channels != 1u ||
                !fr.Read(sampleRate) || !fr.Read(byteRate) || !fr.Read(blockAlign) ||
                !fr.Read(bitsPerSample) || bitsPerSample != 16u)
            {
                return false;
            }
            gotFmt = true;
        }
        else if (chunkId == "data" && gotFmt)
        {
            const size_t count = chunkSize / 2u;
            outSamples.resize(count);
            for (size_t i = 0; i < count; ++i)
            {
                const uint16 u = static_cast<uint16>(chunkData[i * 2u]) |
                                 (static_cast<uint16>(chunkData[i * 2u + 1u]) << 8u);
                const int16 s = static_cast<int16>(u);
                outSamples[i] = static_cast<float32>(s) / 32767.0f;
            }
            gotData = true;
            break;
        }
    }

    if (!gotFmt || !gotData)
        return false;
    outSampleRate = sampleRate;
    return true;
}

} // namespace GameEngine::Audio
