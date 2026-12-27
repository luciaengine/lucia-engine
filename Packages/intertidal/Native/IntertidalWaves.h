// Ported from jeantimex/Intertidal web/src/sim/waves.ts (MIT License).
// Copyright (c) 2026 Yong Su (jeantimex). See Packages/intertidal/Licenses/Intertidal-MIT.txt.
#pragma once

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

// Fills wave fields inside the float view of the Params uniform buffer (at least 177 floats).
void WriteWaves(float* paramsFloats, float time, float size, float foam) noexcept;

} // namespace GameEngine::Intertidal
