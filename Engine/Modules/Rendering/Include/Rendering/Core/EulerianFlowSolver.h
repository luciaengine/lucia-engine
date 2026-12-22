#pragma once

// Lightweight 3D Eulerian grid fluid/pyro transport solver layout, schedule, and CPU reference.
// Adapted from RaySynapse engine/device/flow.hpp
// (MIT License, Copyright (c) 2026 georgevibing and contributors,
//  https://github.com/georgevibing/raysynapse/tree/d1572622bc64f60a27dc20725aca8b873c279552).

#include "Mathematics/Vector2.h"
#include "Mathematics/Vector4.h"
#include "Types/Types.h"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace GameEngine
{
namespace Rendering
{

inline constexpr uint32 kEulerianFlowMinDim = 3u;
inline constexpr uint32 kEulerianFlowMaxDim = 2048u;
inline constexpr uint64 kEulerianFlowMaxCells = (1ull << 28);
inline constexpr float32 kEulerianFlowSolidPressureMarker = -1000.0f;

// 64-byte uniform block matching Shaders/Includes/eulerian_flow_common.glsl.
// Velocity cells store positive-face fluxes; velocity.w < -1.5 marks a solid obstacle cell.
struct alignas(16) EulerianFlowParams
{
    Mathematics::Vector4 GridAndCellSize;     // xyz = dimensions [3..2048], w = cell spacing (m)
    Mathematics::Vector4 OriginAndDeltaTime;  // xyz = lower corner (m), w = tick duration (s)
    Mathematics::Vector4 InflowAndSpeedLimit; // xyz = negative-face inflow (m/s), w = speed cap (0 = off)
    Mathematics::Vector4 Options;             // x = pressure retention [0..1], y = quadratic advection (0|1)
};
static_assert(sizeof(EulerianFlowParams) == 64u);

struct EulerianFlowLayout
{
    uint32 CellCount = 0;
    uint32 GroupCountX = 0;
    uint32 GroupCountY = 0;
    uint32 GroupCountZ = 0;
    uint64 FieldBufferBytes = 0;
    uint64 PressureBufferBytes = 0;
};

enum class EulerianFlowKernel : uint8
{
    Advect = 0,
    Divergence,
    Pressure,
    Project
};

struct EulerianFlowDispatch
{
    EulerianFlowKernel Kernel = EulerianFlowKernel::Advect;
    uint32 ReadVelocitySlot = 0;
    uint32 WriteVelocitySlot = 1;
    uint32 ReadFieldSlot = 0;
    uint32 WriteFieldSlot = 1;
    uint32 ReadPressureSlot = 0;
    uint32 WritePressureSlot = 1;
};

std::optional<EulerianFlowLayout> ComputeEulerianFlowLayout(
    const EulerianFlowParams& params,
    std::string* outError = nullptr);

// Build the ordered ping-pong dispatch schedule for one solver step.
// Ensures no kernel ever aliases its read and write slot for the same buffer family.
std::vector<EulerianFlowDispatch> BuildEulerianFlowSchedule(uint32 pressureIterations = 8u);

// CPU reference implementation mirroring Shaders/eulerian_flow_*.comp for deterministic tests.
bool StepEulerianFlowCpu(
    const EulerianFlowParams& params,
    uint32 pressureIterations,
    std::vector<Mathematics::Vector4>& velocity,
    std::vector<Mathematics::Vector4>& field,
    std::vector<Mathematics::Vector2>& pressure,
    std::string* outError = nullptr);

} // namespace Rendering
} // namespace GameEngine
