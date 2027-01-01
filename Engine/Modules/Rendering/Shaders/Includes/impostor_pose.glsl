// The viewer of the pass relative to the render origin: xyz a point (w = 1) or a direction
// toward the viewer (w = 0).
vec4 GE_ImpostorViewer(mat4 m)
{
    vec4 row0 = vec4(m[0][0], m[1][0], m[2][0], m[3][0]);
    vec4 row1 = vec4(m[0][1], m[1][1], m[2][1], m[3][1]);
    vec4 row2 = vec4(m[0][2], m[1][2], m[2][2], m[3][2]);
    vec4 row3 = vec4(m[0][3], m[1][3], m[2][3], m[3][3]);
    if (dot(abs(row3.xyz), vec3(1.0)) < 1e-9)
    {
        // Orthographic. Reverse-Z: depth grows toward the viewer.
        return vec4(normalize(row2.xyz), 0.0);
    }
    // Perspective: the eye is the point with clip x = y = w = 0.
    mat3 rows = transpose(mat3(row0.xyz, row1.xyz, row3.xyz));
    return vec4(inverse(rows) * -vec3(row0.w, row1.w, row3.w), 1.0);
}

// The front plane depends on the viewer and the full instance basis.
vec4 GE_ImpostorPose(InstanceData inst, ivec3 originSector, vec4 bounds, vec4 atlas,
                     vec4 viewer, bool frontPlane, out vec2 plane)
{
    vec3 axisX = normalize(inst.modelMatrix[0].xyz);
    vec3 axisY = normalize(inst.modelMatrix[1].xyz);
    vec3 axisZ = normalize(inst.modelMatrix[2].xyz);
    vec3 centerRel = vec3(inst.sector - originSector) * GE_SECTOR_SIZE
                     + (inst.modelMatrix * vec4(bounds.xyz, 1.0)).xyz;
    vec3 toViewer = GE_ImpostorTowardViewer(viewer, centerRel);
    vec3 local = vec3(dot(toViewer, axisX), dot(toViewer, axisY), dot(toViewer, axisZ));
    float localLength = length(local);
    local = localLength > 1e-6 ? local / localLength : vec3(0.0, 1.0, 0.0);
    vec2 code = atlas.y < 0.5 ? GE_HemiOctEncode(local) : GE_OctEncode(local);
    vec3 viewDir = GE_ImpostorDecode(code, atlas);
    float frontShift = 0.0;
    float planeScale = 1.0;
    if (frontPlane)
    {
        if (viewer.w < 0.5)
        {
            frontShift = 1.0;
        }
        else
        {
            float lenX = max(length(inst.modelMatrix[0].xyz), 1e-6);
            float lenY = max(length(inst.modelMatrix[1].xyz), 1e-6);
            float lenZ = max(length(inst.modelMatrix[2].xyz), 1e-6);
            vec3 toViewerObj = vec3(dot(toViewer, axisX) / lenX, dot(toViewer, axisY) / lenY,
                                    dot(toViewer, axisZ) / lenZ) / max(bounds.w, 1e-6);
            float distRadii = dot(toViewerObj, viewDir);
            if (distRadii > 1.25)
            {
                frontShift = 1.0;
                planeScale = (distRadii - frontShift) / distRadii;
            }
        }
    }
    plane = vec2(frontShift, planeScale);
    float yawLength = max(length(vec2(axisX.x, axisX.z)), 1e-6);
    return vec4(code, axisX.x / yawLength, -axisX.z / yawLength);
}
