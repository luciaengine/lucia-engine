// World-space interaction capsules for terrain grass: characters, vehicles and moving physics proxies
// bend nearby blades away from the capsule and along its motion. A capsule fades to zero at its radius,
// the accumulated lean is clamped, and the wind pass adds it to the resolved wind without replacing it.
// GE_SHARED_GRASS_INTERACTION_VOLUMES_BEGIN
struct GrassInteractionVolume
{
    vec4 SegmentStartRadius;
    vec4 SegmentEndStrength;
    vec4 DirectionWeight;
};

vec2 GrassAccumulateInteraction(vec2 lean, GrassInteractionVolume v, vec3 position)
{
    float radius = v.SegmentStartRadius.w;
    float strength = v.SegmentEndStrength.w;
    if (radius <= 0.0f || abs(strength) <= 0.0001f) return lean;
    vec3 start = vec3(v.SegmentStartRadius.x, v.SegmentStartRadius.y, v.SegmentStartRadius.z);
    vec3 end = vec3(v.SegmentEndStrength.x, v.SegmentEndStrength.y, v.SegmentEndStrength.z);
    vec3 axis = end - start;
    float axisLengthSq = dot(axis, axis);
    float along = axisLengthSq > 0.0f
        ? clamp(dot(position - start, axis) / axisLengthSq, 0.0f, 1.0f) : 0.0f;
    vec3 delta = position - (start + axis * along);
    float distance = length(delta);
    if (distance >= radius) return lean;
    float radialLength = sqrt(delta.x * delta.x + delta.z * delta.z);
    vec2 radialDir = radialLength > 0.0001f
        ? vec2(delta.x / radialLength, delta.z / radialLength) : vec2(0.0f, 0.0f);
    vec2 motion = vec2(v.DirectionWeight.x, v.DirectionWeight.z);
    float motionLength = length(motion);
    vec2 motionDir = motionLength > 0.0001f ? motion / motionLength : vec2(0.0f, 0.0f);
    float share = clamp(v.DirectionWeight.w, 0.0f, 1.0f);
    vec2 direction = radialDir * (1.0f - share) + motionDir * share;
    float directionLength = length(direction);
    if (directionLength <= 0.0001f) return lean;
    float weight = 1.0f - smoothstep(0.0f, radius, distance);
    return lean + (direction / directionLength) * (strength * weight);
}

const float kGrassMaxInteractionLean = 1.25f;

vec2 GrassClampInteractionLean(vec2 lean)
{
    float len = length(lean);
    if (len <= kGrassMaxInteractionLean) return lean;
    return lean * (kGrassMaxInteractionLean / len);
}
// GE_SHARED_GRASS_INTERACTION_VOLUMES_END

// The includer defines the set and the binding (terrain_grass_wind.comp).
layout(std430, set = GRASS_INTERACTION_VOLUMES_SET, binding = GRASS_INTERACTION_VOLUMES_BINDING) readonly buffer GrassInteractionVolumes
{
    GrassInteractionVolume grassInteractionVolumes[];
};

// GE_SHARED_GRASS_INTERACTION_APPLY_BEGIN
vec2 GrassResolveInteractionLean(vec3 position)
{
    vec2 lean = vec2(0.0f, 0.0f);
    for (int i = 0; i < grassInteractionVolumes.length(); ++i)
        lean = GrassAccumulateInteraction(lean, grassInteractionVolumes[i], position);
    return GrassClampInteractionLean(lean);
}
// GE_SHARED_GRASS_INTERACTION_APPLY_END
