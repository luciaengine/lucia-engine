// Adapted from maxliebscher/AllWeatherJS (MIT License, Copyright (c) 2026 Max Liebscher and AllWeatherJS contributors).
// Sources:
//   https://github.com/maxliebscher/AllWeatherJS/tree/4876307de96e7be156c8932195aa4bba9bb71f4f/demo/woodland/sprig.js
//   https://github.com/maxliebscher/AllWeatherJS/tree/4876307de96e7be156c8932195aa4bba9bb71f4f/src/runoff.js
//
// Instanced 3D sphere and hanging edge/tip teardrop beads attached to nearby grass blades.
// Reuses the blade's exact wind/bend/twist math (GrassBuildBladeVertex) so every bead moves
// seamlessly with its leaf.

#define GE_GRASS_VERTEX_HELPERS_ONLY
#include "TerrainGrass/terrain_grass_vertex_modifier.glsl"
#include "Includes/srgb_transfer.glsl"

layout(location = 0) in vec4 aBead; // xyz = unit sphere position, w = slot index (0 = sessile, 1 = hanging teardrop)

vec3 grassDropColorFromArgb(uint argb)
{
    return SRGBToLinear(vec3(
        float((argb >> 16) & 0xFFu),
        float((argb >> 8) & 0xFFu),
        float(argb & 0xFFu)
    ) * (1.0 / 255.0));
}

void grassCollapseDrop(inout VertexOutput v)
{
    v.position = vec3(0.0);
    v.normal = vec3(0.0, 1.0, 0.0);
    v.uv0 = vec2(0.0);
    v.custom0 = vec4(0.0);
}

void ModifyVertex(inout VertexOutput v, InstanceData inst)
{
    float wetness = clamp(GrassDraw.RainWetness, 0.0, 1.0);
    if (wetness <= 0.01)
    {
        grassCollapseDrop(v);
        return;
    }

    uint instanceIdx = uint(gl_InstanceIndex);
    GrassBladeInstance blade = grassInstances[instanceIdx];
    if (blade.BladeHeight <= 0.0 && blade.BladeWidth <= 0.0)
    {
        grassCollapseDrop(v);
        return;
    }

    const float kDropFadeStart = 2.2;
    const float kDropMaxDist = 3.6;
    vec3 originWorld = GE_RenderOriginWorld();
    vec3 eyeRel = GE_CameraEyeRel();
    vec3 approxRoot = vec3(blade.WorldX, blade.RootY, blade.WorldZ) - originWorld;
    vec3 toBlade = approxRoot - eyeRel;
    if (dot(toBlade, toBlade) >= kDropMaxDist * kDropMaxDist)
    {
        grassCollapseDrop(v);
        return;
    }

    uint terrainIdx = blade.TerrainIndex;
    TerrainParamsEntry tp = terrains[terrainIdx];
    bool texturedCard = (tp.GrassEnabled & 4u) != 0u;
    if (texturedCard)
    {
        grassCollapseDrop(v);
        return;
    }

    vec2 terrainUV = clamp(vec2(
        (blade.WorldX - tp.WorldOriginX) / max(tp.WorldSizeX, 0.0001),
        (blade.WorldZ - tp.WorldOriginZ) / max(tp.WorldSizeZ, 0.0001)
    ), vec2(0.0), vec2(1.0));
    bool groundFromPages = (blade.Flags & kGrassFlagGroundFromPages) != 0u;
    float rootY = blade.RootY;
    if (!groundFromPages && tp.HeightmapBindless != 0u)
        rootY = tp.WorldOriginY + sampleHeight01(tp, terrainUV) * tp.HeightScale;
    vec3 terrainNormal;
    if (groundFromPages)
    {
        float ny = sqrt(max(1.0 - blade.NormalX * blade.NormalX - blade.NormalZ * blade.NormalZ, 0.0));
        terrainNormal = normalize(vec3(blade.NormalX, ny, blade.NormalZ));
    }
    else
    {
        terrainNormal = sampleTerrainNormalWS(tp, terrainUV);
    }

    vec3 root = vec3(blade.WorldX, rootY, blade.WorldZ) + terrainNormal * kGrassRootEmbed - originWorld;
    float dist = distance(eyeRel, root);
    if (dist >= kDropMaxDist)
    {
        grassCollapseDrop(v);
        return;
    }
    float distFade = 1.0 - smoothstep(kDropFadeStart, kDropMaxDist, dist);

    float r = GrassUnpackRand(blade.RandAndCoverage);
    int slot = int(aBead.w + 0.5);
    float slotSalt = float(slot) * 19.73;
    float presenceRoll = hash11(r * 41.3 + slotSalt + 3.1);
    float presenceThresh = (slot == 1) ? 0.55 : 0.30;
    float slotPresence = smoothstep(0.0, 0.25, wetness - presenceRoll * presenceThresh);
    if (slotPresence <= 0.001)
    {
        grassCollapseDrop(v);
        return;
    }

    uint shape = blade.BladeShape;
    vec3 sideDir = tangentPlaneDir(vec3(cos(blade.Yaw), 0.0, sin(blade.Yaw)), terrainNormal);
    GrassBladeWind bladeWind = grassBladeWinds[instanceIdx];

    float bladeHeight = max(0.0, blade.BladeHeight);
    float bladeWidth = max(0.0, blade.BladeWidth);
    float minWidthScale = GrassMinWidthScaleFromFlags(blade.Flags);
    float minWidth = 0.5 * bladeWidth * minWidthScale;
    float bladeLean = mix(0.96, 1.04, hash11(r + blade.Yaw * 0.37));
    vec2 leanVec = bladeWind.Lean;
    float leanMag = length(leanVec);

    float tilt = tp.GrassBladeTilt * mix(0.6, 1.4, GrassBladeShapeTiltRand(shape));
    float bendShape = tp.GrassBladeBend * mix(0.6, 1.4, GrassBladeShapeBendRand(shape));
    float twistSigned = GrassBladeShapeTwistSigned(shape);
    float twistRadians = tp.GrassBladeTwist * 6.28318530718 * (twistSigned < 0.0 ? -1.0 : 1.0)
        * (0.5 + abs(twistSigned));
    vec3 faceDir = cross(sideDir, terrainNormal);
    vec2 shapeLean = faceDir.xz * (kGrassLeanJitter * GrassBladeShapeJitterSign(shape));
    if (tp.GrassClumpSize > 0.0)
    {
        float distanceCells = GrassBladeShapeDistanceCells(shape);
        float fanTurn = GrassBladeShapeFanTurn(shape) * 6.28318530718;
        float fanAngle = tp.GrassTuftFan * distanceCells;
        shapeLean += vec2(cos(fanTurn), sin(fanTurn)) * fanAngle;
        tilt += fanAngle;
    }
    vec2 planeVec = shapeLean + leanVec;
    float planeLen = length(planeVec);
    vec2 leanDir2 = planeLen > 0.0001 ? planeVec / planeLen : GrassBladeWindRestDir(bladeWind);
    vec3 bendDir = tangentPlaneDir(vec3(leanDir2.x, 0.0, leanDir2.y), terrainNormal);
    float bend = min(bendShape + leanMag * bladeLean, 1.15);
    tilt = GrassBladeCappedTilt(min(tilt, kGrassMaxBladeTilt), bend);

    float h0 = hash11(r * 13.7 + slotSalt + 1.3);
    float h1 = hash11(r * 23.1 + slotSalt + 5.7);
    float h2 = hash11(r * 37.9 + slotSalt + 2.1);

    float isPendant = (slot == 1) ? 1.0 : 0.0;
    bool atTip = (slot == 1) && (h0 > 0.52);
    float time = GrassDraw.AnimationTimeSeconds;
    float creep = 0.0;
    float tBead = 0.0;
    if (slot == 1)
    {
        tBead = atTip ? 0.985 : mix(0.45, 0.85, h0);
    }
    else
    {
        float period0 = mix(5.5, 11.0, hash11(r * 47.3 + 2.1));
        creep = fract(time / period0 + hash11(r * 29.7 + 1.1));
        tBead = clamp(mix(0.30, 0.86, h0) - 0.16 * wetness * smoothstep(0.35, 1.0, creep), 0.12, 0.94);
    }
    float sideFrac = (slot == 1) ? (atTip ? 0.0 : (h1 < 0.5 ? -1.0 : 1.0)) : ((h1 - 0.5) * 1.15);

    float halfWidth = GrassBladeHalfWidth(bladeWidth, bladeHeight, tp.GrassBladeTaperStart, tBead);
    GrassBladeFloor pixelFloor;
    pixelFloor.MinHalfWidth = minWidth;
    pixelFloor.MaxExpansion = kGrassMaxWidthExpansion;
    pixelFloor.RootPixels = minWidthScale > 0.0 ? kGrassMinPixelWidth / minWidthScale : 0.0;
    pixelFloor.CameraPos = eyeRel;

    GrassBladeVertex bvCenter = GrassBuildBladeVertex(root, terrainNormal, bendDir, sideDir, tilt,
                                                     bend, twistRadians, tBead, bladeHeight,
                                                     sideFrac, halfWidth, pixelFloor);
    GrassBladeVertex bvEdgePos = GrassBuildBladeVertex(root, terrainNormal, bendDir, sideDir, tilt,
                                                      bend, twistRadians, tBead, bladeHeight,
                                                      1.0, halfWidth, pixelFloor);
    GrassBladeVertex bvEdgeNeg = GrassBuildBladeVertex(root, terrainNormal, bendDir, sideDir, tilt,
                                                      bend, twistRadians, tBead, bladeHeight,
                                                      -1.0, halfWidth, pixelFloor);
    vec3 across = bvEdgePos.Position - bvEdgeNeg.Position;
    float acrossLenSq = dot(across, across);
    vec3 acrossDir = acrossLenSq > 1e-10 ? across * inversesqrt(acrossLenSq) : sideDir;
    vec3 spineDir = normalize(bvCenter.Tangent);
    vec3 faceN = normalize(cross(acrossDir, spineDir));
    vec3 toEye = eyeRel - bvCenter.Position;
    if (dot(faceN, toEye) < 0.0)
        faceN = -faceN;
    vec3 basisRight = normalize(cross(spineDir, faceN));

    float dropScale = clamp(GrassDraw.DropScale, 0.35, 2.2);
    float baseRadius = mix(0.0020, 0.0044, h2) * dropScale;
    if (slot == 1)
        baseRadius *= 1.18;
    float radius = min(baseRadius, max(0.0022, halfWidth * (slot == 1 ? 0.62 : 0.42)))
                 * distFade * slotPresence;

    vec3 unitP = normalize(aBead.xyz);
    vec3 worldCenter;
    vec3 worldOffset;
    vec3 beadNormal;
    float outRadius = radius;
    if (slot == 1)
    {
        // Continuous upstream AllWeatherJS lifecycle (src/runoff.js + demo/woodland/sprig.js):
        // hang & swell on edge/tip (stretch 1.27 -> 1.88), detach seamlessly without snap,
        // free-fall under gravity g = 9.81 m/s^2 with wind drift & velocity stretch, reset at ground.
        float period = mix(2.0, 4.6, hash11(r * 59.3 + 4.7)) / mix(0.65, 1.45, wetness);
        float phase0 = hash11(r * 73.1 + 8.9);
        float cycle = fract(time / period + phase0);
        float wobble = sin(time * 2.8 + r * 31.0) * 0.08 * bladeWind.Gate;
        vec3 hangOut = atTip ? spineDir * 0.38 : acrossDir * (sideFrac * 0.38);

        if (cycle < 0.72)
        {
            float hang01 = cycle / 0.72;
            float grow = smoothstep(0.0, 0.12, hang01) * mix(0.40, 1.0, pow(hang01, 0.75));
            float stretch = 1.27 + 0.61 * smoothstep(0.45, 1.0, hang01);
            float rCur = radius * grow;
            float eqR = rCur / pow(stretch, 1.0 / 3.0);
            worldCenter = bvCenter.Position + hangOut * rCur + vec3(wobble * rCur, 0.14 * rCur - eqR * stretch, 0.0);
            float taper = mix(0.42, 1.0, smoothstep(1.0, -0.35, unitP.y));
            worldOffset = vec3(unitP.x * taper, unitP.y * stretch, unitP.z * taper) * eqR;
            beadNormal = normalize(vec3(unitP.x / max(taper, 0.2), unitP.y / stretch, unitP.z / max(taper, 0.2)));
            outRadius = rCur;
        }
        else
        {
            float tFall = (cycle - 0.72) * period;
            float eqR0 = radius / pow(1.88, 1.0 / 3.0);
            vec3 releasePos = bvCenter.Position + hangOut * radius + vec3(wobble * radius, 0.14 * radius - eqR0 * 1.88, 0.0);
            vec2 windDrift = bladeWind.Lean * 0.75;
            vec3 vel = vec3(windDrift.x, -0.18 - 9.81 * tFall, windDrift.y);
            vec3 fallDisp = vec3(windDrift.x * tFall, -0.18 * tFall - 0.5 * 9.81 * tFall * tFall, windDrift.y * tFall);
            worldCenter = releasePos + fallDisp;
            if (worldCenter.y <= root.y + 0.015)
            {
                grassCollapseDrop(v);
                return;
            }
            float tail = clamp(1.0 - tFall / 0.045, 0.0, 1.0);
            float speed = length(vel);
            float stretch = 1.0 + min(1.1, 0.08 * speed * speed) + 0.88 * tail;
            float eqR = radius / pow(stretch, 1.0 / 3.0);
            vec3 fallUp = normalize(-vel);
            vec3 fRight = normalize(cross(abs(fallUp.x) < 0.9 ? vec3(1.0, 0.0, 0.0) : vec3(0.0, 0.0, 1.0), fallUp));
            vec3 fFwd = cross(fallUp, fRight);
            float neck = mix(1.0, mix(0.42, 1.0, smoothstep(1.0, -0.35, unitP.y)), tail);
            vec3 localOff = vec3(unitP.x * neck, unitP.y * stretch, unitP.z * neck);
            worldOffset = (fRight * localOff.x + fallUp * localOff.y + fFwd * localOff.z) * eqR;
            vec3 localN = normalize(vec3(unitP.x / max(neck, 0.2), unitP.y / stretch, unitP.z / max(neck, 0.2)));
            beadNormal = normalize(fRight * localN.x + fallUp * localN.y + fFwd * localN.z);
            outRadius = radius;
        }
    }
    else
    {
        // Sessile 3D bead lifted 0.58 * radius off the blade face with slow gravity creep & swell.
        float rCur = radius * mix(0.65, 1.0, smoothstep(0.0, 0.25, creep)) * (1.0 - smoothstep(0.92, 1.0, creep));
        worldCenter = bvCenter.Position + faceN * (0.58 * rCur);
        worldOffset = (basisRight * unitP.x + spineDir * unitP.y + faceN * (unitP.z * 0.85)) * rCur;
        beadNormal = normalize(basisRight * unitP.x + spineDir * unitP.y + faceN * (unitP.z / 0.85));
        outRadius = rCur;
    }

    vec3 rootCol = grassDropColorFromArgb(tp.GrassRootColor);
    vec3 tipCol = grassDropColorFromArgb(tp.GrassTipColor);
    vec3 leafCol = mix(rootCol, tipCol, smoothstep(0.0, 1.0, tBead))
                 * max(tp.GrassBrightness, 0.25)
                 * mix(1.0, 0.79, wetness * tp.WetDarkening);

    v.position = worldCenter + worldOffset + originWorld;
    v.normal = beadNormal;
    v.uv0 = vec2(unitP.x * 0.5 + 0.5, unitP.y * 0.5 + 0.5);
    v.custom0 = vec4(max(leafCol, vec3(0.0)), outRadius);
}
