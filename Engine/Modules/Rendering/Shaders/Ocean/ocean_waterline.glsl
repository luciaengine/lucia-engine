// Reconstruct the inner ring triangle under the lens. The caller supplies
// OceanWaterlineDisplacement in the view's sector.
#ifndef GE_OCEAN_WATERLINE_GLSL
#define GE_OCEAN_WATERLINE_GLSL

#include "Ocean/ocean_ring_layout.glsl"

vec3 OceanWaterlineVertex(vec2 source, vec2 minWaveSize)
{
    return vec3(source.x, 0.0, source.y) + OceanWaterlineDisplacement(source, minWaveSize);
}

// xy is the height gradient, z is the height at the eye and w is the cell width.
vec4 OceanWaterlinePlane(vec3 eye, float seaLevel, vec2 snapPhase, float patchExtent, float cellsPerTile)
{
    OceanRingVertex ring = OceanPlaceRingVertex(vec4(0.0, 0.0, 0.0, 1.0), eye, snapPhase,
                                               seaLevel, patchExtent, cellsPerTile);
    vec2 waveSize = OceanGeometryWaveSizes(ring.footprint);
    // Locate the source cell before the waves move its vertices horizontally.
    vec2 source = eye.xz;
    for (int i = 0; i < 2; ++i)
        source = eye.xz - OceanWaterlineDisplacement(source, waveSize.xx).xz;

    vec2 cell = floor((source - ring.pointXZ) / ring.gridWidth);
    vec2 base = ring.pointXZ + cell * ring.gridWidth;
    // OceanRingMesh alternates the diagonal. Its endpoints determine which
    // third vertex the displaced triangle needs.
    float odd = mod(cell.x + cell.y, 2.0);
    vec3 a = OceanWaterlineVertex(base + vec2(odd, 0.0) * ring.gridWidth, waveSize);
    vec3 b = OceanWaterlineVertex(base + vec2(1.0 - odd, 1.0) * ring.gridWidth, waveSize);
    vec2 diagonal = b.xz - a.xz;
    bool left = dot(vec2(-diagonal.y, diagonal.x), eye.xz - a.xz) > 0.0;
    vec2 corner = left ? vec2(0.0, 1.0 - odd) : vec2(1.0, odd);
    vec3 c = OceanWaterlineVertex(base + corner * ring.gridWidth, waveSize);
    vec3 normal = cross(b - a, c - a);
    // A folded cell can present a vertical edge to the lens.
    if (abs(normal.y) < ring.gridWidth * ring.gridWidth * 0.01)
        return vec4(0.0);
    vec2 gradient = -normal.xz / normal.y;
    float eyeHeight = seaLevel + a.y + dot(gradient, eye.xz - a.xz);
    return vec4(gradient, eyeHeight, ring.gridWidth);
}

float OceanWaterlineHeight(vec4 plane, vec2 offsetFromEye)
{
    return plane.z + dot(plane.xy, offsetFromEye);
}

#endif
