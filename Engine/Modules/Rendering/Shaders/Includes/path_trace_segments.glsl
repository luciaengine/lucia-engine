// Adapted from RayEngine WaterLight.h, FogReflection.hlsl and SpecularMotion.hlsli.
// Copyright 2026 Tyler Ray and RayEngine contributors, Apache-2.0 (Licenses/RayEngine).
// Changed for Lucia's sky, height fog, camera-relative origin and dual-lobe history.

const float kPtSkyDistance = 10001.0; // Beyond the secondary ray limit of 10000 m.

bool PtSubmerged()
{
    return uWaterPlane.w > 0.5 && PtWaterDistance(uCameraPos.xyz) < 0.0;
}

bool PtSegmentLighting()
{
    return (uFlags.z & 512u) != 0u || PtSubmerged();
}

vec3 PtWaterExtinction()
{
    if (uOceanExtinction.w > 0.5)
        return uOceanExtinction.rgb;
    vec3 tint = clamp(uWaterScatter.rgb, vec3(0.01), vec3(0.99));
    return -log(tint) * clamp(uWaterScatter.w, 1e-4, 10.0);
}

vec3 PtWaterSource(vec3 rd, float depth, vec3 extinction)
{
    // Homogeneous single scattering. Isotropic incident sky plus the first sun.
    vec3 sunTint = clamp(uWaterScatter.rgb, vec3(0.0), vec3(1.0));
    vec3 skyTint = sunTint;
    if (uOceanExtinction.w > 0.5)
    {
        // The ocean's diffuse body color scatters skylight. The subsurface
        // lobe only tints direct sun. Both lose light with depth.
        skyTint = clamp(uOceanBody.rgb, vec3(0.0), vec3(1.0)) * exp(-extinction * depth);
    }
    vec3 source = skyTint * EvalBounceSky(vec3(0.0, 1.0, 0.0), 1.0);
    for (uint i = 0u; i < uDims.w; ++i)
    {
        GE_PTLight light = ge_ptLights[i];
        if (light.DirAndType.w >= 0.5 || dot(light.DirAndType.xyz, light.DirAndType.xyz) < 1e-8)
            continue;
        vec3 sun = -normalize(light.DirAndType.xyz);
        if (sun.y <= 0.0)
            continue;
        float mu = clamp(dot(rd, sun), -1.0, 1.0);
        const float g = 0.7;
        float d = 1.0 + g * g - 2.0 * g * mu;
        float phase = (1.0 - g * g) / (4.0 * kPi * d * sqrt(d));
        source += sunTint * light.ColorAndFalloff.rgb * phase * exp(-extinction * (depth / sun.y));
        break;
    }
    return source;
}

// Integrate point and spot lights over the part of the reflected ray inside each light.
vec3 PtLocalFogLight(vec3 ro, vec3 rd, float distanceM, float trans)
{
    vec3 sum = vec3(0.0);
    float extent = min(distanceM, max(0.01, HeightFogParams.maxDistance));
    float sigma = -log(max(1e-5, trans)) / max(1e-5, extent);
    for (uint i = 0u; i < uDims.w; ++i)
    {
        GE_PTLight light = ge_ptLights[i];
        if (light.DirAndType.w < 0.5 || light.DirAndType.w > 2.5)
            continue;
        vec3 center = light.PosAndRange.xyz - ro;
        float radius = light.PosAndRange.w;
        float along = dot(center, rd);
        vec3 lateral = center - rd * along;
        float span = sqrt(max(0.0, radius * radius - dot(lateral, lateral)));
        float start = max(0.0, along - span);
        float end = min(extent, along + span);
        if (end <= start)
            continue;
        float stepM = (end - start) * 0.25;
        float opacity = 1.0 - exp(-sigma * stepM);
        for (int j = 0; j < 4; ++j)
        {
            float t = start + float(j) * stepM;
            vec3 delta = center - rd * (t + 0.5 * stepM);
            float dist = max(length(delta), 0.001);
            vec3 l = delta / dist;
            float atten = LocalLightAttenuation(dist, radius, light.SpotAndShadow.z, light.ColorAndFalloff.w);
            if (light.DirAndType.w > 1.5)
                atten *= smoothstep(light.SpotAndShadow.y, max(light.SpotAndShadow.x, light.SpotAndShadow.y + 1e-4),
                                    dot(light.DirAndType.xyz, -l));
            if (atten > 0.0 && light.SpotAndShadow.w > 0.5 && dist > 0.004 &&
                TraceShadowRay(ro + rd * (t + 0.5 * stepM), l, dist - 0.002))
                continue;
            sum += light.ColorAndFalloff.rgb * (atten * opacity * exp(-sigma * t) / (4.0 * kPi));
        }
    }
    return sum;
}

void PtIntegrateSegment(vec3 ro, vec3 rd, float distanceM, uint pxIdx,
                        bool specular, bool reflected, inout vec3 throughput,
                        inout vec3 diffuseSum, inout vec3 specularSum)
{
    if (kPtMeshOnly != 0u || !PtSegmentLighting())
        return;

    vec3 scatter;
    vec3 transmission;
    // PtTraceClosestHit splits every segment at the water plane, including exits.
    if (uWaterPlane.w > 0.5 && PtWaterDistance(ro + 0.5 * distanceM * rd) < 0.0)
    {
        vec3 extinction = PtWaterExtinction();
        transmission = exp(-extinction * distanceM);
        // Limit the midpoint to the visible portion of a long underwater segment.
        float meanFreePath = 3.0 / max(1e-5, dot(extinction, vec3(1.0)));
        vec3 samplePoint = ro + rd * min(distanceM * 0.5, meanFreePath);
        float depth = max(0.0, PtWaterHeight(samplePoint.xz) - samplePoint.y);
        scatter = PtWaterSource(rd, depth, extinction) * (1.0 - transmission);
    }
    else if (reflected && uCameraPosRel.w > 0.5 && HeightFogParams.intensity > 1e-5)
    {
        vec2 uv = (vec2(pxIdx % uDims.x, pxIdx / uDims.x) + 0.5) / vec2(uDims.xy);
        float trans;
        GE_HeightFogSurface((ro - uCameraPos.xyz) + uCameraPosRel.xyz, rd, distanceM, uv, scatter, trans);
        if (trans < 1.0)
            scatter += PtLocalFogLight(ro, rd, distanceM, trans);
        transmission = vec3(trans);
    }
    else
        return;

    if (specular)
        specularSum += throughput * scatter;
    else
        diffuseSum += throughput * scatter;
    throughput *= transmission;
}

vec4 PtPreviousReflection(vec3 position, vec3 hit, float hitDistance, float roughness)
{
    // An infinitely distant mirror image rotates with the camera but has no translation.
    if (PtSegmentLighting() && hitDistance == kPtSkyDistance && roughness < 0.05)
        return uPrevViewProj * vec4(hit - uCameraPos.xyz, 0.0);
    return uPrevViewProj * vec4(position, 1.0);
}
