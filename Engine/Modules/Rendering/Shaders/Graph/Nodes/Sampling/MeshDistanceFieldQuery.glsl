// Cubic field with one XY slice per horizontal tile. RG stores signed distance
// biased into [0, 1] as the high and low bytes of an unsigned 16-bit value.
float GE_MeshFieldDistance(GE_FIELD_TEXTURE field, vec3 coordinate, int size, float extent)
{
    vec3 voxel = clamp(coordinate, 0.0, 1.0) * float(size - 1);
    float slice = floor(voxel.z);
    vec2 uv = (voxel.xy + 0.5) / float(size);
    uv.x = (uv.x + slice) / float(size);
    vec2 next = uv + vec2(slice < float(size - 1) ? 1.0 / float(size) : 0.0, 0.0);
    vec2 packedDistance = mix(textureLod(field, uv, 0.0).rg,
                              textureLod(field, next, 0.0).rg, fract(voxel.z));
    return (dot(packedDistance, vec2(256.0, 1.0) / 257.0) * 2.0 - 1.0) * extent;
}

void GE_ReadMeshField(GE_FIELD_TEXTURE field, vec3 p, float extent,
                      out float distanceValue, out vec3 gradient, out float valid)
{
    ivec2 dims = textureSize(field, 0);
    distanceValue = 1e6;
    gradient = vec3(0, 0, 1);
    valid = 0.0;
    if (extent <= 0.0 || dims.y < 3 || dims.x / dims.y != dims.y ||
        dims.x % dims.y != 0 || !GE_MeshFieldContains(p))
        return;

    valid = 1.0;
    distanceValue = GE_MeshFieldDistance(field, p, dims.y, extent);
    vec3 stepSize = vec3(1.0 / float(dims.y - 1), 0, 0);
    vec3 slope;
    for (int axis = 0; axis < 3; ++axis)
    {
        vec3 lo = max(p - stepSize, vec3(0));
        vec3 hi = min(p + stepSize, vec3(1));
        slope[axis] = (GE_MeshFieldDistance(field, hi, dims.y, extent) -
                       GE_MeshFieldDistance(field, lo, dims.y, extent)) / (hi[axis] - lo[axis]);
        stepSize = stepSize.zxy;
    }
    if (dot(slope, slope) > 0.0)
        gradient = normalize(slope);
}

float GE_MeshFieldTrace(GE_FIELD_TEXTURE field, vec3 p, vec3 normal, float extent,
                        float radius, bool thickness)
{
    ivec2 dims = textureSize(field, 0);
    float neutral = thickness ? 0.0 : 1.0;
    if (extent <= 0.0 || radius <= 0.0 || dims.y < 3 || dims.x / dims.y != dims.y ||
        dims.x % dims.y != 0 || !GE_MeshFieldContains(p) || dot(normal, normal) < 1e-10)
        return neutral;

    vec3 direction = normalize(normal) * (thickness ? -1.0 : 1.0);
    float halfVoxel = extent * 0.5 / float(dims.y - 1);
    float travel = min(halfVoxel, radius);
    float visibility = 1.0;
    float previousTravel = 0.0;
    float previousDistance = 0.0;
    for (int i = 0; i < 32; ++i)
    {
        vec3 samplePosition = p + direction * (travel / extent);
        if (!GE_MeshFieldContains(samplePosition))
            break;
        float d = GE_MeshFieldDistance(field, samplePosition, dims.y, extent);
        if (thickness && d >= 0.0)
        {
            if (i == 0)
                return 0.0;
            return mix(previousTravel, travel, -previousDistance / (d - previousDistance));
        }
        visibility = min(visibility, clamp(d / max(0.5 * travel, halfVoxel), 0.0, 1.0));
        if (travel >= radius)
            return thickness ? radius : visibility;
        previousTravel = travel;
        previousDistance = d;
        travel = min(travel + max(abs(d), halfVoxel), radius);
    }
    return thickness ? 0.0 : visibility;
}
