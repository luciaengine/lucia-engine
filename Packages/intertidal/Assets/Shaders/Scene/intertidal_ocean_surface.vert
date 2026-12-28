#version 450

// 10-level world-snapped nested Cartesian ocean clipmap vertex shader with outer-band
// vertex morphing and LOD-locked wave low-pass footprint (zero vertex swimming / jitter on dolly).
// Evaluates Intertidal's exact wave spectrum (shared/waves.wgsl) inside and around every 3D pocket,
// smoothly transitioning to 8 gentle multi-directional open-sea swells outside the pocket SDF.

layout(std140, set = 0, binding = 0) uniform IntertidalOceanUBO
{
    mat4 uViewProjRel;
    mat4 uInvViewProjRel;
    vec4 uEyeRelTime;          // xyz = eyeRel, w = simTime
    vec4 uEyeWorldScale;       // xyz = eyeWorld, w = entityUniformScale
    vec4 uEntityOriginHorizon; // xyz = entityOriginWorld, w = oceanHorizonMeters
    vec4 uEntityInvRotQuat;    // xyzw = invEntityRot (x,y,z,w)
    vec4 uGridParams;          // x = clipmapGridN, y = clipmapLevels, z = openSeaWaveHeight, w = exposure
    vec4 uViewportDepth;       // xy = viewportSize, z = seabedDepthMeters, w = waterClarity
    vec4 uScatterRipples;      // xyz = scatter, w = rippleStrength
    vec4 uAbsorbRefl;          // xyz = absorb, w = reflectivity
    vec4 uFoamTintCover;       // xyz = foamTint, w = foamCover
    vec4 uPaleTintPockets;     // xyz = paleTint, w = float(pocketCount)
    vec4 uSunDirPad;           // xyz = world Y-up sun dir
    vec4 uSunColorPad;         // xyz = sunColor
    vec4 uSkyLightPad;         // xyz = skyLight
    vec4 uSunInWaterPad;       // xyz = sunInWater
    vec4 uDuskGlowPad;         // xyz = duskGlow
    vec4 uSwell;               // xy = swellPhases, z = waveSize, w = foam
    vec4 uSurges[8];
    vec4 uChopWaves[12];
    vec4 uChopState[12];
    vec4 uPocketPosScale[4];   // xyz = pocketWorldPos, w = pocketScale
    vec4 uPocketInvRot[4];     // xyzw = pocketInvRot (x,y,z,w)
    vec4 uPocketParams[4];     // x = feather, y = packMinX, z = packMaxX, w = active
    vec4 uInteractorPosRad[16];// xyz = worldPos, w = horizontal radius
    vec4 uInteractorVel[16];   // xyz = worldVel, w = active (1 or 0)
} ubo;

layout(location = 0) out vec3 vWorldPos;
layout(location = 1) out vec3 vRelPos;
layout(location = 2) out vec2 vOceanLocalXY;
layout(location = 3) out float vWaveHeight;
layout(location = 4) out float vDistToCam;

const vec2 kWaveDir = vec2(-0.42, 0.907);
const float kWaveDepth = 0.28;
const vec2 kRefPoint = vec2(1.5, 0.15);

// Must match kFarSwells in IntertidalWaves.cpp for CPU buoyancy parity.
const int kFarSwellCount = 8;
const vec2 kFarDirs[8] = vec2[8](
    vec2(-0.420,  0.907),
    vec2(-0.766,  0.643),
    vec2( 0.139,  0.990),
    vec2(-0.940,  0.342),
    vec2( 0.574,  0.819),
    vec2(-0.174,  0.985),
    vec2( 0.866,  0.500),
    vec2(-0.643, -0.766)
);
const float kFarK[8]     = float[8](0.31, 0.47, 0.23, 0.69, 0.53, 0.89, 0.39, 0.61);
const float kFarAmp[8]   = float[8](0.0165, 0.01125, 0.0150, 0.0075, 0.00825, 0.00525, 0.00675, 0.0045);
const float kFarSpeed[8] = float[8](1.74, 1.42, 2.08, 1.18, 1.33, 1.05, 1.56, 1.25);
const float kFarPhase[8] = float[8](0.4, 1.9, 3.1, 4.7, 2.5, 5.3, 0.9, 3.8);

vec3 quatRotate(vec4 q, vec3 v)
{
    vec3 t = 2.0 * cross(q.xyz, v);
    return v + q.w * t + cross(q.xyz, t);
}

// Signed distance outside the nearest active 3D pocket's rounded box (0 inside/on boundary).
float evalPocketOutsideDist(vec3 worldPos)
{
    int count = int(ubo.uPaleTintPockets.w + 0.5);
    if (count <= 0)
        return 100.0;
    float minDist = 100.0;
    for (int i = 0; i < 4; ++i)
    {
        if (i >= count || ubo.uPocketParams[i].w < 0.5)
            continue;
        float sc = max(ubo.uPocketPosScale[i].w, 0.01);
        vec3 lp = quatRotate(ubo.uPocketInvRot[i], worldPos - ubo.uPocketPosScale[i].xyz) / sc;
        vec2 ixy = vec2(1.038, 0.87) + lp.xz;
        vec2 q = abs(ixy - vec2(1.038, 0.885)) - (vec2(0.94, 0.76) - vec2(0.28));
        float roundedSdf = length(max(q, vec2(0.0))) + min(max(q.x, q.y), 0.0) - 0.28;
        minDist = min(minDist, max(roundedSdf, 0.0));
    }
    return minDist;
}

float evalWaveHeight(vec2 ixy, float farBlend, float footprint)
{
    float waveSpeed = sqrt(9.81 * kWaveDepth);
    float delay = dot(ixy - kRefPoint, kWaveDir) / waveSpeed;
    float swellScale = ubo.uSwell.z;

    float phaseA = ubo.uSwell.x - delay * 5.1;
    float phaseB = ubo.uSwell.y - delay * 8.3;
    float longAtten = 1.0 / (1.0 + pow(0.95 * footprint, 2.0));
    float h = (0.016 * sin(phaseA) + 0.009 * sin(phaseB)) * swellScale * longAtten;

    for (int i = 0; i < 8; ++i)
    {
        vec4 surge = ubo.uSurges[i];
        if (surge.y == 0.0)
            continue;
        float since = surge.x - delay;
        float dur = max(surge.z, 1e-3);
        vec3 scaled = clamp(
            vec3(since / dur, (since + 2.6 * dur) / (1.5 * dur), (since - 3.0 * dur) / (1.6 * dur)),
            vec3(-20.0), vec3(20.0));
        vec3 sech = 1.0 / cosh(scaled);
        vec3 heights = vec3(1.0, -0.30, -0.15) * surge.y;
        h += dot(heights, sech * sech) * longAtten;
    }

    float chopFade = 1.0 - smoothstep(25.0, 220.0, farBlend * 220.0);
    if (chopFade > 0.001)
    {
        float chopSum = 0.0;
        for (int i = 0; i < 12; ++i)
        {
            float k = ubo.uChopWaves[i].z;
            float lp = 1.0 / (1.0 + pow(k * footprint, 2.0));
            chopSum += ubo.uChopState[i].x * lp * cos(dot(ubo.uChopWaves[i].xy, ixy) + ubo.uChopState[i].y);
        }
        h += chopSum * chopFade;
    }

    float farAmp = ubo.uGridParams.z * swellScale * farBlend;
    if (farAmp > 0.0005)
    {
        float t = ubo.uEyeRelTime.w;
        float s = 0.0;
        for (int i = 0; i < kFarSwellCount; ++i)
        {
            float k = kFarK[i];
            float lp = 1.0 / (1.0 + pow(k * footprint, 2.0));
            float ph = dot(ixy, kFarDirs[i]) * k - t * kFarSpeed[i] + kFarPhase[i];
            s += kFarAmp[i] * lp * sin(ph);
        }
        h += s * farAmp;
    }
    return h;
}

float evalInteractorHeight(vec2 worldXZ, float t)
{
    float h = 0.0;
    for (int i = 0; i < 16; ++i)
    {
        if (ubo.uInteractorVel[i].w < 0.5 || ubo.uInteractorPosRad[i].w <= 0.05)
            continue;
        float radius = ubo.uInteractorPosRad[i].w;
        vec2 rel = worldXZ - ubo.uInteractorPosRad[i].xz;
        float dist = length(rel);
        float edge = dist - radius;

        // Stationary & moving surf diffraction rings around every sea-level object.
        if (edge > -radius * 0.5 && edge < 18.0 + radius * 1.5)
        {
            float env = exp(-max(edge, 0.0) * 0.32) * smoothstep(-radius * 0.3, 0.25, edge);
            float amp = clamp(0.06 + radius * 0.025, 0.05, 0.22);
            h += amp * sin(edge * 2.2 - t * 3.6) * env;
        }

        // Moving-object Kelvin wake behind traveling objects.
        vec2 velXZ = ubo.uInteractorVel[i].xz;
        float speed = length(velXZ);
        if (speed > 0.25)
        {
            vec2 dir = velXZ / speed;
            float along = dot(rel, -dir);
            float wakeLen = clamp(speed * 4.5, 4.0, 42.0);
            if (along > -radius * 0.3 && along < wakeLen)
            {
                float across = dot(rel, vec2(-dir.y, dir.x));
                float coneHalf = radius + max(along, 0.0) * 0.42;
                float edgeD = abs(across) - coneHalf;
                if (edgeD < 3.0)
                {
                    float wEnv = exp(-max(along, 0.0) / (wakeLen * 0.55)) *
                                 (1.0 - smoothstep(-0.8, 2.5, edgeD));
                    float wakeAmp = clamp(speed * 0.045, 0.04, 0.28);
                    h += wakeAmp * cos(abs(across) * 2.8 - max(along, 0.0) * 1.3 - t * 2.2) * wEnv;
                }
            }
        }
    }
    return clamp(h, -0.45, 0.45);
}

void main()
{
    int N = int(ubo.uGridParams.x + 0.5);
    int stride = N + 1;
    int vertsPerLevel = stride * stride;

    int level = gl_VertexIndex / vertsPerLevel;
    int rem = gl_VertexIndex - level * vertsPerLevel;
    int gz = rem / stride;
    int gx = rem - gz * stride;

    float halfN = float(N) * 0.5;
    vec2 localIdx = vec2(float(gx) - halfN, float(gz) - halfN);

    float horizon = max(ubo.uEntityOriginHorizon.w, 100.0);
    float baseCell = max(0.25, horizon / 8192.0);
    float cellSize = baseCell * exp2(float(level));

    vec2 camXZ = ubo.uEyeWorldScale.xz;
    vec2 snapStep = vec2(2.0 * cellSize);
    vec2 levelCenter = floor(camXZ / snapStep + 0.5) * snapStep;
    vec2 worldXZ = levelCenter + localIdx * cellSize;

    // Smoothly morph odd world-grid vertices onto even parent lines near the outer band of each level.
    float morph = smoothstep(23.0, 31.0, max(abs(localIdx.x), abs(localIdx.y)));
    vec2 worldCell = floor(worldXZ / cellSize + 0.5);
    vec2 oddMask = mod(abs(worldCell), 2.0);
    vec2 morphDir = vec2(localIdx.x >= 0.0 ? 1.0 : -1.0, localIdx.y >= 0.0 ? 1.0 : -1.0);
    worldXZ += oddMask * morphDir * (morph * cellSize);

    // Clamp outermost extent smoothly to the configured horizon radius.
    vec2 fromCam = worldXZ - camXZ;
    float dCam = length(fromCam);
    if (dCam > horizon)
        worldXZ = camXZ + fromCam * (horizon / dCam);

    float scale = max(ubo.uEyeWorldScale.w, 0.01);
    float baseY = ubo.uEntityOriginHorizon.y;
    vec3 flatWorld = vec3(worldXZ.x, baseY, worldXZ.y);
    vec3 localP = quatRotate(ubo.uEntityInvRotQuat, flatWorld - ubo.uEntityOriginHorizon.xyz) / scale;
    vec2 ixy = vec2(1.038, 0.87) + localP.xz;

    float pocketOutsideDist = evalPocketOutsideDist(flatWorld);
    float farBlend = smoothstep(0.35, 3.8, pocketOutsideDist);
    // LOD-locked low-pass footprint (100% independent of continuous camera motion).
    float footprint = mix(cellSize, 2.0 * cellSize, morph) * 0.35 / max(scale, 0.1);
    float hLocal = evalWaveHeight(ixy, farBlend, footprint);
    float hWorld = hLocal * scale;
    // Dynamic surf rings and Kelvin wakes from objects across the entire open ocean.
    float hInteract = evalInteractorHeight(worldXZ, ubo.uEyeRelTime.w) * smoothstep(0.05, 0.6, pocketOutsideDist);
    hWorld += hInteract;

    vec3 worldPos = vec3(worldXZ.x, baseY + hWorld, worldXZ.y);
    vec3 eyeToWorld = worldPos - ubo.uEyeWorldScale.xyz;
    vec3 relPos = ubo.uEyeRelTime.xyz + eyeToWorld;

    vWorldPos = worldPos;
    vRelPos = relPos;
    vOceanLocalXY = ixy;
    vWaveHeight = hLocal;
    vDistToCam = length(eyeToWorld);

    gl_Position = ubo.uViewProjRel * vec4(relPos, 1.0);
}
