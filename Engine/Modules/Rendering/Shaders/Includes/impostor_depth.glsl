// The generated card streams use UV0. Locations 8..10 carry the object axes in
// render-space metres per sphere radius. Separate vectors also fit the compatibility profile.
#ifdef GE_STAGE_VERTEX
flat layout(location = 8) out vec3 vCardAxisX;
flat layout(location = 9) out vec3 vCardAxisY;
flat layout(location = 10) out vec3 vCardAxisZ;

void GE_SetImpostorDepthFrame(mat3 linear, float radius)
{
    vCardAxisX = linear[0] * radius;
    vCardAxisY = linear[1] * radius;
    vCardAxisZ = linear[2] * radius;
}
#else
flat layout(location = 8) in vec3 vCardAxisX;
flat layout(location = 9) in vec3 vCardAxisY;
flat layout(location = 10) in vec3 vCardAxisZ;

#ifndef GE_CAMERA_RELATIVE_GLSL
layout(set = 0, binding = 5) uniform CameraUBO {
#include "camera_ubo_fields.glsl"
} Cam;
#include "camera_relative.glsl"
#endif

float GE_ImpostorAttachmentDepth(vec3 cardPositionRel, vec3 offset)
{
    vec3 hitRel = cardPositionRel + mat3(vCardAxisX, vCardAxisY, vCardAxisZ) * offset;
    vec4 clip = GE_ProjectDepthPositionRel(hitRel);
    if (clip.w <= 0.0 || clip.z < 0.0 || clip.z > clip.w)
        discard;
    return clip.z / clip.w;
}

// Direction-only normal matrix (transpose(inverse(linear)), sign-preserving for mirrored scales)
// built from the full 3D card frame so tilted or non-uniformly scaled impostors shade accurately.
mat3 GE_ImpostorNormalMatrix()
{
    mat3 basis = mat3(vCardAxisX, vCardAxisY, vCardAxisZ);
    mat3 cof = mat3(cross(basis[1], basis[2]), cross(basis[2], basis[0]), cross(basis[0], basis[1]));
    float det = dot(basis[0], cof[0]);
    if (abs(det) <= 1e-12)
        return mat3(1.0);
    return cof * (det < 0.0 ? -1.0 : 1.0);
}

// Transforms a world-space unit direction (such as the primary light) into object space for
// full 3D rotated or non-uniformly scaled impostors.
vec3 GE_ImpostorWorldToObjectDirection(vec3 worldDir)
{
    mat3 basis = mat3(vCardAxisX, vCardAxisY, vCardAxisZ);
    mat3 cof = mat3(cross(basis[1], basis[2]), cross(basis[2], basis[0]), cross(basis[0], basis[1]));
    float det = dot(basis[0], cof[0]);
    if (abs(det) <= 1e-12)
        return worldDir;
    float s = det < 0.0 ? -1.0 : 1.0;
    vec3 obj = transpose(cof) * (worldDir * s);
    float len = length(obj);
    return len > 1e-8 ? obj / len : worldDir;
}
#endif
