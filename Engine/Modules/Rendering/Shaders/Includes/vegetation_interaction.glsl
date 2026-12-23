// World-space interactive vegetation push and spring-back response for mesh foliage, shrubs,
// ferns, and trees. Reads the packed capsule array from LightUBO (set 0, binding 6) when
// GE_SCENE_WEATHER is defined; compiles to zero-cost no-ops otherwise.
#ifndef GE_VEGETATION_INTERACTION_GLSL
#define GE_VEGETATION_INTERACTION_GLSL

struct GE_VegetationPush
{
    vec2 leanXZ;
    float crush;
};

#ifdef GE_SCENE_WEATHER

const int kGE_MaxForwardVegetationInteractions = 24;
const float kGE_MaxVegetationInteractionLean = 1.25;

bool GE_HasVegetationInteractions()
{
    return Light.uVegetationInteractionCount.x >= 0.5;
}

GE_VegetationPush GE_ResolveVegetationPush(vec3 worldPos)
{
    GE_VegetationPush result;
    result.leanXZ = vec2(0.0);
    result.crush = 0.0;

    int count = clamp(int(Light.uVegetationInteractionCount.x + 0.5), 0, kGE_MaxForwardVegetationInteractions);
    for (int i = 0; i < count; ++i)
    {
        int base = i * 3;
        vec4 segStartRadius = Light.uVegetationInteractions[base];
        vec4 segEndStrength = Light.uVegetationInteractions[base + 1];
        vec4 dirWeight = Light.uVegetationInteractions[base + 2];

        float radius = segStartRadius.w;
        float strength = segEndStrength.w;
        if (radius <= 0.0 || abs(strength) <= 0.0001)
            continue;

        vec3 start = segStartRadius.xyz;
        vec3 end = segEndStrength.xyz;
        vec3 axis = end - start;
        float axisLengthSq = dot(axis, axis);
        float along = axisLengthSq > 0.0
            ? clamp(dot(worldPos - start, axis) / axisLengthSq, 0.0, 1.0)
            : 0.0;
        vec3 delta = worldPos - (start + axis * along);
        float dist = length(delta);
        if (dist >= radius)
            continue;

        float radialLen = sqrt(delta.x * delta.x + delta.z * delta.z);
        vec2 radialDir = radialLen > 0.0001 ? vec2(delta.x / radialLen, delta.z / radialLen) : vec2(0.0);
        vec2 motion = vec2(dirWeight.x, dirWeight.z);
        float motionLen = length(motion);
        vec2 motionDir = motionLen > 0.0001 ? motion / motionLen : vec2(0.0);
        float share = clamp(dirWeight.w, 0.0, 1.0);
        vec2 dir = radialDir * (1.0 - share) + motionDir * share;
        float dirLen = length(dir);
        if (dirLen <= 0.0001)
            continue;

        float weight = 1.0 - smoothstep(0.0, radius, dist);
        result.leanXZ += (dir / dirLen) * (strength * weight);
        result.crush = clamp(result.crush + max(strength, 0.0) * max(dirWeight.y, 0.0) * weight * weight, 0.0, 1.0);
    }

    float len = length(result.leanXZ);
    if (len > kGE_MaxVegetationInteractionLean)
        result.leanXZ *= kGE_MaxVegetationInteractionLean / len;
    return result;
}

vec3 GE_VegRotateVec(vec3 v, vec3 axis, float s, float c)
{
    return v * c + cross(axis, v) * s + axis * (dot(axis, v) * (1.0 - c));
}

vec3 GE_ApplyVegetationPushFrame(vec3 localPos, InstanceData inst, vec2 baseAndHeight,
                                 float bendScale, inout mat3 frameRot)
{
    if (bendScale <= 0.0 || !GE_HasVegetationInteractions())
        return localPos;

    float heightAboveBase = max(localPos.y - baseAndHeight.x, 0.0);
    float h = clamp(heightAboveBase / max(baseAndHeight.y, 0.001), 0.0, 1.0);
    if (h <= 0.0)
        return localPos;

    vec3 worldOrigin = vec3(inst.sector) * GE_SECTOR_SIZE;
    vec3 rootWS = worldOrigin + inst.modelMatrix[3].xyz;
    vec3 vertWS = worldOrigin + (inst.modelMatrix * vec4(localPos, 1.0)).xyz;
    GE_VegetationPush push = GE_ResolveVegetationPush(mix(rootWS, vertWS, 0.65));

    float pushLen = length(push.leanXZ);
    if (pushLen <= 0.0001 && push.crush <= 0.0001)
        return localPos;

    vec3 worldLean = vec3(push.leanXZ.x, 0.0, push.leanXZ.y);
    vec2 localLean = vec2(dot(worldLean, normalize(inst.modelMatrix[0].xyz)),
                          dot(worldLean, normalize(inst.modelMatrix[2].xyz)));
    float leanMag = length(localLean);
    float theta = min(leanMag * bendScale * pow(h, 1.25), 1.32);
    vec2 bendDir2 = leanMag > 0.0001 ? localLean / leanMag : vec2(0.0);

    float sinTheta = sin(theta);
    float cosTheta = cos(theta);
    vec3 horiz = vec3(bendDir2.x, 0.0, bendDir2.y) * (sinTheta * heightAboveBase);
    float droop = -((1.0 - cosTheta) * heightAboveBase + push.crush * 0.25 * heightAboveBase * h);

    if (theta > 0.001 && leanMag > 0.0001)
    {
        // axis = cross(up, bendDir) tilts +Y toward +bendDir.
        vec3 axis = vec3(bendDir2.y, 0.0, -bendDir2.x);
        frameRot = mat3(GE_VegRotateVec(frameRot[0], axis, sinTheta, cosTheta),
                        GE_VegRotateVec(frameRot[1], axis, sinTheta, cosTheta),
                        GE_VegRotateVec(frameRot[2], axis, sinTheta, cosTheta));
    }

    return localPos + horiz + vec3(0.0, droop, 0.0);
}

vec3 GE_ApplyVegetationPush(vec3 localPos, InstanceData inst, vec2 baseAndHeight, float bendScale)
{
    mat3 unusedRot = mat3(1.0);
    return GE_ApplyVegetationPushFrame(localPos, inst, baseAndHeight, bendScale, unusedRot);
}

#else

bool GE_HasVegetationInteractions()
{
    return false;
}

vec3 GE_ApplyVegetationPushFrame(vec3 localPos, InstanceData inst, vec2 baseAndHeight,
                                 float bendScale, inout mat3 frameRot)
{
    return localPos;
}

vec3 GE_ApplyVegetationPush(vec3 localPos, InstanceData inst, vec2 baseAndHeight, float bendScale)
{
    return localPos;
}

#endif // GE_SCENE_WEATHER

#endif // GE_VEGETATION_INTERACTION_GLSL
