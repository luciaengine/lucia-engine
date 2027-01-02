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
    float PlaybackSpeed = 1.0f;
    char CustomScenePath[256] = {};
    char LastOutputDir[256] = {};
    std::uint32_t LastFrameCount = 0u;
    std::uint32_t LastVertexCount = 0u;
};

} // namespace GameEngine::Components
