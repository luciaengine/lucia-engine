// Ported from jeantimex/Intertidal web/src/sim/waves.ts (MIT License).
// Copyright (c) 2026 Yong Su (jeantimex). See Packages/intertidal/Licenses/Intertidal-MIT.txt.
#pragma once

#include "Mathematics/Vector3.h"

#include <array>
#include <cstddef>

namespace GameEngine::Intertidal
{

inline constexpr float kWaveStartTime = -2.0f;
inline constexpr float kWavePeriodSeconds = 9.4f;
inline constexpr std::size_t kMaxSurges = 8u;
inline constexpr std::size_t kChopWaveCount = 12u;

// Word offsets in the 720-byte Params uniform buffer (common.wgsl).
inline constexpr std::size_t kParamSwellWord = 20u;
inline constexpr std::size_t kParamSurgeWord = 32u;
inline constexpr std::size_t kParamChopWavesWord = 64u;
inline constexpr std::size_t kParamChopStateWord = 112u;

struct IntertidalWaveState
{
    std::array<float, 4> Swell{};
    std::array<std::array<float, 4>, kMaxSurges> Surges{};
    std::array<std::array<float, 4>, kChopWaveCount> ChopWaves{};
    std::array<std::array<float, 4>, kChopWaveCount> ChopState{};
};

// Builds the wave state shifted by (originOffsetX, originOffsetY) in Intertidal local metres so
// sliding the 3D solver pocket keeps waves locked to world coordinates without modifying shared/waves.wgsl.
IntertidalWaveState BuildWaveState(float time,
                                   float size,
                                   float foam,
                                   float originOffsetX = 0.0f,
                                   float originOffsetY = 0.0f) noexcept;

// Fills wave fields inside the float view of the Params uniform buffer (at least 177 floats).
void WriteWaves(float* paramsFloats,
                float time,
                float size,
                float foam,
                float originOffsetX = 0.0f,
                float originOffsetY = 0.0f) noexcept;

// Evaluates exact wave height (metres above box bottom, mean = SEA_LEVEL 0.34), analytic Z-up normal,
// and optional Z-up velocity matching shared/waves.wgsl plus optional far-field open-sea swells.
void EvaluateWaveHeightAndNormal(const IntertidalWaveState& state,
                                 float xI,
                                 float yI,
                                 float farFieldBlend,
                                 float openSeaWaveHeight,
                                 float& outHeightZ,
                                 Mathematics::Vector3& outNormalZUp,
                                 Mathematics::Vector3* outVelocityZUp = nullptr) noexcept;

} // namespace GameEngine::Intertidal
