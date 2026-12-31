// Shared task/mesh/compute culling helpers for static meshlets and ClusterLOD.
// Left-handed (+Z forward, +Y up), CCW front face, Reverse-Z [1=near, 0=far].

#ifndef GE_MESHLET_CULL_GLSL
#define GE_MESHLET_CULL_GLSL

const uint GE_MESHLET_FLAG_CULL_BACK = 1u;
const uint GE_MESHLET_FLAG_CULL_FRONT = 2u;

bool GE_UnpackMeshletCone(uint packedCone, out vec3 outwardAxis, out float cutoff)
{
    int cutoffInt = bitfieldExtract(int(packedCone), 24, 8);
    if (cutoffInt >= 127 || cutoffInt < 0)
    {
        outwardAxis = vec3(0.0);
        cutoff = 1.0;
        return false;
    }
    int ax = bitfieldExtract(int(packedCone), 0, 8);
    int ay = bitfieldExtract(int(packedCone), 8, 8);
    int az = bitfieldExtract(int(packedCone), 16, 8);
    outwardAxis = vec3(float(ax), float(ay), float(az)) / 127.0;
    float len = length(outwardAxis);
    if (!(len > 1.0e-5))
    {
        cutoff = 1.0;
        return false;
    }
    outwardAxis /= len;
    cutoff = float(cutoffInt) / 127.0;
    return true;
}

bool GE_ClusterConeCulled(vec3 centerObj, float radiusObj, uint packedCone,
                          mat4 modelMatrix, vec3 cameraPosWS, bool twoSided, bool skinned)
{
    if (twoSided || skinned)
        return false;
    vec3 outwardAxis;
    float cutoff;
    if (!GE_UnpackMeshletCone(packedCone, outwardAxis, cutoff))
        return false;
    mat3 m3 = mat3(modelMatrix);
    float det = determinant(m3);
    if (abs(det) <= 1.0e-12)
        return false;
    vec3 camObj = inverse(m3) * (cameraPosWS - modelMatrix[3].xyz);
    float cullSign = (det >= 0.0) ? 1.0 : -1.0;
    vec3 delta = centerObj - camObj;
    return dot(cullSign * delta, outwardAxis) >= cutoff * length(delta) + radiusObj;
}

bool GE_PrimitiveVisibleClip(vec4 c0, vec4 c1, vec4 c2, uint cullFlags)
{
    if (max(c0.w, max(c1.w, c2.w)) <= 0.0)
        return false;
    // Outcode rejection against Reverse-Z clip volume: x,y in [-w,w], z in [0,w].
    if ((c0.x < -c0.w && c1.x < -c1.w && c2.x < -c2.w) ||
        (c0.x > c0.w && c1.x > c1.w && c2.x > c2.w) ||
        (c0.y < -c0.w && c1.y < -c1.w && c2.y < -c2.w) ||
        (c0.y > c0.w && c1.y > c1.w && c2.y > c2.w) ||
        (c0.z < 0.0 && c1.z < 0.0 && c2.z < 0.0) ||
        (c0.z > c0.w && c1.z > c1.w && c2.z > c2.w))
    {
        return false;
    }
    // Homogeneous 2D clip-space orientation: positive determinant is LH CCW front-facing.
    float det = determinant(mat3(c0.xyw, c1.xyw, c2.xyw));
    if ((cullFlags & GE_MESHLET_FLAG_CULL_BACK) != 0u)
    {
        if (det <= 0.0)
            return false;
    }
    else if ((cullFlags & GE_MESHLET_FLAG_CULL_FRONT) != 0u)
    {
        if (det >= 0.0)
            return false;
    }
    else if (det == 0.0)
    {
        return false;
    }
    return true;
}

#ifdef GE_CAMERA_RELATIVE_GLSL
bool GE_MeshletFrustumVisibleAABB(vec3 lo, vec3 hi, mat4 modelMatrix, ivec3 sector)
{
    if (Cam.uShadowPass.w < 0.0)
        return true;
    mat4 modelRel = modelMatrix;
    modelRel[3].xyz = GE_RelFromSectorLocal(modelMatrix[3].xyz, sector);
    mat4 mvp = Cam.uVPRel * modelRel;
    mat4 t = transpose(mvp);
    vec4 planes[6];
    planes[0] = t[3] + t[0]; // left:   x >= -w
    planes[1] = t[3] - t[0]; // right:  x <=  w
    planes[2] = t[3] + t[1]; // bottom: y >= -w
    planes[3] = t[3] - t[1]; // top:    y <=  w
    planes[4] = t[2];        // far:    z >=  0 (Reverse-Z)
    planes[5] = t[3] - t[2]; // near:   z <=  w (Reverse-Z)
    for (int i = 0; i < 6; ++i)
    {
        vec4 p = planes[i];
        vec3 pv = vec3(p.x >= 0.0 ? hi.x : lo.x,
                       p.y >= 0.0 ? hi.y : lo.y,
                       p.z >= 0.0 ? hi.z : lo.z);
        if (dot(p.xyz, pv) + p.w < 0.0)
            return false;
    }
    return true;
}

bool GE_MeshletConeCulled(vec3 lo, vec3 hi, uint packedCone, mat4 modelMatrix, ivec3 sector, uint cullFlags)
{
    if ((cullFlags & 3u) == 0u || Cam.uShadowPass.w < 0.0)
        return false;
    vec3 outwardAxis;
    float cutoff;
    if (!GE_UnpackMeshletCone(packedCone, outwardAxis, cutoff))
        return false;
    mat3 m3 = mat3(modelMatrix);
    float det = determinant(m3);
    if (abs(det) <= 1.0e-12)
        return false;
    mat3 invM3 = inverse(m3);
    float cullSign = (((cullFlags & GE_MESHLET_FLAG_CULL_BACK) != 0u) ? 1.0 : -1.0) *
                     (det >= 0.0 ? 1.0 : -1.0);
    if (abs(Cam.uP[3][3]) > 0.5)
    {
        // Orthographic (e.g., directional shadow cascades): view-forward axis is row 2 of VRel.
        vec3 viewFwdRel = vec3(Cam.uVRel[0][2], Cam.uVRel[1][2], Cam.uVRel[2][2]);
        vec3 viewDirObj = invM3 * viewFwdRel;
        float len = length(viewDirObj);
        if (len <= 1.0e-8)
            return false;
        return dot(cullSign * (viewDirObj / len), outwardAxis) >= cutoff;
    }
    vec3 camRel = GE_CameraEyeRel();
    vec3 instOriginRel = GE_RelFromSectorLocal(modelMatrix[3].xyz, sector);
    vec3 camObj = invM3 * (camRel - instOriginRel);
    vec3 centerObj = 0.5 * (lo + hi);
    float radiusObj = 0.5 * length(hi - lo);
    vec3 delta = centerObj - camObj;
    return dot(cullSign * delta, outwardAxis) >= cutoff * length(delta) + radiusObj;
}
#endif // GE_CAMERA_RELATIVE_GLSL

#endif // GE_MESHLET_CULL_GLSL
