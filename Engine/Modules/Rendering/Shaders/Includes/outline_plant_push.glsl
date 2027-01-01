// 128 bytes shared with PlantPush. The view and instance split preserves
// the same sector-relative position math as the material vertex adapter.
layout(push_constant) uniform PlantPush
{
    mat4 viewProjection;
    ivec3 originSector;
    uint instanceIndex;
    float cutoff;
    float opacity;
    float motion;
    uint flags; // scene wind, root pin, UV1, preserved alpha coverage
    vec4 windStrength;
    vec4 windParams;
} pc;
