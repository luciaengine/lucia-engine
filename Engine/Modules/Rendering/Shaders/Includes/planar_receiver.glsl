#ifndef GE_PLANAR_RECEIVER_GLSL
#define GE_PLANAR_RECEIVER_GLSL
#include "view_params.glsl"
#include "view_origin.glsl"
#include "octahedral_normal.glsl"
#include "screen_position.glsl"

layout(set = 0, binding = 10, std140) uniform PlanarParams
{
    mat4 reflectionViewProj;
    mat4 worldToLocal;
    vec4 plane;
    vec4 settings; // intensity, maximum roughness, plane tolerance (m), edge fade (local)
    vec4 flags; // x: previous mask present, y: fast blur radius in capture pixels
    vec4 viewport; // camera rectangle in render-target UV
};

bool GE_PlanarReceiver(ivec2 p, ivec2 size, out vec2 captureUv, out float materialMask,
                       out float roughness, out float coverage)
{
    float depth = texelFetch(uDepth, p, 0).r;
    vec4 nr = texelFetch(uNormalRoughness, p, 0);
    roughness = nr.b;
    materialMask = clamp(nr.a, 0.0, 1.0);
    if (materialMask <= 0.0 || depth <= 0.0 || nr.b > settings.y) return false;
    GE_ScreenRect cameraRect = GE_ScreenRect(viewport.xy * vec2(size), viewport.zw * vec2(size));
    vec2 uv = GE_PixelPositionToViewportUV(vec2(p) + 0.5, cameraRect);
    if (!GE_ViewportUVInside(uv)) return false;
    vec4 viewPosition = ge_invProj * vec4(GE_ViewportUVToYUpNdc(uv), depth, 1.0);
    if (abs(viewPosition.w) < 1e-6) return false;
    // The plane, worldToLocal and reflectionViewProj are world space: the receiver adds the origin to
    // its relative position. The direction to the eye stays in the relative frame.
    vec3 relativePosition = (ge_invViewRel * vec4(viewPosition.xyz / viewPosition.w, 1)).xyz;
    vec3 worldPosition = GE_ViewAbsolutePoint(relativePosition);
    vec3 normal = normalize(mat3(ge_invViewRel) * GE_OctDecode(nr.rg));
    if (abs(dot(plane, vec4(worldPosition, 1))) > settings.z || dot(normal, plane.xyz) < 0.9) return false;
    vec3 local = (worldToLocal * vec4(worldPosition, 1)).xyz;
    float edge = min(0.5 - abs(local.x), 0.5 - abs(local.z));
    if (edge < 0.0) return false;
    coverage = settings.w > 0.0 ? smoothstep(0.0, settings.w, edge) : 1.0;
    // Bend the REFLECTED RAY, not just the position along the flat plane.
    // A tangential position offset barely moves V at grazing angles and makes
    // splash normals look painted on. The ray delta also carries the vertical
    // bend, so an impact visibly warps the reflected image around its ring.
    vec3 toCamera = normalize(ge_cameraPosRel.xyz - relativePosition);
    vec3 rayDelta = reflect(-toCamera, normal) - reflect(-toCamera, plane.xyz);
    float distortionDistance = min(length(viewPosition.xyz / viewPosition.w) * 0.20, 3.0);
    vec4 clip = reflectionViewProj * vec4(worldPosition + rayDelta * distortionDistance, 1);
    if (clip.w <= 1e-6) return false;
    // Mirror capture flips the viewport Y to restore triangle winding. Its
    // texture therefore uses the opposite V to a regular camera projection.
    captureUv = clip.xy / clip.w * 0.5 + 0.5;
    if (any(lessThan(captureUv, vec2(0))) || any(greaterThan(captureUv, vec2(1)))) return false;
    return true;
}
#endif
