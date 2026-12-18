// IES LM-63 photometric profile table, set 0 binding 81.
// Layout: uvec4 header (profile count, vertical samples, horizontal samples, reserved)
// followed by float normalized candela tables, vertical rows over gamma 0..180 and
// horizontal columns over beta 0..360 (periodic). Mirrored by IesProfile.h and LightUploadNode.
#ifndef GE_LIGHT_PROFILE_SAMPLING_GLSL
#define GE_LIGHT_PROFILE_SAMPLING_GLSL

layout(set = 0, binding = 81, std430) readonly buffer LightProfiles
{
    uvec4 ge_lightProfileHeader;
    float ge_lightProfileSamples[];
};

bool GE_HasLightProfile(int slot)
{
    return slot >= 0 && uint(slot) < ge_lightProfileHeader.x;
}

// Normalized candela multiplier for a light-local direction (+Z forward), or 1 when the slot is absent.
float GE_SampleLightProfile(int slot, vec3 localDirection)
{
    if (!GE_HasLightProfile(slot))
        return 1.0;
    float lengthSquared = dot(localDirection, localDirection);
    if (lengthSquared <= 0.0)
        return 1.0;
    vec3 direction = localDirection * inversesqrt(lengthSquared);
    float gamma = acos(clamp(direction.z, -1.0, 1.0));
    float beta = 0.0;
    if (dot(direction.xy, direction.xy) > 1e-12)
    {
        beta = atan(direction.y, direction.x);
        if (beta < 0.0)
            beta += 6.28318530718;
    }
    uint verticalSamples = ge_lightProfileHeader.y;
    uint horizontalSamples = ge_lightProfileHeader.z;
    if (verticalSamples < 2u || horizontalSamples < 2u)
        return 1.0;

    float vertical = gamma / 3.14159265359 * float(verticalSamples - 1u);
    float horizontal = beta / 6.28318530718 * float(horizontalSamples);
    uint v0 = min(uint(vertical), verticalSamples - 2u);
    uint v1 = v0 + 1u;
    float vt = clamp(vertical - float(v0), 0.0, 1.0);
    uint h0 = uint(horizontal) % horizontalSamples;
    uint h1 = (h0 + 1u) % horizontalSamples;
    float ht = horizontal - floor(horizontal);

    // The unsized array starts after ge_lightProfileHeader. Its first sample is index zero.
    uint base = uint(slot) * verticalSamples * horizontalSamples;
    float c00 = ge_lightProfileSamples[base + v0 * horizontalSamples + h0];
    float c01 = ge_lightProfileSamples[base + v0 * horizontalSamples + h1];
    float c10 = ge_lightProfileSamples[base + v1 * horizontalSamples + h0];
    float c11 = ge_lightProfileSamples[base + v1 * horizontalSamples + h1];
    float low = mix(c00, c01, ht);
    float high = mix(c10, c11, ht);
    return clamp(mix(low, high, vt), 0.0, 1.0);
}

#endif
