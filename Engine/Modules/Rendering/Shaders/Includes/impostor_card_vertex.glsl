#include "impostor_silhouette.glsl"
#include "impostor_depth.glsl"

#define GE_VERTEX_MODIFIER_INSTANCE 1
#define GE_VERTEX_MODIFIER_UV0 1

vec2 ge_ImpostorCardUv;
vec2 ge_ImpostorFrontPlane = vec2(0.0, 1.0);
vec2 ModifiedVertexUv0() { return ge_ImpostorCardUv; }

#include "impostor_pose.glsl"

void ModifyInstance(inout InstanceData inst)
{
    vec4 viewer;
    if (Cam.uShadowPass.w < 0.0)
    {
        // Dual-paraboloid face: the eye is the origin of the rebased view.
        mat3 rotation = mat3(Cam.uVRel);
        viewer = vec4(-(transpose(rotation) * Cam.uVRel[3].xyz), 1.0);
    }
    else
        viewer = GE_ImpostorViewer(Cam.uVPRel);
    inst.custom0 = GE_ImpostorPose(inst, Cam.uRenderOriginSector.xyz, Props.impostorBounds,
                                  Props.impostorAtlas, viewer, Cam.uShadowPass.w >= 0.0, ge_ImpostorFrontPlane);
    GE_SetImpostorDepthFrame(mat3(inst.modelMatrix), Props.impostorBounds.w,
                             ge_ImpostorFrontPlane.x, ge_ImpostorFrontPlane.y);
}

vec3 ModifyVertex(vec3 position, InstanceData inst)
{
    vec3 viewDir = GE_ImpostorDecode(inst.custom0.xy, Props.impostorAtlas);
    vec3 right;
    vec3 up;
    GE_ImpostorFrameAxes(viewDir, right, up);
#ifdef HAS_UV0
    // UV0.y stores twice the strip index plus the corner's row within that strip.
    const int strip = int(aUV0.y * 0.5);
    const vec2 stripCorner = vec2(aUV0.x, aUV0.y - float(2 * strip));
    ge_ImpostorCardUv = GE_ImpostorStripUv(strip, stripCorner, right, up, inst.custom0.xy,
                                           Props.impostorAtlas, Props.impostorSilhouetteFrameSize, Mat.TextureIndices[3]);
#else
    ge_ImpostorCardUv = vec2(0.5);
#endif
    const vec2 corner = vec2(ge_ImpostorCardUv.x * 2.0 - 1.0, 1.0 - ge_ImpostorCardUv.y * 2.0);
    vec3 offset = right * corner.x + up * corner.y;
#ifdef GE_PLANT_CARD
    offset += GE_CardWind(inst, Props.impostorBounds, up, corner.y, Props.windStrength,
                          Props.windParams, Props.useSceneWindVolumes);
#endif
    return Props.impostorBounds.xyz +
           (viewDir * ge_ImpostorFrontPlane.x + offset * ge_ImpostorFrontPlane.y) * Props.impostorBounds.w;
}
