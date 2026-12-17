#ifndef GE_RESTIR_LIGHT_BVH_GLSL
#define GE_RESTIR_LIGHT_BVH_GLSL

struct RestirLightBvhNode
{
    vec4 boundsMinAndFlux;     // xyz = AABB min, w = total flux
    vec4 boundsMaxAndChild;    // xyz = AABB max, w = floatBitsToUint childOrLeaf
    vec4 coneAxisAndCosHalf;   // xyz = normalized axis, w = cos(theta_o) (-1 if omni)
    vec4 coneParams;           // x = cos(theta_e), y = emitterCount, z = isOmni, w = reserved
};

uint GE_RestirBvhPcgNext(inout uint state)
{
    state = state * 747796405u + 2891336453u;
    uint word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
    return (word >> 22u) ^ word;
}

float GE_RestirBvhRand01(inout uint state)
{
    return float(GE_RestirBvhPcgNext(state) & 0x00FFFFFFu) / 16777216.0;
}

float GE_LightBvhNodeImportance(RestirLightBvhNode node, vec3 pos, vec3 normal)
{
    const float flux = node.boundsMinAndFlux.w;
    if (flux <= 0.0)
        return 0.0;

    const vec3 bmin = node.boundsMinAndFlux.xyz;
    const vec3 bmax = node.boundsMaxAndChild.xyz;
    const vec3 center = 0.5 * (bmin + bmax);
    const vec3 halfExt = 0.5 * (bmax - bmin);
    const float radius = length(halfExt);

    const vec3 toCenter = center - pos;
    const float dist = length(toCenter);
    const vec3 closest = clamp(pos, bmin, bmax);
    const float minDist = length(closest - pos);
    const float dEff = max(minDist, max(0.5 * radius, 0.25));
    const float geom = 1.0 / (dEff * dEff);

    float nWeight = 1.0;
    if (dist > radius + 1e-4)
    {
        const vec3 dir = toCenter / dist;
        const float sinBound = clamp(radius / dist, 0.0, 1.0);
        const float cosBound = sqrt(max(0.0, 1.0 - sinBound * sinBound));
        const float cosTheta = dot(normal, dir);
        const float sinTheta = sqrt(max(0.0, 1.0 - cosTheta * cosTheta));
        const float cosMax = clamp(cosTheta * cosBound + sinTheta * sinBound, 0.0, 1.0);
        nWeight = max(cosMax, 0.02);
    }

    float emitWeight = 1.0;
    const float cosO = node.coneAxisAndCosHalf.w;
    if (cosO > -0.99 && dist > radius + 1e-4)
    {
        const float cosE = node.coneParams.x;
        const vec3 toShading = -toCenter / dist;
        const float cosThetaEmit = dot(node.coneAxisAndCosHalf.xyz, toShading);
        const float thetaEmit = acos(clamp(cosThetaEmit, -1.0, 1.0));
        const float thetaO = acos(clamp(cosO, -1.0, 1.0));
        const float thetaU = asin(clamp(radius / dist, 0.0, 1.0));
        const float thetaPrime = max(0.0, thetaEmit - thetaO - thetaU);
        const float thetaE = acos(clamp(cosE, -1.0, 1.0));
        emitWeight = (thetaPrime >= thetaE) ? 0.02 : max(cos(thetaPrime), 0.02);
    }

    return flux * geom * nWeight * emitWeight;
}

#endif // GE_RESTIR_LIGHT_BVH_GLSL
