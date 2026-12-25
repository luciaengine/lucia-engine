struct HairStrandVertexGPU
{
    vec4 positionInvMass;
    vec4 prevPositionRestLen;
    vec4 velocityThickness;
    vec4 tangentAndCoord;
};

struct HairStrandHeaderGPU
{
    uint firstVertex;
    uint vertexCount;
    uint materialIndex;
    uint flags;
};

struct HairMaterialParamsGPU
{
    vec4 baseColorAlpha;
    vec4 absorptionAndRoughnessM;  // xyz = melanin absorption, w = longitudinal beta_M
    vec4 azimuthalTiltIorScatter;  // x = beta_N, y = cuticleTilt, z = ior, w = dualScatterWeight
    vec4 sunColorAndIntensity;
    vec4 wetnessParams;  // x = wetness, y = wet beta_M, z = water film IOR, w = clump darkening
};

layout(set = 0, binding = 0, std140) uniform ShadeParamsBlock
{
    mat4 uViewProj;
    vec4 uCameraPosAndNear;    // xyz = cameraPos, w = nearPlane
    vec4 uSunDirAndIntensity;  // xyz = sunDir, w = intensity
    vec4 uAmbientAndFlags;     // rgb = ambientColor, w = hasDepth
    vec4 uOpacityBounds;       // xyz = center, w = inverse diameter, zero disables shadows
    uvec4 uViewportAndCounts;  // x = width, y = height, z = strandCount, w = materialCount
};

layout(std430, set = 0, binding = 3) readonly buffer HeadersBlock
{
    HairStrandHeaderGPU headers[];
} uHeaders;
layout(std430, set = 0, binding = 4) readonly buffer VerticesBlock
{
    HairStrandVertexGPU vertices[];
} uVertices;
layout(std430, set = 0, binding = 5) readonly buffer MaterialsBlock
{
    HairMaterialParamsGPU materials[];
} uMaterials;

// Orthographic light coordinates. Depth increases away from the sun.
vec3 HairLightCoordinates(vec3 position)
{
    vec3 light = normalize(uSunDirAndIntensity.xyz + vec3(0.0, 1e-5, 0.0));
    vec3 axis = abs(light.y) < 0.99 ? vec3(0, 1, 0) : vec3(1, 0, 0);
    vec3 right = normalize(cross(axis, light));
    vec3 offset = (position - uOpacityBounds.xyz) * uOpacityBounds.w;
    return vec3(dot(offset, right), dot(offset, cross(light, right)), -dot(offset, light)) + 0.5;
}
