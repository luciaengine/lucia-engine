// Common definitions for the 3D Eulerian flow solver compute kernels.
// Matches Engine/Modules/Rendering/Include/Rendering/Core/EulerianFlowSolver.h.
// Adapted from RaySynapse engine/device/shaders/flow.slang
// (MIT License, Copyright (c) 2026 georgevibing and contributors,
//  https://github.com/georgevibing/raysynapse/tree/d1572622bc64f60a27dc20725aca8b873c279552).

#ifndef GE_EULERIAN_FLOW_COMMON_GLSL
#define GE_EULERIAN_FLOW_COMMON_GLSL

const float kFlowSolidMarker = -1000.0;

layout(std140, set = 0, binding = 0) uniform EulerianFlowDomain
{
    vec4 grid;     // xyz = cell dimensions, w = cell spacing (m)
    vec4 origin;   // xyz = lower corner (m), w = dt (s)
    vec4 boundary; // xyz = negative-face inflow (m/s), w = speed cap (0 = off)
    vec4 options;  // x = pressure retention [0..1], y = quadratic advection (0|1)
} uDomain;

uint FlowCellIndex(uvec3 c)
{
    uvec3 n = uvec3(uDomain.grid.xyz);
    return c.x + n.x * (c.y + n.y * c.z);
}

#endif // GE_EULERIAN_FLOW_COMMON_GLSL
