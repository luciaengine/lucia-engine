// Shared GPU particle ABI (std430/std140), flags, deterministic RNG, and analytic 3D curl noise.
// Mirrors Engine/Modules/Particles/Include/Particles/GpuParticleSimulator.h byte-for-byte.

#ifndef GE_PARTICLE_GPU_COMMON_GLSL
#define GE_PARTICLE_GPU_COMMON_GLSL

#include "Includes/integer_hash.glsl"

// Per-particle status flags (stored in floatBitsToUint(StartEndSizeDragFlags.w)).
const uint GE_GPU_PARTICLE_FLAG_ALIVE = 1u << 0u;
const uint GE_GPU_PARTICLE_FLAG_HAS_RIBBON = 1u << 1u;
const uint GE_GPU_PARTICLE_FLAG_COLLIDED = 1u << 2u;
const uint GE_GPU_PARTICLE_FLAG_LOCAL_SPACE = 1u << 3u;

// Spawn shape identifiers (stored in floatBitsToUint(emitter.PositionShape.w)).
const uint GE_GPU_SHAPE_POINT = 0u;
const uint GE_GPU_SHAPE_SPHERE = 1u;
const uint GE_GPU_SHAPE_CONE = 2u;
const uint GE_GPU_SHAPE_BOX = 3u;

// Emitter flags (stored in emitter.EmitControl.w).
const uint GE_GPU_EMITTER_FLAG_LOCAL_SPACE = 1u << 0u;
const uint GE_GPU_EMITTER_FLAG_RIBBON = 1u << 1u;
const uint GE_GPU_EMITTER_FLAG_SURFACE_ONLY = 1u << 2u;

// Simulation flags (stored in params.DispatchParams.w).
const uint GE_GPU_SIM_FLAG_GROUND_BOUNCE = 1u << 0u;
const uint GE_GPU_SIM_FLAG_GROUND_KILL = 1u << 1u;
const uint GE_GPU_SIM_FLAG_DEPTH_COLLISION = 1u << 2u;
const uint GE_GPU_SIM_FLAG_DISTANCE_FIELD_COLLISION = 1u << 3u;
const uint GE_GPU_SIM_FLAG_SORT_ENABLED = 1u << 4u;
const uint GE_GPU_SIM_FLAG_KILL_ON_DEPTH = 1u << 5u;
const uint GE_GPU_SIM_FLAG_KILL_ON_DISTANCE_FIELD = 1u << 6u;

// 128 bytes (std430) - matches GameEngine::Particles::GpuParticle.
struct GpuParticle
{
    vec4 positionAge;           // offset 0:   xyz = position, w = age (seconds)
    vec4 velocityLife;          // offset 16:  xyz = velocity, w = lifetime (seconds)
    vec4 color;                 // offset 32:  rgba = evaluated linear color
    vec4 startColor;            // offset 48:  rgba = spawn linear color
    vec4 endColor;              // offset 64:  rgba = end-of-life linear color
    vec4 sizeRotSeedRibbon;     // offset 80:  x = current size, y = rotation (rad), z = seed bits, w = ribbonId bits
    vec4 startEndSizeDragFlags; // offset 96:  x = start size, y = end size, z = drag, w = flags bits
    vec4 prevPosAndRestitution; // offset 112: xyz = previous position, w = bounce restitution [0..1]
};

// 32 bytes (std430) - matches GameEngine::Particles::GpuParticleCounters.
// DeadCount and PrevAliveCount persist across frames; fields from AliveCount onward reset at frame start.
struct GpuParticleCounters
{
    uint deadCount;         // offset 0
    uint prevAliveCount;    // offset 4
    uint aliveCount;        // offset 8
    uint emittedThisFrame;  // offset 12
    uint killedThisFrame;   // offset 16
    uint sortCount;         // offset 20
    uint ribbonVertexCount; // offset 24
    uint reserved;          // offset 28
};

// 64 bytes (std430) - matches GameEngine::Particles::GpuParticleDrawIndirect.
struct GpuParticleDrawIndirect
{
    // Offset 0: DrawIndirectCommand (non-indexed sprite quad strip)
    uint vertexCount;
    uint instanceCount;
    uint firstVertex;
    uint firstInstance;
    // Offset 16: DrawIndexedIndirectCommand (mesh/indexed quad)
    uint indexCount;
    uint indexedInstanceCount;
    uint firstIndex;
    int vertexOffset;
    uint firstIndexedInstance;
    uint pad0;
    uint pad1;
    uint pad2;
    // Offset 48: DrawIndirectCommand (camera-facing ribbon triangle strip)
    uint ribbonVertexCount;
    uint ribbonInstanceCount;
    uint ribbonFirstVertex;
    uint ribbonFirstInstance;
};

// 128 bytes (std430) - matches GameEngine::Particles::GpuParticleEmitterDesc.
struct GpuParticleEmitterDesc
{
    vec4 positionShape;  // offset 0:   xyz = origin, w = uintBitsToFloat(shape)
    vec4 directionSpeed; // offset 16:  xyz = spawn direction, w = base speed
    vec4 shapeParams;    // offset 32:  x = radius/coneAngle/boxX, y = innerRatio/boxY, z = boxZ, w = speedJitter
    vec4 startColor;     // offset 48:  rgba = linear start color
    vec4 endColor;       // offset 64:  rgba = linear end color
    vec4 lifetimeSize;   // offset 80:  x = minLife, y = maxLife, z = startSize, w = endSize
    vec4 physicsParams;  // offset 96:  x = drag, y = restitution, z = rotationRange, w = upwardBias
    uvec4 emitControl;   // offset 112: x = emitCount, y = seed, z = ribbonId, w = emitterFlags
};

// 320 bytes (std140) - matches GameEngine::Particles::GpuParticleSimParams.
struct GpuParticleSimParams
{
    mat4 viewProj;              // offset 0
    mat4 invViewProj;           // offset 64
    vec4 gravityDt;             // offset 128: xyz = gravity, w = deltaTime
    vec4 curlParams;            // offset 144: x = strength, y = frequency, z = scrollTime, w = globalDragScale
    vec4 groundPlane;           // offset 160: xyz = unit normal, w = plane offset (dot(n, p) + d = 0)
    vec4 collisionParams;       // offset 176: x = restitutionScale, y = friction, z = depthThickness, w = elapsedTime
    vec4 cameraPosWS;           // offset 192: xyz = camera world pos, w = collisionBias
    vec4 ribbonAndViewport;     // offset 208: x = widthScale, y = uvScale, z = tailWidthFactor, w = fadeStart [0..1]
    uvec4 dispatchParams;       // offset 224: x = maxParticles, y = totalEmitCount, z = emitterCount, w = simFlags
    uvec4 extraParams;          // offset 240: x = maxRibbonVerts, y = meshIndexCount, z = wdfCascades, w = wdfRes
    vec4 cameraRightAndSdf;     // offset 256: xyz = camera right, w = wdfSdfMaxDist
    vec4 depthViewportAndMisc;  // offset 272: x = depthWidth, y = depthHeight, z = bounceMinSpeed, w = unused
    vec4 windAndSeed;           // offset 288: xyz = wind acceleration, w = unused
    uvec4 indirectCounts;       // offset 304: x = spriteVertexCount, y = frameIndex, z = sortMode, w = ribbonEnabled
};

// 48 bytes (std430) - matches GameEngine::Particles::GpuRibbonVertex.
struct GpuRibbonVertex
{
    vec4 positionWidth; // offset 0:  xyz = vertex position, w = half-width
    vec4 color;         // offset 16: rgba = tapered linear color
    vec4 uvRibbonAge;   // offset 32: x = u, y = v, z = uintBitsToFloat(ribbonId), w = normalizedAge
};

vec3 GpuParticleSafeNormalize(vec3 v, vec3 fallback)
{
    float lenSq = dot(v, v);
    if (lenSq > 1.0e-12)
        return v * inversesqrt(lenSq);
    return fallback;
}

float GpuParticleNextUnit(inout uint state)
{
    state = GE_HashU32(state + 0x9E3779B9u);
    return float(state >> 8u) * (1.0 / 16777216.0);
}

void GpuParticleBuildBasis(vec3 forward, out vec3 outRight, out vec3 outUp)
{
    vec3 n = GpuParticleSafeNormalize(forward, vec3(0.0, 1.0, 0.0));
    vec3 helper = (abs(n.y) < 0.99) ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0);
    outRight = GpuParticleSafeNormalize(cross(helper, n), vec3(1.0, 0.0, 0.0));
    outUp = cross(n, outRight);
}

vec3 GpuParticleHashGrad3D(ivec3 cell)
{
    uint h = GE_HashU32(uint(cell.x) * 73856093u ^ uint(cell.y) * 19349663u ^ uint(cell.z) * 83492791u);
    // 12 classic 3D cube-edge gradient directions give isotropic, branch-light simplex potential noise.
    uint idx = h % 12u;
    if (idx == 0u) return vec3( 1.0,  1.0,  0.0);
    if (idx == 1u) return vec3(-1.0,  1.0,  0.0);
    if (idx == 2u) return vec3( 1.0, -1.0,  0.0);
    if (idx == 3u) return vec3(-1.0, -1.0,  0.0);
    if (idx == 4u) return vec3( 1.0,  0.0,  1.0);
    if (idx == 5u) return vec3(-1.0,  0.0,  1.0);
    if (idx == 6u) return vec3( 1.0,  0.0, -1.0);
    if (idx == 7u) return vec3(-1.0,  0.0, -1.0);
    if (idx == 8u) return vec3( 0.0,  1.0,  1.0);
    if (idx == 9u) return vec3( 0.0, -1.0,  1.0);
    if (idx == 10u) return vec3( 0.0,  1.0, -1.0);
    return vec3(0.0, -1.0, -1.0);
}

// 3D simplex noise returning both value and exact analytic spatial gradient.
float GpuParticleSimplexNoise3D(vec3 p, out vec3 outGrad)
{
    const float kSkew = 1.0 / 3.0;
    const float kUnskew = 1.0 / 6.0;
    const float kScale = 32.0;

    float s = (p.x + p.y + p.z) * kSkew;
    vec3 ip = floor(p + vec3(s));
    ivec3 i = ivec3(ip);
    float t0 = (ip.x + ip.y + ip.z) * kUnskew;
    vec3 x0 = p - (ip - vec3(t0));

    ivec3 i1;
    ivec3 i2;
    if (x0.x >= x0.y)
    {
        if (x0.y >= x0.z) { i1 = ivec3(1, 0, 0); i2 = ivec3(1, 1, 0); }
        else if (x0.x >= x0.z) { i1 = ivec3(1, 0, 0); i2 = ivec3(1, 0, 1); }
        else { i1 = ivec3(0, 0, 1); i2 = ivec3(1, 0, 1); }
    }
    else
    {
        if (x0.y < x0.z) { i1 = ivec3(0, 0, 1); i2 = ivec3(0, 1, 1); }
        else if (x0.x < x0.z) { i1 = ivec3(0, 1, 0); i2 = ivec3(0, 1, 1); }
        else { i1 = ivec3(0, 1, 0); i2 = ivec3(1, 1, 0); }
    }

    vec3 x1 = x0 - vec3(i1) + vec3(kUnskew);
    vec3 x2 = x0 - vec3(i2) + vec3(2.0 * kUnskew);
    vec3 x3 = x0 - vec3(1.0) + vec3(3.0 * kUnskew);

    float value = 0.0;
    vec3 grad = vec3(0.0);

    vec3 corners[4];
    corners[0] = x0;
    corners[1] = x1;
    corners[2] = x2;
    corners[3] = x3;

    ivec3 offsets[4];
    offsets[0] = ivec3(0);
    offsets[1] = i1;
    offsets[2] = i2;
    offsets[3] = ivec3(1);

    for (int k = 0; k < 4; ++k)
    {
        vec3 c = corners[k];
        float w = 0.6 - dot(c, c);
        if (w > 0.0)
        {
            vec3 g = GpuParticleHashGrad3D(i + offsets[k]);
            float w2 = w * w;
            float w3 = w2 * w;
            float w4 = w2 * w2;
            float gv = dot(g, c);
            value += w4 * gv;
            grad += w4 * g - 8.0 * w3 * gv * c;
        }
    }

    outGrad = kScale * grad;
    return kScale * value;
}

// Divergence-free 3D curl field from three decorrelated simplex-potential analytic gradients.
vec3 GpuParticleCurlNoise3D(vec3 p)
{
    vec3 gX;
    vec3 gY;
    vec3 gZ;
    GpuParticleSimplexNoise3D(p, gX);
    GpuParticleSimplexNoise3D(p + vec3(31.4159, 17.3205, 53.8516), gY);
    GpuParticleSimplexNoise3D(p + vec3(-47.1239, 67.8901, 13.7174), gZ);
    return vec3(
        gZ.y - gY.z,
        gX.z - gZ.x,
        gY.x - gX.y
    );
}

#endif // GE_PARTICLE_GPU_COMMON_GLSL
