#pragma once

#include "Mathematics/Vector3.h"
#include "Types/Types.h"

#include <type_traits>

namespace GameEngine::Components
{

/// Real-time XPBD/DEM granular particle chute emitter coupled with world Box/Plane colliders.
struct GranularEmitter
{
    static constexpr bool KeepsOwnEnabledField = true;

    // @ge-tooltip Particle radius in meters
    // @ge-range 0.01 0.5
    float32 GrainRadius = 0.05f;
    // @ge-tooltip Chute nozzle radius in meters
    // @ge-range 0.02 5.0
    float32 NozzleRadius = 0.25f;
    // @ge-tooltip Granular particles emitted per second
    // @ge-range 0 2000
    float32 EmitRate = 120.0f;
    // @ge-tooltip Initial discharge speed along -Y local axis (m/s)
    // @ge-range 0 25
    float32 Speed = 1.2f;
    // @ge-tooltip Maximum live grains simulated per emitter
    // @ge-range 16 16384
    uint32 MaxGrains = 1024u;
    // @ge-tooltip Fallback ground plane elevation in world space
    float32 FloorY = 0.0f;
    // @ge-tooltip Linear RGB color stamped when EmitMediaStamps is enabled
    Mathematics::Vector3 GrainColor{0.76f, 0.68f, 0.52f};
    // @ge-tooltip Feed strided grain stamps into ParticleMediaNode volumetric rendering
    bool EmitMediaStamps = false;
    // @ge-tooltip Enable or pause granular emission and simulation
    bool Enabled = true;
};

static_assert(std::is_trivially_copyable_v<GranularEmitter>,
              "GranularEmitter must be trivially copyable for ECS");
static_assert(std::is_standard_layout_v<GranularEmitter>,
              "GranularEmitter must be standard layout for ECS");

} // namespace GameEngine::Components
