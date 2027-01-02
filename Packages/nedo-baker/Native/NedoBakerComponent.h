#pragma once

#include <cstdint>
#include <string>

namespace GameEngine::Components
{

enum class NedoPresetId : std::uint8_t
{
    Swatch = 0,
    Sleeve = 1,
    Contacts = 2,
    Gust = 3,
    CustomJson = 4,
};

enum class NedoCheckpointId : std::uint8_t
{
    Checkpoint20261205 = 0,
    Checkpoint20261208 = 1,
};

enum class NedoPrecisionId : std::uint8_t
{
    AutoFp16 = 0,
    Fp32 = 1,
};

struct NedoBaker
{
    NedoPresetId Preset = NedoPresetId::Swatch;
    NedoCheckpointId Checkpoint = NedoCheckpointId::Checkpoint20261205;
    NedoPrecisionId Precision = NedoPrecisionId::AutoFp16;
    bool Deterministic = true;
    bool LoopPlayback = true;
    bool Playing = true;
    bool CastsShadows = true;
    float PlaybackSpeed = 1.0f;
    float CurrentFrame = 0.0f;
    float Fps = 30.0f;
    char CustomScenePath[256] = {};
    char LastOutputDir[256] = {};
    std::uint32_t LastFrameCount = 0u;
    std::uint32_t LastVertexCount = 0u;
    std::uint32_t BakeRevision = 0u;

    bool operator==(const NedoBaker& other) const noexcept
    {
        return Preset == other.Preset &&
               Checkpoint == other.Checkpoint &&
               Precision == other.Precision &&
               Deterministic == other.Deterministic &&
               LoopPlayback == other.LoopPlayback &&
               Playing == other.Playing &&
               CastsShadows == other.CastsShadows &&
               PlaybackSpeed == other.PlaybackSpeed &&
               CurrentFrame == other.CurrentFrame &&
               Fps == other.Fps &&
               LastFrameCount == other.LastFrameCount &&
               LastVertexCount == other.LastVertexCount &&
               BakeRevision == other.BakeRevision &&
               std::char_traits<char>::compare(CustomScenePath, other.CustomScenePath, sizeof(CustomScenePath)) == 0 &&
               std::char_traits<char>::compare(LastOutputDir, other.LastOutputDir, sizeof(LastOutputDir)) == 0;
    }
};

} // namespace GameEngine::Components
