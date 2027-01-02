#include "Audio2FaceWavLoader.h"

#include "Mathematics/Interpolation.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <numbers>

namespace GameEngine::Audio2Face
{
namespace
{

constexpr float kTwoPi = 2.0f * std::numbers::pi_v<float>;

uint16 ReadLe16(const uint8* p)
{
    return static_cast<uint16>(static_cast<uint16>(p[0]) | (static_cast<uint16>(p[1]) << 8u));
}

uint32 ReadLe32(const uint8* p)
{
    return static_cast<uint32>(p[0]) |
           (static_cast<uint32>(p[1]) << 8u) |
           (static_cast<uint32>(p[2]) << 16u) |
           (static_cast<uint32>(p[3]) << 24u);
}

int32 ReadLe24Signed(const uint8* p)
{
    int32 v = static_cast<int32>(p[0]) |
              (static_cast<int32>(p[1]) << 8u) |
              (static_cast<int32>(p[2]) << 16u);
    if ((v & 0x00800000) != 0)
        v |= 0xFF000000;
    return v;
}

float DeterministicNoise(uint32 seed)
{
    seed ^= seed << 13u;
    seed ^= seed >> 17u;
    seed ^= seed << 5u;
    return (static_cast<float>(seed & 0xFFFFu) / 32767.5f) - 1.0f;
}

bool Fail(std::string* outError, const char* msg)
{
    if (outError) *outError = msg;
    return false;
}

} // namespace

bool DecodeWavBytesMono16kHz(std::span<const uint8> bytes,
                             LoadedWavAudio& outAudio,
                             std::string* outError)
{
    outAudio = LoadedWavAudio{};
    if (bytes.size() < 12u)
        return Fail(outError, "WAV data is shorter than RIFF header");
    if (std::memcmp(bytes.data(), "RIFF", 4u) != 0 ||
        std::memcmp(bytes.data() + 8u, "WAVE", 4u) != 0)
        return Fail(outError, "Missing RIFF/WAVE signature");

    bool hasFmt = false;
    bool hasData = false;
    uint16 audioFormat = 0u;
    uint16 channels = 0u;
    uint32 sampleRate = 0u;
    uint16 bitsPerSample = 0u;
    std::span<const uint8> pcmData;

    size_t offset = 12u;
    while (offset + 8u <= bytes.size())
    {
        const uint8* chunkHeader = bytes.data() + offset;
        const uint32 chunkSize = ReadLe32(chunkHeader + 4u);
        const size_t payloadOffset = offset + 8u;
        if (payloadOffset + chunkSize > bytes.size())
            return Fail(outError, "Truncated WAV chunk");

        if (std::memcmp(chunkHeader, "fmt ", 4u) == 0)
        {
            if (chunkSize < 16u)
                return Fail(outError, "Invalid WAV fmt chunk");
            const uint8* fmt = bytes.data() + payloadOffset;
            audioFormat = ReadLe16(fmt + 0u);
            channels = ReadLe16(fmt + 2u);
            sampleRate = ReadLe32(fmt + 4u);
            bitsPerSample = ReadLe16(fmt + 14u);
            hasFmt = true;
        }
        else if (std::memcmp(chunkHeader, "data", 4u) == 0)
        {
            pcmData = bytes.subspan(payloadOffset, chunkSize);
            hasData = true;
        }

        offset = payloadOffset + chunkSize + (chunkSize & 1u);
    }

    if (!hasFmt || !hasData)
        return Fail(outError, "WAV is missing fmt or data chunk");
    if (channels == 0u || sampleRate == 0u)
        return Fail(outError, "Invalid WAV channel count or sample rate");
    if (audioFormat != 1u && audioFormat != 3u)
        return Fail(outError, "Unsupported WAV encoding (expected PCM or IEEE float)");

    const size_t bytesPerSample = bitsPerSample / 8u;
    const bool supported =
        (audioFormat == 1u && (bitsPerSample == 8u || bitsPerSample == 16u || bitsPerSample == 24u || bitsPerSample == 32u)) ||
        (audioFormat == 3u && bitsPerSample == 32u);
    if (!supported || bytesPerSample == 0u)
        return Fail(outError, "Unsupported WAV bit depth");

    const size_t frameStride = bytesPerSample * channels;
    const size_t inputFrames = pcmData.size() / frameStride;
    if (inputFrames == 0u)
        return Fail(outError, "WAV data chunk contains zero frames");

    std::vector<float> mono(inputFrames, 0.0f);
    const float invChannels = 1.0f / static_cast<float>(channels);

    for (size_t i = 0u; i < inputFrames; ++i)
    {
        float sum = 0.0f;
        const uint8* framePtr = pcmData.data() + i * frameStride;
        for (uint16 ch = 0u; ch < channels; ++ch)
        {
            const uint8* sp = framePtr + static_cast<size_t>(ch) * bytesPerSample;
            float s = 0.0f;
            if (audioFormat == 3u)
            {
                std::memcpy(&s, sp, sizeof(float));
                if (!std::isfinite(s)) s = 0.0f;
            }
            else if (bitsPerSample == 8u)
            {
                s = (static_cast<float>(sp[0]) - 128.0f) / 128.0f;
            }
            else if (bitsPerSample == 16u)
            {
                const int16 v = static_cast<int16>(ReadLe16(sp));
                s = static_cast<float>(v) / 32768.0f;
            }
            else if (bitsPerSample == 24u)
            {
                s = static_cast<float>(ReadLe24Signed(sp)) / 8388608.0f;
            }
            else if (bitsPerSample == 32u)
            {
                const int32 v = static_cast<int32>(ReadLe32(sp));
                s = static_cast<float>(static_cast<double>(v) / 2147483648.0);
            }
            sum += std::clamp(s, -1.0f, 1.0f);
        }
        mono[i] = std::clamp(sum * invChannels, -1.0f, 1.0f);
    }

    outAudio.OriginalSampleRateHz = sampleRate;
    outAudio.OriginalChannels = channels;
    outAudio.SampleRateHz = kTargetSampleRateHz;

    if (sampleRate == kTargetSampleRateHz)
    {
        outAudio.Samples = std::move(mono);
    }
    else
    {
        const double ratio = static_cast<double>(kTargetSampleRateHz) / static_cast<double>(sampleRate);
        const size_t outCount = std::max<size_t>(1u, static_cast<size_t>(std::llround(static_cast<double>(inputFrames) * ratio)));
        outAudio.Samples.resize(outCount, 0.0f);
        for (size_t i = 0u; i < outCount; ++i)
        {
            const double srcPos = (outCount > 1u)
                ? (static_cast<double>(i) / static_cast<double>(outCount - 1u)) * static_cast<double>(inputFrames - 1u)
                : 0.0;
            const size_t i0 = std::min(inputFrames - 1u, static_cast<size_t>(std::floor(srcPos)));
            const size_t i1 = std::min(inputFrames - 1u, i0 + 1u);
            const float frac = static_cast<float>(srcPos - static_cast<double>(i0));
            outAudio.Samples[i] = Math::Lerp(mono[i0], mono[i1], frac);
        }
    }

    outAudio.DurationSeconds =
        static_cast<float>(outAudio.Samples.size()) / static_cast<float>(kTargetSampleRateHz);
    return true;
}

bool LoadWavMono16kHz(const std::filesystem::path& path,
                      LoadedWavAudio& outAudio,
                      std::string* outError)
{
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in.is_open())
        return Fail(outError, "Unable to open WAV file");
    const std::streamoff size = in.tellg();
    if (size <= 0)
        return Fail(outError, "WAV file is empty");
    in.seekg(0, std::ios::beg);
    std::vector<uint8> buffer(static_cast<size_t>(size));
    if (!in.read(reinterpret_cast<char*>(buffer.data()), size))
        return Fail(outError, "Failed to read WAV file");
    return DecodeWavBytesMono16kHz(buffer, outAudio, outError);
}

void GenerateSyntheticSpeechFrame(float timeSeconds,
                                  uint32 sampleCount,
                                  uint32 sampleRateHz,
                                  std::vector<float>& outSamples)
{
    outSamples.assign(sampleCount, 0.0f);
    if (sampleCount == 0u || sampleRateHz == 0u)
        return;

    const float sr = static_cast<float>(sampleRateHz);
    for (uint32 i = 0u; i < sampleCount; ++i)
    {
        const float t = timeSeconds + static_cast<float>(i) / sr;
        // 4.0-second repeating syllable sequence: /a/ -> /o/ -> /i/ -> /s/ -> pause -> /e/.
        const float cycle = std::fmod(std::max(0.0f, t), 4.0f);
        float s = 0.0f;
        const float syllableEnv = 0.5f + 0.5f * std::sin(t * kTwoPi * 3.0f);
        const float env = 0.25f + 0.75f * syllableEnv;

        if (cycle < 0.85f)
        {
            // Open vowel /a/ (low-mid F1 ~700 Hz, F2 ~1150 Hz)
            s = (0.45f * std::sin(kTwoPi * 680.0f * t) +
                 0.30f * std::sin(kTwoPi * 1160.0f * t) +
                 0.12f * std::sin(kTwoPi * 145.0f * t)) * env;
        }
        else if (cycle < 1.60f)
        {
            // Rounded vowel /o/ (low F1 ~420 Hz, F2 ~850 Hz)
            s = (0.52f * std::sin(kTwoPi * 420.0f * t) +
                 0.26f * std::sin(kTwoPi * 840.0f * t) +
                 0.12f * std::sin(kTwoPi * 135.0f * t)) * env;
        }
        else if (cycle < 2.35f)
        {
            // Spread vowel /i/ (low F1 ~300 Hz, high F2 ~2250 Hz)
            s = (0.28f * std::sin(kTwoPi * 300.0f * t) +
                 0.44f * std::sin(kTwoPi * 2250.0f * t) +
                 0.14f * std::sin(kTwoPi * 155.0f * t)) * env;
        }
        else if (cycle < 3.00f)
        {
            // Fricative /s/ (high-frequency noise + 4.5 kHz sibilance)
            const uint32 seed = static_cast<uint32>(t * sr) * 1664525u + 1013904223u;
            const float n = DeterministicNoise(seed);
            s = (0.26f * std::sin(kTwoPi * 4400.0f * t) + 0.22f * n) * env;
        }
        else if (cycle < 3.35f)
        {
            // Brief breath pause
            s = 0.0f;
        }
        else
        {
            // Mid vowel /e/
            s = (0.35f * std::sin(kTwoPi * 520.0f * t) +
                 0.35f * std::sin(kTwoPi * 1850.0f * t)) * env;
        }

        outSamples[i] = std::clamp(s * 0.72f, -1.0f, 1.0f);
    }
}

} // namespace GameEngine::Audio2Face
