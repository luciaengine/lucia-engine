#pragma once

#include "Engine/Rendering/Pipeline/Nodes/LightUploadNode.h"
#include "Mathematics/Interpolation.h"
#include "Mathematics/Vector3.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <glm/glm.hpp>
#include <span>

namespace GameEngine::Engine::Renderer
{

/// Per-pixel ReSTIR reservoir holding the selected light sample and MIS state.
struct RestirReservoir
{
    uint32_t LightIndex = 0xFFFFFFFFu;
    uint32_t SampleCountM = 0u;
    float WeightSum = 0.0f;
    float TargetPdf = 0.0f;
    float UnbiasedWeightW = 0.0f;
    float SamplePosX = 0.0f;
    float SamplePosY = 0.0f;
    float SamplePosZ = 0.0f;
};
static_assert(sizeof(RestirReservoir) == 32u, "must match restir_di_common.glsl RestirReservoir");
static_assert(sizeof(Pipeline::Nodes::LightUploadNode::GPULightPacked) == 144u,
              "RestirLight ABI assumes 144-byte GPULightPacked");

/// Per-frame visibility parameters for ReSTIR DI (96 bytes, std140 parity).
struct RestirVisibilityParamsGPU
{
    glm::mat4 ViewProj{1.0f};
    glm::vec4 ShadowParams{0.0f};  // x=enableShadowMask, y=enableScreenSpace, z=maxDist, w=thickness
    glm::uvec4 ShadowCounts{0u};   // x=steps
};
static_assert(sizeof(RestirVisibilityParamsGPU) == 96u, "RestirVisibilityParamsGPU must match restir_di std140 UBO");

/// Frame configuration for ReSTIR DI many-light direct illumination.
struct RestirDiSettings
{
    bool Enabled = true;
    uint32_t CandidateCount = 32u;
    uint32_t SpatialNeighbors = 5u;
    float SpatialRadiusPixels = 16.0f;
    uint32_t MaxTemporalM = 20u;
    bool EnableTemporalReuse = true;
    bool EnableSpatialReuse = true;
    bool EnableDenoise = true;
    bool EnableVisibility = false;
    bool EnableScreenSpaceShadows = false;
    bool EnableRayQueryVisibility = false;
    float RayQueryNormalBias = 0.02f;
    glm::mat4 ViewProj{1.0f};
    glm::mat4 InvViewProj{1.0f};
    glm::mat4 PrevInvViewProj{1.0f};
    glm::vec3 CameraPosRel{0.0f};
    glm::vec3 PrevCameraPosRel{0.0f};
    float ShadowRayMaxDistance = 6.0f;
    float ShadowRayThickness = 0.25f;
    uint32_t ShadowRaySteps = 16u;
    uint32_t FrameIndex = 0u;
    bool EnablePbrSpecular = false;
};

/// Exact brute-force CPU direct illumination evaluator over GPULightPacked lights
/// matching restir_di_common.glsl GE_RestirEvalLight for ground-truth validation.
inline Mathematics::Vector3 RestirBruteForceDirectRadiance(
    const Mathematics::Vector3& pos,
    const Mathematics::Vector3& normal,
    const Mathematics::Vector3& albedo,
    float metallic,
    std::span<const Pipeline::Nodes::LightUploadNode::GPULightPacked> lights)
{
    constexpr float kInvPi = 0.318309886f;
    const float diffuseScale = (1.0f - Math::Clamp01(metallic)) * kInvPi;
    const float nx = normal[0];
    const float ny = normal[1];
    const float nz = normal[2];

    Mathematics::Vector3 sum(0.0f, 0.0f, 0.0f);
    for (const auto& light : lights)
    {
        if (light.castsLight == 0u || light.intensity <= 0.0f)
            continue;
        if (light.type != 1u && light.type != 2u)
            continue;

        const float dx = light.position[0] - pos[0];
        const float dy = light.position[1] - pos[1];
        const float dz = light.position[2] - pos[2];
        const float distSq = dx * dx + dy * dy + dz * dz;
        const float dist = std::sqrt(std::max(distSq, 1e-6f));
        const float invDist = 1.0f / dist;
        const float lx = dx * invDist;
        const float ly = dy * invDist;
        const float lz = dz * invDist;

        const float ndotl = std::max(nx * lx + ny * ly + nz * lz, 0.0f);
        if (ndotl <= 0.0f)
            continue;

        float atten = 1.0f / (distSq + 1e-3f);
        if (light.range > 0.0f)
        {
            const float r = dist / light.range;
            if (r >= 1.0f)
                continue;
            const float r4 = r * r * r * r;
            const float w = Math::Clamp01(1.0f - r4);
            atten *= w * w;
        }

        if (light.type == 2u)
        {
            const float dLen = std::sqrt(std::max(
                light.directionWS[0] * light.directionWS[0] +
                    light.directionWS[1] * light.directionWS[1] +
                    light.directionWS[2] * light.directionWS[2],
                1e-6f));
            const float cosTheta = (-lx * light.directionWS[0] - ly * light.directionWS[1] - lz * light.directionWS[2]) / dLen;
            const float spot = std::clamp(
                (cosTheta - light.spotCosOuter) / std::max(light.spotCosInner - light.spotCosOuter, 1e-4f),
                0.0f, 1.0f);
            atten *= spot;
        }

        const float factor = light.intensity * atten * ndotl * diffuseScale;
        sum[0] += light.color[0] * albedo[0] * factor;
        sum[1] += light.color[1] * albedo[1] * factor;
        sum[2] += light.color[2] * albedo[2] * factor;
    }
    return sum;
}

/// Exact brute-force CPU direct illumination evaluator with Area lights + optional GGX specular
/// matching `GE_RestirEvalLightPbr` in `restir_di_common.glsl`.
inline Mathematics::Vector3 RestirBruteForceDirectRadiancePbr(
    const Mathematics::Vector3& pos,
    const Mathematics::Vector3& normal,
    const Mathematics::Vector3& viewPos,
    const Mathematics::Vector3& albedo,
    float metallic,
    float roughness,
    bool enableSpecular,
    std::span<const Pipeline::Nodes::LightUploadNode::GPULightPacked> lights)
{
    constexpr float kPi = 3.14159265f;
    constexpr float kInvPi = 0.318309886f;
    const float met = Math::Clamp01(metallic);
    const float rough = std::clamp(roughness, 0.04f, 1.0f);

    auto norm3 = [](const glm::vec3& v, const glm::vec3& fallback) -> glm::vec3
    {
        const float lenSq = glm::dot(v, v);
        return (lenSq > 1e-8f) ? (v / std::sqrt(lenSq)) : fallback;
    };

    const glm::vec3 pPos(pos[0], pos[1], pos[2]);
    const glm::vec3 N = norm3(glm::vec3(normal[0], normal[1], normal[2]), glm::vec3(0.0f, 1.0f, 0.0f));
    const glm::vec3 V = norm3(glm::vec3(viewPos[0], viewPos[1], viewPos[2]) - pPos, N);
    const glm::vec3 alb(albedo[0], albedo[1], albedo[2]);

    auto evalBrdf = [&](const glm::vec3& L) -> glm::vec3
    {
        const glm::vec3 diff = alb * ((1.0f - met) * kInvPi);
        if (!enableSpecular)
            return diff;

        const float NdotV = std::max(glm::dot(N, V), 1e-4f);
        const float NdotL = std::max(glm::dot(N, L), 1e-4f);
        const glm::vec3 H = norm3(V + L, N);
        const float NdotH = std::max(glm::dot(N, H), 0.0f);
        const float VdotH = std::max(glm::dot(V, H), 0.0f);

        const float a = rough * rough;
        const float a2 = a * a;
        const float denomD = (NdotH * NdotH) * (a2 - 1.0f) + 1.0f;
        const float D = a2 / std::max(kPi * denomD * denomD, 1e-5f);

        const float r1 = rough + 1.0f;
        const float k = (r1 * r1) * 0.125f;
        const float gV = NdotV / (NdotV * (1.0f - k) + k);
        const float gL = NdotL / (NdotL * (1.0f - k) + k);
        const float G = gV * gL;

        const glm::vec3 f0 = glm::mix(glm::vec3(0.04f), alb, met);
        const glm::vec3 F = f0 + (glm::vec3(1.0f) - f0) * std::pow(1.0f - VdotH, 5.0f);
        const glm::vec3 spec = (D * G * F) / std::max(4.0f * NdotV * NdotL, 1e-4f);
        return diff * (glm::vec3(1.0f) - F) + spec;
    };

    auto evalSample = [&](const Pipeline::Nodes::LightUploadNode::GPULightPacked& light,
                          const glm::vec3& sPos, const glm::vec3& emitN,
                          bool oneSided, float sourceArea, float weight) -> glm::vec3
    {
        const glm::vec3 toLight = sPos - pPos;
        const float distSq = glm::dot(toLight, toLight);
        const float dist = std::sqrt(std::max(distSq, 1e-6f));
        const glm::vec3 L = toLight / dist;
        const float ndotl = std::max(glm::dot(N, L), 0.0f);
        if (ndotl <= 0.0f)
            return glm::vec3(0.0f);

        float facing = 1.0f;
        if (oneSided)
        {
            facing = glm::dot(-L, emitN);
            if (facing <= 0.0f)
                return glm::vec3(0.0f);
        }

        float atten = 1.0f / (distSq + 1e-3f);
        if (light.range > 0.0f)
        {
            const float r = dist / light.range;
            if (r >= 1.0f)
                return glm::vec3(0.0f);
            const float r4 = r * r * r * r;
            const float w = Math::Clamp01(1.0f - r4);
            atten *= w * w;
        }

        const glm::vec3 brdf = evalBrdf(L);
        const float f = light.intensity * atten * ndotl * facing * std::max(sourceArea, 0.001f) * weight;
        return glm::vec3(light.color[0], light.color[1], light.color[2]) * f * brdf;
    };

    glm::vec3 sum(0.0f);
    for (const auto& light : lights)
    {
        if (light.castsLight == 0u || light.intensity <= 0.0f)
            continue;
        if (light.type == 4u)
        {
            const glm::vec3 center(light.position[0], light.position[1], light.position[2]);
            const glm::vec3 emitN = norm3(
                glm::vec3(light.directionWS[0], light.directionWS[1], light.directionWS[2]),
                glm::vec3(0.0f, -1.0f, 0.0f));
            const glm::vec3 authoredRight(light.areaRightWS[0], light.areaRightWS[1], light.areaRightWS[2]);
            glm::vec3 right = authoredRight - emitN * glm::dot(authoredRight, emitN);
            if (glm::dot(right, right) <= 1e-6f)
            {
                const glm::vec3 fb = (std::abs(emitN.y) < 0.95f) ? glm::vec3(0.0f, 1.0f, 0.0f) : glm::vec3(1.0f, 0.0f, 0.0f);
                right = glm::normalize(glm::cross(fb, emitN));
            }
            else
            {
                right = glm::normalize(right);
            }
            const glm::vec3 up = glm::normalize(glm::cross(emitN, right));
            const float w = std::max(light.areaWidth, 0.001f);
            const float h = std::max(light.areaHeight, 0.001f);
            const float rad = std::max(light.areaRadius, 0.001f);
            if (light.areaShape == 0u)
            {
                const float hx = 0.5f * w * 0.57735026919f;
                const float hy = 0.5f * h * 0.57735026919f;
                const float area = w * h;
                sum += evalSample(light, center - right * hx - up * hy, emitN, true, area, 0.25f);
                sum += evalSample(light, center + right * hx - up * hy, emitN, true, area, 0.25f);
                sum += evalSample(light, center - right * hx + up * hy, emitN, true, area, 0.25f);
                sum += evalSample(light, center + right * hx + up * hy, emitN, true, area, 0.25f);
            }
            else if (light.areaShape == 1u)
            {
                const float r = rad * 0.70710678118f;
                const float area = kPi * rad * rad;
                sum += evalSample(light, center, emitN, true, area, 0.20f);
                sum += evalSample(light, center + right * r, emitN, true, area, 0.20f);
                sum += evalSample(light, center - right * r, emitN, true, area, 0.20f);
                sum += evalSample(light, center + up * r, emitN, true, area, 0.20f);
                sum += evalSample(light, center - up * r, emitN, true, area, 0.20f);
            }
            else if (light.areaShape == 2u)
            {
                const float area = 4.0f * kPi * rad * rad;
                sum += evalSample(light, center + right * rad, emitN, false, area, 1.0f / 6.0f);
                sum += evalSample(light, center - right * rad, emitN, false, area, 1.0f / 6.0f);
                sum += evalSample(light, center + up * rad, emitN, false, area, 1.0f / 6.0f);
                sum += evalSample(light, center - up * rad, emitN, false, area, 1.0f / 6.0f);
                sum += evalSample(light, center + emitN * rad, emitN, false, area, 1.0f / 6.0f);
                sum += evalSample(light, center - emitN * rad, emitN, false, area, 1.0f / 6.0f);
            }
            else
            {
                const float halfH = 0.5f * h;
                const float area = 2.0f * kPi * rad * h;
                sum += evalSample(light, center + right * rad - up * halfH, emitN, false, area, 0.25f);
                sum += evalSample(light, center - right * rad - up * halfH, emitN, false, area, 0.25f);
                sum += evalSample(light, center + right * rad + up * halfH, emitN, false, area, 0.25f);
                sum += evalSample(light, center - right * rad + up * halfH, emitN, false, area, 0.25f);
            }
            continue;
        }
        if (light.type != 1u && light.type != 2u)
            continue;

        const glm::vec3 toLight = glm::vec3(light.position[0], light.position[1], light.position[2]) - pPos;
        const float distSq = glm::dot(toLight, toLight);
        const float dist = std::sqrt(std::max(distSq, 1e-6f));
        const glm::vec3 L = toLight / dist;
        const float ndotl = std::max(glm::dot(N, L), 0.0f);
        if (ndotl <= 0.0f)
            continue;

        float atten = 1.0f / (distSq + 1e-3f);
        if (light.range > 0.0f)
        {
            const float r = dist / light.range;
            if (r >= 1.0f)
                continue;
            const float r4 = r * r * r * r;
            const float w = Math::Clamp01(1.0f - r4);
            atten *= w * w;
        }
        if (light.type == 2u)
        {
            const glm::vec3 dir = norm3(
                glm::vec3(light.directionWS[0], light.directionWS[1], light.directionWS[2]),
                glm::vec3(0.0f, -1.0f, 0.0f));
            const float cosTheta = glm::dot(-L, dir);
            atten *= std::clamp(
                (cosTheta - light.spotCosOuter) / std::max(light.spotCosInner - light.spotCosOuter, 1e-4f),
                0.0f, 1.0f);
        }
        const glm::vec3 brdf = evalBrdf(L);
        const float f = light.intensity * atten * ndotl;
        sum += glm::vec3(light.color[0], light.color[1], light.color[2]) * f * brdf;
    }
    return Mathematics::Vector3(sum.x, sum.y, sum.z);
}

} // namespace GameEngine::Engine::Renderer
