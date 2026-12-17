#include "Engine/Rendering/LightBvh.h"
#include "Mathematics/Interpolation.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <limits>
#include <numbers>

namespace GameEngine::Engine::Renderer
{
namespace
{

constexpr uint32_t kLeafBit = 0x80000000u;
constexpr uint32_t kSaohBuckets = 8u;

struct LightProxy
{
    uint32_t LightIndex = 0u;
    glm::vec3 BoundsMin{0.0f};
    glm::vec3 BoundsMax{0.0f};
    glm::vec3 Centroid{0.0f};
    glm::vec3 ConeAxis{0.0f, -1.0f, 0.0f};
    float CosThetaO = -1.0f;
    float CosThetaE = -1.0f;
    float Flux = 0.0f;
    uint32_t IsOmni = 1u;
};

struct ProxyBounds
{
    glm::vec3 BMin{std::numeric_limits<float>::max()};
    glm::vec3 BMax{-std::numeric_limits<float>::max()};
    glm::vec3 ConeAxis{0.0f, -1.0f, 0.0f};
    float CosThetaO = -1.0f;
    float CosThetaE = -1.0f;
    float Flux = 0.0f;
    uint32_t IsOmni = 1u;
    bool Valid = false;

    void Expand(const glm::vec3& pMin, const glm::vec3& pMax)
    {
        BMin = glm::min(BMin, pMin);
        BMax = glm::max(BMax, pMax);
    }

    float SurfaceArea() const
    {
        if (!Valid)
            return 0.0f;
        const glm::vec3 d = glm::max(BMax - BMin, glm::vec3(0.0f));
        return 2.0f * (d.x * d.y + d.y * d.z + d.z * d.x);
    }

    void MergeCone(const glm::vec3& axisB, float cosOb, float cosEb, uint32_t omniB)
    {
        if (!Valid)
        {
            ConeAxis = axisB;
            CosThetaO = cosOb;
            CosThetaE = cosEb;
            IsOmni = omniB;
            return;
        }
        if (IsOmni != 0u || omniB != 0u)
        {
            ConeAxis = glm::vec3(0.0f, -1.0f, 0.0f);
            CosThetaO = -1.0f;
            CosThetaE = -1.0f;
            IsOmni = 1u;
            return;
        }
        const float thetaOa = std::acos(std::clamp(CosThetaO, -1.0f, 1.0f));
        const float thetaOb = std::acos(std::clamp(cosOb, -1.0f, 1.0f));
        const float thetaEa = std::acos(std::clamp(CosThetaE, -1.0f, 1.0f));
        const float thetaEb = std::acos(std::clamp(cosEb, -1.0f, 1.0f));
        const float dotAxes = std::clamp(glm::dot(ConeAxis, axisB), -1.0f, 1.0f);
        const float thetaD = std::acos(dotAxes);

        if (std::min(thetaD + thetaOb, std::numbers::pi_v<float>) <= thetaOa)
        {
            CosThetaE = std::cos(std::max(thetaEa, thetaEb));
            return;
        }
        if (std::min(thetaD + thetaOa, std::numbers::pi_v<float>) <= thetaOb)
        {
            ConeAxis = axisB;
            CosThetaO = cosOb;
            CosThetaE = std::cos(std::max(thetaEa, thetaEb));
            return;
        }

        const float thetaO = 0.5f * (thetaOa + thetaD + thetaOb);
        if (thetaO >= std::numbers::pi_v<float>)
        {
            ConeAxis = glm::vec3(0.0f, -1.0f, 0.0f);
            CosThetaO = -1.0f;
            CosThetaE = -1.0f;
            IsOmni = 1u;
            return;
        }
        const glm::vec3 sumAxis = ConeAxis + axisB;
        const float lenSq = glm::dot(sumAxis, sumAxis);
        if (lenSq > 1e-8f)
        {
            const float thetaR = thetaO - thetaOa;
            const glm::vec3 ortho = glm::normalize(axisB - ConeAxis * dotAxes);
            const float sinR = std::sin(thetaR);
            const float cosR = std::cos(thetaR);
            ConeAxis = (glm::dot(ortho, ortho) > 1e-6f)
                ? glm::normalize(ConeAxis * cosR + ortho * sinR)
                : glm::normalize(sumAxis);
        }
        else
        {
            ConeAxis = glm::vec3(0.0f, -1.0f, 0.0f);
            IsOmni = 1u;
            CosThetaO = -1.0f;
            CosThetaE = -1.0f;
            return;
        }
        CosThetaO = std::cos(thetaO);
        CosThetaE = std::cos(std::max(thetaEa, thetaEb));
    }

    void Include(const LightProxy& p)
    {
        Expand(p.BoundsMin, p.BoundsMax);
        MergeCone(p.ConeAxis, p.CosThetaO, p.CosThetaE, p.IsOmni);
        Flux += p.Flux;
        Valid = true;
    }

    void IncludeBounds(const ProxyBounds& o)
    {
        if (!o.Valid)
            return;
        Expand(o.BMin, o.BMax);
        MergeCone(o.ConeAxis, o.CosThetaO, o.CosThetaE, o.IsOmni);
        Flux += o.Flux;
        Valid = true;
    }

    float OrientationMeasure() const
    {
        if (IsOmni != 0u)
            return 4.0f * std::numbers::pi_v<float>;
        const float thetaO = std::acos(std::clamp(CosThetaO, -1.0f, 1.0f));
        const float thetaE = std::acos(std::clamp(CosThetaE, -1.0f, 1.0f));
        const float thetaW = std::min(thetaO + thetaE, std::numbers::pi_v<float>);
        const float sinO = std::sin(thetaO);
        return 2.0f * std::numbers::pi_v<float> * (1.0f - std::cos(thetaO)) +
               0.5f * std::numbers::pi_v<float> *
                   (2.0f * thetaW * sinO - std::cos(thetaO - 2.0f * thetaW) - 2.0f * thetaO * sinO + std::cos(thetaO));
    }
};

LightProxy MakeLightProxy(uint32_t lightIndex, const Pipeline::Nodes::LightUploadNode::GPULightPacked& l)
{
    LightProxy p{};
    p.LightIndex = lightIndex;
    const glm::vec3 pos(l.position[0], l.position[1], l.position[2]);
    p.Centroid = pos;

    const float luma = std::max(0.0f, 0.2126f * l.color[0] + 0.7152f * l.color[1] + 0.0722f * l.color[2]);
    float emitScale = 1.0f;
    float extentRadius = 0.02f;

    glm::vec3 dir(l.directionWS[0], l.directionWS[1], l.directionWS[2]);
    const float dirLenSq = glm::dot(dir, dir);
    dir = (dirLenSq > 1e-8f) ? (dir / std::sqrt(dirLenSq)) : glm::vec3(0.0f, -1.0f, 0.0f);

    if (l.type == 1u)
    {
        p.IsOmni = 1u;
        p.CosThetaO = -1.0f;
        p.CosThetaE = -1.0f;
    }
    else if (l.type == 2u)
    {
        p.IsOmni = 0u;
        p.ConeAxis = dir;
        p.CosThetaO = 1.0f;
        p.CosThetaE = std::clamp(l.spotCosOuter, -1.0f, 1.0f);
    }
    else
    {
        const float w = std::max(l.areaWidth, 0.001f);
        const float h = std::max(l.areaHeight, 0.001f);
        const float r = std::max(l.areaRadius, 0.001f);
        if (l.areaShape == 0u)
        {
            emitScale = w * h;
            extentRadius = 0.5f * std::sqrt(w * w + h * h);
            p.IsOmni = 0u;
            p.ConeAxis = dir;
            p.CosThetaO = 1.0f;
            p.CosThetaE = 0.0f;
        }
        else if (l.areaShape == 1u)
        {
            emitScale = std::numbers::pi_v<float> * r * r;
            extentRadius = r;
            p.IsOmni = 0u;
            p.ConeAxis = dir;
            p.CosThetaO = 1.0f;
            p.CosThetaE = 0.0f;
        }
        else if (l.areaShape == 2u)
        {
            emitScale = 4.0f * std::numbers::pi_v<float> * r * r;
            extentRadius = r;
            p.IsOmni = 1u;
            p.CosThetaO = -1.0f;
            p.CosThetaE = -1.0f;
        }
        else
        {
            emitScale = 2.0f * std::numbers::pi_v<float> * r * h;
            extentRadius = std::sqrt(r * r + 0.25f * h * h);
            p.IsOmni = 1u;
            p.CosThetaO = -1.0f;
            p.CosThetaE = -1.0f;
        }
    }

    p.BoundsMin = pos - glm::vec3(extentRadius);
    p.BoundsMax = pos + glm::vec3(extentRadius);
    p.Flux = std::max(1e-6f, luma * l.intensity * emitScale);
    return p;
}

uint32_t BuildRecursive(std::vector<LightProxy>& proxies, uint32_t begin, uint32_t end,
                        std::vector<RestirLightBvhNodeGPU>& outNodes)
{
    const uint32_t nodeIdx = static_cast<uint32_t>(outNodes.size());
    outNodes.emplace_back();

    const uint32_t count = end - begin;
    if (count == 1u)
    {
        const LightProxy& p = proxies[begin];
        RestirLightBvhNodeGPU& node = outNodes[nodeIdx];
        node.BoundsMinAndFlux = glm::vec4(p.BoundsMin, p.Flux);
        node.BoundsMaxAndChild = glm::vec4(p.BoundsMax, std::bit_cast<float>(kLeafBit | p.LightIndex));
        node.ConeAxisAndCosHalf = glm::vec4(p.ConeAxis, p.CosThetaO);
        node.ConeParams = glm::vec4(p.CosThetaE, 1.0f, static_cast<float>(p.IsOmni), 0.0f);
        return nodeIdx;
    }

    ProxyBounds totalBounds{};
    glm::vec3 centroidMin(std::numeric_limits<float>::max());
    glm::vec3 centroidMax(-std::numeric_limits<float>::max());
    for (uint32_t i = begin; i < end; ++i)
    {
        totalBounds.Include(proxies[i]);
        centroidMin = glm::min(centroidMin, proxies[i].Centroid);
        centroidMax = glm::max(centroidMax, proxies[i].Centroid);
    }

    const glm::vec3 diag = centroidMax - centroidMin;
    uint32_t bestAxis = 0u;
    if (diag.y > diag.x && diag.y >= diag.z)
        bestAxis = 1u;
    else if (diag.z > diag.x && diag.z > diag.y)
        bestAxis = 2u;

    uint32_t splitIdx = begin + count / 2u;
    if (count > 2u && diag[bestAxis] > 1e-5f)
    {
        float bestCost = std::numeric_limits<float>::max();
        uint32_t bestAxisChoice = bestAxis;
        uint32_t bestBucket = kSaohBuckets / 2u;
        bool foundSplit = false;

        const float rootArea = std::max(totalBounds.SurfaceArea(), 1e-6f);
        const float rootMeasure = std::max(totalBounds.OrientationMeasure(), 1e-5f);
        const glm::vec3 fullSpan = totalBounds.BMax - totalBounds.BMin;
        const float maxExtent = std::max({fullSpan.x, fullSpan.y, fullSpan.z, 1e-6f});

        for (uint32_t axis = 0u; axis < 3u; ++axis)
        {
            const float axisSpan = centroidMax[axis] - centroidMin[axis];
            if (axisSpan <= 1e-5f)
                continue;

            std::array<ProxyBounds, kSaohBuckets> buckets{};
            std::array<uint32_t, kSaohBuckets> counts{};
            for (uint32_t i = begin; i < end; ++i)
            {
                const float norm = std::clamp((proxies[i].Centroid[axis] - centroidMin[axis]) / axisSpan, 0.0f, 0.9999f);
                const uint32_t b = std::min(kSaohBuckets - 1u, static_cast<uint32_t>(norm * static_cast<float>(kSaohBuckets)));
                buckets[b].Include(proxies[i]);
                ++counts[b];
            }

            const float kAxis = maxExtent / std::max(fullSpan[axis], 1e-6f);
            std::array<ProxyBounds, kSaohBuckets - 1u> leftBounds{};
            std::array<uint32_t, kSaohBuckets - 1u> leftCounts{};
            ProxyBounds accumLeft{};
            uint32_t accumLeftCount = 0u;
            for (uint32_t b = 0u; b + 1u < kSaohBuckets; ++b)
            {
                accumLeft.IncludeBounds(buckets[b]);
                accumLeftCount += counts[b];
                leftBounds[b] = accumLeft;
                leftCounts[b] = accumLeftCount;
            }

            ProxyBounds accumRight{};
            uint32_t accumRightCount = 0u;
            for (uint32_t b = kSaohBuckets - 1u; b > 0u; --b)
            {
                accumRight.IncludeBounds(buckets[b]);
                accumRightCount += counts[b];
                const uint32_t leftC = leftCounts[b - 1u];
                if (leftC == 0u || accumRightCount == 0u)
                    continue;
                const ProxyBounds& lb = leftBounds[b - 1u];
                const float costL = lb.Flux * (lb.SurfaceArea() / rootArea) * (lb.OrientationMeasure() / rootMeasure);
                const float costR =
                    accumRight.Flux * (accumRight.SurfaceArea() / rootArea) * (accumRight.OrientationMeasure() / rootMeasure);
                const float totalCost = kAxis * (costL + costR);
                if (totalCost < bestCost)
                {
                    bestCost = totalCost;
                    bestAxisChoice = axis;
                    bestBucket = b;
                    foundSplit = true;
                }
            }
        }

        if (foundSplit)
        {
            const float axisSpan = centroidMax[bestAxisChoice] - centroidMin[bestAxisChoice];
            const float splitPos =
                centroidMin[bestAxisChoice] + axisSpan * (static_cast<float>(bestBucket) / static_cast<float>(kSaohBuckets));
            auto midIt = std::partition(proxies.begin() + begin, proxies.begin() + end,
                                        [bestAxisChoice, splitPos](const LightProxy& p)
                                        { return p.Centroid[bestAxisChoice] < splitPos; });
            const uint32_t partIdx = static_cast<uint32_t>(midIt - proxies.begin());
            if (partIdx > begin && partIdx < end)
                splitIdx = partIdx;
        }
    }

    if (splitIdx == begin || splitIdx == end || count <= 2u || diag[bestAxis] <= 1e-5f)
    {
        splitIdx = begin + count / 2u;
        std::nth_element(proxies.begin() + begin, proxies.begin() + splitIdx, proxies.begin() + end,
                         [bestAxis](const LightProxy& a, const LightProxy& b)
                         { return a.Centroid[bestAxis] < b.Centroid[bestAxis]; });
    }

    (void)BuildRecursive(proxies, begin, splitIdx, outNodes);
    const uint32_t rightIdx = BuildRecursive(proxies, splitIdx, end, outNodes);

    RestirLightBvhNodeGPU& node = outNodes[nodeIdx];
    node.BoundsMinAndFlux = glm::vec4(totalBounds.BMin, totalBounds.Flux);
    node.BoundsMaxAndChild = glm::vec4(totalBounds.BMax, std::bit_cast<float>(rightIdx));
    node.ConeAxisAndCosHalf = glm::vec4(totalBounds.ConeAxis, totalBounds.CosThetaO);
    node.ConeParams = glm::vec4(totalBounds.CosThetaE, static_cast<float>(count),
                                static_cast<float>(totalBounds.IsOmni), 0.0f);
    return nodeIdx;
}

uint32_t PcgNext(uint32_t& state)
{
    state = state * 747796405u + 2891336453u;
    const uint32_t word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
    return (word >> 22u) ^ word;
}

float Rand01(uint32_t& state)
{
    return static_cast<float>(PcgNext(state) & 0x00FFFFFFu) / 16777216.0f;
}

} // namespace

void BuildRestirLightBvh(
    std::span<const Pipeline::Nodes::LightUploadNode::GPULightPacked> lights,
    std::vector<RestirLightBvhNodeGPU>& outNodes,
    uint32_t* outActiveLightCount)
{
    outNodes.clear();
    std::vector<LightProxy> proxies;
    proxies.reserve(lights.size());
    for (uint32_t i = 0u; i < static_cast<uint32_t>(lights.size()); ++i)
    {
        const auto& l = lights[i];
        if (l.castsLight == 0u || l.intensity <= 0.0f)
            continue;
        if (l.type != 1u && l.type != 2u && l.type != 4u)
            continue;
        proxies.push_back(MakeLightProxy(i, l));
    }

    if (outActiveLightCount)
        *outActiveLightCount = static_cast<uint32_t>(proxies.size());

    if (proxies.empty())
        return;

    outNodes.reserve(proxies.size() * 2u);
    (void)BuildRecursive(proxies, 0u, static_cast<uint32_t>(proxies.size()), outNodes);
}

float EvaluateRestirLightBvhNodeImportanceCpu(
    const RestirLightBvhNodeGPU& node,
    const glm::vec3& pos,
    const glm::vec3& normal)
{
    const float flux = node.BoundsMinAndFlux.w;
    if (flux <= 0.0f)
        return 0.0f;

    const glm::vec3 bmin(node.BoundsMinAndFlux);
    const glm::vec3 bmax(node.BoundsMaxAndChild);
    const glm::vec3 center = 0.5f * (bmin + bmax);
    const glm::vec3 halfExt = 0.5f * (bmax - bmin);
    const float radius = glm::length(halfExt);

    const glm::vec3 toCenter = center - pos;
    const float dist = glm::length(toCenter);
    const glm::vec3 closest = glm::clamp(pos, bmin, bmax);
    const float minDist = glm::length(closest - pos);
    const float dEff = std::max(minDist, std::max(0.5f * radius, 0.25f));
    const float geom = 1.0f / (dEff * dEff);

    float nWeight = 1.0f;
    if (dist > radius + 1e-4f)
    {
        const glm::vec3 dir = toCenter / dist;
        const float sinBound = Math::Clamp01(radius / dist);
        const float cosBound = std::sqrt(std::max(0.0f, 1.0f - sinBound * sinBound));
        const float cosTheta = glm::dot(normal, dir);
        const float sinTheta = std::sqrt(std::max(0.0f, 1.0f - cosTheta * cosTheta));
        const float cosMax = Math::Clamp01(cosTheta * cosBound + sinTheta * sinBound);
        nWeight = std::max(cosMax, 0.02f);
    }

    float emitWeight = 1.0f;
    const float cosO = node.ConeAxisAndCosHalf.w;
    if (cosO > -0.99f && dist > radius + 1e-4f)
    {
        const float cosE = node.ConeParams.x;
        const glm::vec3 toShading = -toCenter / dist;
        const glm::vec3 coneAxis(node.ConeAxisAndCosHalf);
        const float cosThetaEmit = glm::dot(coneAxis, toShading);
        const float thetaEmit = std::acos(std::clamp(cosThetaEmit, -1.0f, 1.0f));
        const float thetaO = std::acos(std::clamp(cosO, -1.0f, 1.0f));
        const float thetaU = std::asin(Math::Clamp01(radius / dist));
        const float thetaPrime = std::max(0.0f, thetaEmit - thetaO - thetaU);
        const float thetaE = std::acos(std::clamp(cosE, -1.0f, 1.0f));
        emitWeight = (thetaPrime >= thetaE) ? 0.02f : std::max(std::cos(thetaPrime), 0.02f);
    }

    return flux * geom * nWeight * emitWeight;
}

uint32_t SampleRestirLightBvhCpu(
    std::span<const RestirLightBvhNodeGPU> nodes,
    const glm::vec3& pos,
    const glm::vec3& normal,
    uint32_t& rngState,
    float& outPdf)
{
    outPdf = 1.0f;
    if (nodes.empty())
    {
        outPdf = 0.0f;
        return 0xFFFFFFFFu;
    }

    uint32_t curr = 0u;
    const uint32_t nodeCount = static_cast<uint32_t>(nodes.size());
    for (uint32_t step = 0u; step < 64u && curr < nodeCount; ++step)
    {
        const uint32_t childWord = std::bit_cast<uint32_t>(nodes[curr].BoundsMaxAndChild.w);
        if ((childWord & kLeafBit) != 0u)
            return childWord & ~kLeafBit;

        const uint32_t leftIdx = curr + 1u;
        const uint32_t rightIdx = childWord;
        if (leftIdx >= nodeCount || rightIdx >= nodeCount)
        {
            outPdf = 0.0f;
            return 0xFFFFFFFFu;
        }

        const float wL = EvaluateRestirLightBvhNodeImportanceCpu(nodes[leftIdx], pos, normal);
        const float wR = EvaluateRestirLightBvhNodeImportanceCpu(nodes[rightIdx], pos, normal);
        const float wSum = wL + wR;
        const float pLeft = (wSum > 1e-12f) ? std::clamp(wL / wSum, 1e-4f, 1.0f - 1e-4f) : 0.5f;
        if (Rand01(rngState) < pLeft)
        {
            curr = leftIdx;
            outPdf *= pLeft;
        }
        else
        {
            curr = rightIdx;
            outPdf *= (1.0f - pLeft);
        }
    }

    outPdf = 0.0f;
    return 0xFFFFFFFFu;
}

} // namespace GameEngine::Engine::Renderer
