#version 450

layout(location = 0) in vec3 aPosition;
layout(location = 1) in vec3 aNormal;
layout(location = 2) in vec2 aDecalUV;

layout(std140, set = 0, binding = 1) uniform MeshDecalProjection
{
    mat4 viewProjection;
    mat4 model;
    vec4 tint;
    vec4 uvTransform;
    vec4 edgeFeatherAngle;
    vec4 maskOptions;
    uvec4 palette;
    vec4 decalAxis;
} projector;

layout(location = 0) out vec3 vWorldNormal;
layout(location = 1) out vec2 vDecalUV;

void main()
{
    vec4 worldPosition = projector.model * vec4(aPosition, 1.0);
    gl_Position = projector.viewProjection * worldPosition;
    vWorldNormal = mat3(projector.model) * aNormal;
    vDecalUV = aDecalUV;
}
