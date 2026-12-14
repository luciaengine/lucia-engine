// three.js space for shader code that a web page writes: the camera, model and attribute values
// as three.js gives them to its shaders. three.js is right-handed and looks down -Z; its clip depth
// is -1 at the near plane and +1 at the far plane. The engine is left-handed, looks down +Z and uses
// reverse depth from 1 at the near plane to 0 at the far plane. The bridge mirrors X on upload, so
// a three.js value is the engine value mirrored in X.
//
// Positions are relative to the render origin, as in camera_relative.glsl: three.js world space here
// is the engine's render-origin-relative space mirrored in X.
//
// Needs the CameraUBO instance `Cam` and camera_relative.glsl. A vertex stage also needs
// InstanceData (instance_io.glsl), and the vertex adapter fills the per-vertex values
// (ge_ThreeBeginVertex). A fragment stage also needs the ViewParams block (view_params.glsl).

#ifndef GE_THREE_SPACE_GLSL
#define GE_THREE_SPACE_GLSL

const mat4 kGeThreeMirrorX = mat4(-1.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 0.0, 1.0);
const mat3 kGeThreeMirrorX3 = mat3(-1.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 1.0);
// A three.js view space position from an engine view space position: three.js looks down -Z.
const mat4 kGeThreeFlipZ = mat4(1.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 0.0, -1.0, 0.0, 0.0, 0.0, 0.0, 1.0);
// GL clip from engine clip: z_gl = w - 2 z.
const mat4 kGeThreeGlClipFromEngineClip =
    mat4(1.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 0.0, -2.0, 0.0, 0.0, 0.0, 1.0, 1.0);
// The largest finite float: the far plane of an infinite projection.
const float kGeThreeInfiniteFar = 3.402823466e38;

// A three.js position or direction from an engine one, and the reverse.
vec3 GE_ThreeMirror(vec3 v)
{
    return vec3(-v.x, v.y, v.z);
}

// The engine clip position of a three.js (GL) clip position: x, y and w are the same, and the
// depth maps from [-w, w] to the reverse range [w, 0].
vec4 GE_ThreeEngineClip(vec4 glClip)
{
    return vec4(glClip.xy, 0.5 * (glClip.w - glClip.z), glClip.w);
}

// The inverse of a view matrix: a rotation and a translation.
mat4 ge_ThreeRigidInverse(mat4 m)
{
    mat3 rotation = transpose(mat3(m));
    return mat4(vec4(rotation[0], 0.0), vec4(rotation[1], 0.0), vec4(rotation[2], 0.0),
                vec4(-(rotation * m[3].xyz), 1.0));
}

// The engine projection of the pass. Cam.uVPRel is the projection the engine draws with. A directional
// cascade puts its whole light transform there and an identity uVRel, so the projection is uVPRel after
// the inverse of uVRel, and the product of the three.js projection and view is uVPRel in every pass.
mat4 ge_ThreeEngineProjection()
{
    return Cam.uVPRel * ge_ThreeRigidInverse(Cam.uVRel);
}

mat4 ge_ThreeViewMatrix()
{
    return kGeThreeFlipZ * Cam.uVRel * kGeThreeMirrorX;
}

mat4 ge_ThreeProjectionMatrix()
{
    return kGeThreeGlClipFromEngineClip * ge_ThreeEngineProjection() * kGeThreeFlipZ;
}

// The near and far plane distances of the engine projection (reverse depth: z/w is 1 at the near plane
// and 0 at the far plane). An infinite projection has kGeThreeInfiniteFar as its far plane.
vec2 ge_ThreeCameraNearFar()
{
    mat4 projection = ge_ThreeEngineProjection();
    float a = projection[2][2];
    float b = projection[3][2];
    if (projection[3][3] > 0.5)
        return vec2((1.0 - b) / a, -b / a);
    return vec2(b / (1.0 - a), a == 0.0 ? kGeThreeInfiniteFar : -b / a);
}

// The three.js camera values. View space is the camera's: x right, y up, looking down -Z.
#define GE_ThreeViewMatrix ge_ThreeViewMatrix()
#define GE_ThreeProjectionMatrix ge_ThreeProjectionMatrix()
#define GE_ThreeProjectionMatrixInverse inverse(ge_ThreeProjectionMatrix())
#define GE_ThreeCameraWorldMatrix ge_ThreeRigidInverse(ge_ThreeViewMatrix())
#define GE_ThreeCameraNormalMatrix mat3(ge_ThreeViewMatrix())
#define GE_ThreeCameraPosition GE_ThreeMirror(GE_CameraEyeRel())
#define GE_ThreeCameraNear ge_ThreeCameraNearFar().x
#define GE_ThreeCameraFar ge_ThreeCameraNearFar().y
#define GE_ThreeIsOrthographic (ge_ThreeEngineProjection()[3][3] > 0.5)

#ifdef GE_STAGE_FRAGMENT
// gl_FragCoord as three.js reads it: the origin at the bottom left of the view and depth 0 at the near plane.
#define GE_ThreeFragCoord vec4(gl_FragCoord.x, ge_screenSize.y - gl_FragCoord.y, 1.0 - gl_FragCoord.z, gl_FragCoord.w)
#endif

#ifdef GE_STAGE_VERTEX
// The per-vertex values. The vertex adapter sets them before the vertex modifier runs.
mat4 GE_ThreeModelMatrix;
mat3 GE_ThreeModelNormalMatrix;
// The attributes after skinning.
vec3 GE_ThreePosition;
vec3 GE_ThreeNormal;
#ifdef HAS_TANGENT
vec4 GE_ThreeTangent;
#endif
#define GE_ThreeModelMatrixInverse inverse(GE_ThreeModelMatrix)

void ge_ThreeBeginVertex(vec3 localPosition, vec3 localNormal, InstanceData inst)
{
    mat4 model = inst.modelMatrix;
    model[3].xyz = GE_RelFromSectorLocal(model[3].xyz, inst.sector);
    GE_ThreeModelMatrix = kGeThreeMirrorX * model * kGeThreeMirrorX;
    GE_ThreeModelNormalMatrix = kGeThreeMirrorX3 * inst.normalMatrix * kGeThreeMirrorX3;
    GE_ThreePosition = GE_ThreeMirror(localPosition);
    GE_ThreeNormal = GE_ThreeMirror(localNormal);
#ifdef HAS_TANGENT
    // The mirror also reverses the bitangent's handedness.
    GE_ThreeTangent = vec4(GE_ThreeMirror(aTangent.xyz), -aTangent.w);
#endif
}
#endif

#endif // GE_THREE_SPACE_GLSL
