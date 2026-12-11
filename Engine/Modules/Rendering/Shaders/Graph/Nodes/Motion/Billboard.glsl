// @category Motion
// @version 1

// @sgnode Billboard
// @display "Billboard"
// @param position "Position" hint=position
// @out out "Position"
// @stage vertex
vec3 SG_Billboard(vec3 position, InstanceData inst)
{
    mat3 basis = mat3(inst.modelMatrix);
    vec3 cameraRightWS = normalize(vec3(Cam.uVRel[0][0], Cam.uVRel[1][0], Cam.uVRel[2][0]));
    vec3 cameraUpWS = normalize(vec3(Cam.uVRel[0][1], Cam.uVRel[1][1], Cam.uVRel[2][1]));
    vec3 offsetWS = cameraRightWS * (position.x * length(basis[0])) +
                    cameraUpWS * (position.y * length(basis[1]));
    // Transform an offset: the card's translation belongs to the vertex adapter.
    if (determinant(basis) == 0.0)
        return position;
    return inverse(basis) * offsetWS;
}
