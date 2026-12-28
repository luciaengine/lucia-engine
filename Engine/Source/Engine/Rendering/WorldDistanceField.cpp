#include "Engine/Rendering/WorldDistanceField.h"

#include "Engine/Rendering/RenderServices.h"
#include "Mathematics/Interpolation.h"
#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/NamedDescriptorWriter.h"
#include "Rendering/Core/Pipeline/PipelineDescTranslator.h"
#include "Rendering/Materials/MaterialHelper.h"
#include "Rendering/ShaderCache/ShaderPackageIO.h"
#include "Types/Fnv1a.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>

namespace GameEngine::Engine::Renderer
{

using namespace GameEngine::Rendering;

namespace
{

float TypeBits(const WdfPrimitiveType t)
{
    const uint32 raw = static_cast<uint32>(t);
    float bits = 0.0f;
    std::memcpy(&bits, &raw, sizeof(bits));
    return bits;
}

Mathematics::Vector4 InverseQuatVec4(const Mathematics::Quaternion& q)
{
    const glm::quat n = glm::conjugate(glm::normalize(q.GetGLM()));
    return Mathematics::Vector4(n.x, n.y, n.z, n.w);
}

bool LoadComputeShader(IDevice& device, const char* pkgPath, std::vector<uint8_t>& outBytes)
{
    ShaderPackage pkg{};
    std::string err;
    if (!LoadShaderPkg(pkgPath, device.PreferredShaderSource(), pkg, &err))
        return false;
    const auto it = pkg.stageBytes.find("cs");
    if (it == pkg.stageBytes.end() || it->second.empty())
        return false;
    outBytes = it->second;
    return true;
}

} // namespace

std::vector<WdfCascadeGPU> ComputeWdfCascades(
    const Mathematics::Vector3& focusPos,
    const float baseVoxelSize,
    const uint32 resolution,
    const uint32 cascadeCount)
{
    const uint32 clampedRes = std::max(resolution, 4u);
    const uint32 clampedCascades = std::clamp(cascadeCount, 1u, kWdfMaxCascades);
    const float clampedBaseVoxel = std::max(baseVoxelSize, 0.01f);

    std::vector<WdfCascadeGPU> cascades;
    cascades.reserve(clampedCascades);
    for (uint32 c = 0u; c < clampedCascades; ++c)
    {
        const float voxelSize = clampedBaseVoxel * static_cast<float>(1u << c);
        const float halfExtent = 0.5f * static_cast<float>(clampedRes) * voxelSize;
        const Mathematics::Vector3 snappedCenter(
            std::round(focusPos.x / voxelSize) * voxelSize,
            std::round(focusPos.y / voxelSize) * voxelSize,
            std::round(focusPos.z / voxelSize) * voxelSize);
        const Mathematics::Vector3 minWorld = snappedCenter - Mathematics::Vector3(halfExtent, halfExtent, halfExtent);

        WdfCascadeGPU cas{};
        cas.minAndVoxelSize = Mathematics::Vector4(minWorld, voxelSize);
        cas.centerAndExtent = Mathematics::Vector4(snappedCenter, halfExtent);
        cascades.push_back(cas);
    }
    return cascades;
}

WdfPrimitiveGPU MakeWdfSphere(const Mathematics::Vector3& center, const float radius, const float smoothMinK)
{
    WdfPrimitiveGPU p{};
    p.centerAndType = Mathematics::Vector4(center, TypeBits(WdfPrimitiveType::Sphere));
    p.extentAndParam = Mathematics::Vector4(std::max(radius, 0.0f), 0.0f, 0.0f, 0.0f);
    p.blendAndFlags = Mathematics::Vector4(std::max(smoothMinK, 0.0f), 0.0f, 0.0f, 0.0f);
    return p;
}

WdfPrimitiveGPU MakeWdfBox(const Mathematics::Vector3& center, const Mathematics::Vector3& halfExtents,
                           const Mathematics::Quaternion& rotation, const float smoothMinK)
{
    WdfPrimitiveGPU p{};
    p.centerAndType = Mathematics::Vector4(center, TypeBits(WdfPrimitiveType::Box));
    p.extentAndParam = Mathematics::Vector4(halfExtents, 0.0f);
    p.invRotationQuat = InverseQuatVec4(rotation);
    p.blendAndFlags = Mathematics::Vector4(std::max(smoothMinK, 0.0f), 0.0f, 0.0f, 0.0f);
    return p;
}

WdfPrimitiveGPU MakeWdfCapsule(const Mathematics::Vector3& center, const float radius, const float halfHeightY,
                               const Mathematics::Quaternion& rotation, const float smoothMinK)
{
    WdfPrimitiveGPU p{};
    p.centerAndType = Mathematics::Vector4(center, TypeBits(WdfPrimitiveType::Capsule));
    p.extentAndParam = Mathematics::Vector4(std::max(radius, 0.0f), std::max(halfHeightY, 0.0f), 0.0f, 0.0f);
    p.invRotationQuat = InverseQuatVec4(rotation);
    p.blendAndFlags = Mathematics::Vector4(std::max(smoothMinK, 0.0f), 0.0f, 0.0f, 0.0f);
    return p;
}

WdfPrimitiveGPU MakeWdfPlane(const Mathematics::Vector3& point, const Mathematics::Vector3& unitNormal,
                             const float smoothMinK)
{
    const float len = unitNormal.Length();
    const Mathematics::Vector3 n = len > 1e-6f ? (unitNormal / len) : Mathematics::Vector3(0.0f, 1.0f, 0.0f);
    WdfPrimitiveGPU p{};
    p.centerAndType = Mathematics::Vector4(point, TypeBits(WdfPrimitiveType::Plane));
    p.extentAndParam = Mathematics::Vector4(n, 0.0f);
    p.blendAndFlags = Mathematics::Vector4(std::max(smoothMinK, 0.0f), 0.0f, 0.0f, 0.0f);
    return p;
}

WdfPrimitiveGPU MakeWdfMeshSdf(const Mathematics::Vector3& center,
                               const Mathematics::Vector3& worldHalfExtents,
                               const Mathematics::Quaternion& rotation,
                               const uint32 atlasFloatOffset,
                               const uint32 brickResolution,
                               const float minScale,
                               const float smoothMinK)
{
    float offsetBits = 0.0f;
    std::memcpy(&offsetBits, &atlasFloatOffset, sizeof(offsetBits));
    WdfPrimitiveGPU p{};
    p.centerAndType = Mathematics::Vector4(center, TypeBits(WdfPrimitiveType::MeshSdf));
    p.extentAndParam = Mathematics::Vector4(worldHalfExtents, std::max(minScale, 1e-4f));
    p.invRotationQuat = InverseQuatVec4(rotation);
    p.blendAndFlags = Mathematics::Vector4(std::max(smoothMinK, 0.0f), offsetBits,
                                           static_cast<float>(std::max(brickResolution, 2u)), 0.0f);
    return p;
}

namespace
{
float SmoothMinPolyCpu(const float a, const float b, const float k)
{
    if (k <= 1e-5f)
        return std::min(a, b);
    const float h = Math::Clamp01(0.5f + 0.5f * (b - a) / k);
    return b * (1.0f - h) + a * h - k * h * (1.0f - h);
}

Mathematics::Vector3 RotateByQuatVec4(const Mathematics::Vector3& v, const Mathematics::Vector4& q)
{
    const Mathematics::Vector3 u{q.x, q.y, q.z};
    const float s = q.w;
    return u * (2.0f * Mathematics::Vector3::Dot(u, v)) +
           v * (s * s - Mathematics::Vector3::Dot(u, u)) +
           Mathematics::Vector3::Cross(u, v) * (2.0f * s);
}

float EvalPrimitiveCpu(const WdfPrimitiveGPU& prim,
                       const std::span<const float> meshAtlas,
                       const Mathematics::Vector3& worldPos,
                       const float maxDistance)
{
    uint32 ptypeRaw = 0u;
    std::memcpy(&ptypeRaw, &prim.centerAndType.w, sizeof(ptypeRaw));
    const auto ptype = static_cast<WdfPrimitiveType>(ptypeRaw);
    const Mathematics::Vector3 rel = worldPos - Mathematics::Vector3{prim.centerAndType.x, prim.centerAndType.y, prim.centerAndType.z};

    if (ptype == WdfPrimitiveType::Plane)
    {
        const Mathematics::Vector3 n = Mathematics::Vector3{prim.extentAndParam.x, prim.extentAndParam.y, prim.extentAndParam.z}.NormalizeOr({0.0f, 1.0f, 0.0f});
        return Mathematics::Vector3::Dot(rel, n);
    }

    const Mathematics::Vector3 local = RotateByQuatVec4(rel, prim.invRotationQuat);
    if (ptype == WdfPrimitiveType::Sphere)
        return local.Length() - prim.extentAndParam.x;
    if (ptype == WdfPrimitiveType::Box)
    {
        const Mathematics::Vector3 q{
            std::abs(local.x) - prim.extentAndParam.x,
            std::abs(local.y) - prim.extentAndParam.y,
            std::abs(local.z) - prim.extentAndParam.z};
        const float outLen = Mathematics::Vector3{std::max(q.x, 0.0f), std::max(q.y, 0.0f), std::max(q.z, 0.0f)}.Length();
        const float inDist = std::clamp(std::max({q.x, q.y, q.z}), -maxDistance, 0.0f);
        return outLen + inDist;
    }
    if (ptype == WdfPrimitiveType::Capsule)
    {
        const float halfH = std::max(prim.extentAndParam.y, 0.0f);
        const float py = local.y - std::clamp(local.y, -halfH, halfH);
        return Mathematics::Vector3{local.x, py, local.z}.Length() - prim.extentAndParam.x;
    }
    if (ptype == WdfPrimitiveType::MeshSdf)
    {
        const Mathematics::Vector3 halfExt{
            std::max(prim.extentAndParam.x, 1e-4f),
            std::max(prim.extentAndParam.y, 1e-4f),
            std::max(prim.extentAndParam.z, 1e-4f)};
        const float minScale = std::max(prim.extentAndParam.w, 1e-4f);
        uint32 baseOffset = 0u;
        std::memcpy(&baseOffset, &prim.blendAndFlags.y, sizeof(baseOffset));
        const uint32 bRes = std::max(static_cast<uint32>(prim.blendAndFlags.z), 2u);
        const size_t needed = static_cast<size_t>(baseOffset) + static_cast<size_t>(bRes) * bRes * bRes;
        if (needed > meshAtlas.size())
            return maxDistance;

        const Mathematics::Vector3 q{
            std::abs(local.x) - halfExt.x,
            std::abs(local.y) - halfExt.y,
            std::abs(local.z) - halfExt.z};
        const float boxOutside = Mathematics::Vector3{std::max(q.x, 0.0f), std::max(q.y, 0.0f), std::max(q.z, 0.0f)}.Length();
        const float maxF = static_cast<float>(bRes - 1u);
        const float gx = Math::Clamp01((local.x / halfExt.x) * 0.5f + 0.5f) * maxF;
        const float gy = Math::Clamp01((local.y / halfExt.y) * 0.5f + 0.5f) * maxF;
        const float gz = Math::Clamp01((local.z / halfExt.z) * 0.5f + 0.5f) * maxF;
        const uint32 i0x = std::min(static_cast<uint32>(std::floor(gx)), bRes - 1u);
        const uint32 i0y = std::min(static_cast<uint32>(std::floor(gy)), bRes - 1u);
        const uint32 i0z = std::min(static_cast<uint32>(std::floor(gz)), bRes - 1u);
        const uint32 i1x = std::min(i0x + 1u, bRes - 1u);
        const uint32 i1y = std::min(i0y + 1u, bRes - 1u);
        const uint32 i1z = std::min(i0z + 1u, bRes - 1u);
        const float fx = gx - static_cast<float>(i0x);
        const float fy = gy - static_cast<float>(i0y);
        const float fz = gz - static_cast<float>(i0z);
        const size_t slice = static_cast<size_t>(bRes) * bRes;
        auto sample = [&](uint32 x, uint32 y, uint32 z)
        {
            return meshAtlas[static_cast<size_t>(baseOffset) + static_cast<size_t>(z) * slice + static_cast<size_t>(y) * bRes + x];
        };
        const float dx00 = sample(i0x, i0y, i0z) * (1.0f - fx) + sample(i1x, i0y, i0z) * fx;
        const float dx10 = sample(i0x, i1y, i0z) * (1.0f - fx) + sample(i1x, i1y, i0z) * fx;
        const float dx01 = sample(i0x, i0y, i1z) * (1.0f - fx) + sample(i1x, i0y, i1z) * fx;
        const float dx11 = sample(i0x, i1y, i1z) * (1.0f - fx) + sample(i1x, i1y, i1z) * fx;
        const float dxy0 = dx00 * (1.0f - fy) + dx10 * fy;
        const float dxy1 = dx01 * (1.0f - fy) + dx11 * fy;
        const float localSdf = dxy0 * (1.0f - fz) + dxy1 * fz;
        return (boxOutside > 0.0f) ? (boxOutside + std::max(localSdf * minScale, 0.0f)) : (localSdf * minScale);
    }
    return maxDistance;
}
} // namespace

float EvaluateWorldDistanceField(const std::span<const WdfPrimitiveGPU> primitives,
                                 const std::span<const float> meshAtlas,
                                 const Mathematics::Vector3& worldPos,
                                 const float maxDistance)
{
    float minDist = maxDistance;
    for (const WdfPrimitiveGPU& prim : primitives)
    {
        const float d = EvalPrimitiveCpu(prim, meshAtlas, worldPos, maxDistance);
        minDist = SmoothMinPolyCpu(minDist, d, prim.blendAndFlags.x);
    }
    return std::clamp(minDist, -maxDistance, maxDistance);
}

bool SweepWorldDistanceField(const std::span<const WdfPrimitiveGPU> primitives,
                             const std::span<const float> meshAtlas,
                             const Mathematics::Vector3& from,
                             const Mathematics::Vector3& to,
                             const float radius,
                             Mathematics::Vector3& outHitPos,
                             Mathematics::Vector3& outHitNormal)
{
    if (primitives.empty())
        return false;
    const Mathematics::Vector3 delta = to - from;
    const float maxT = delta.Length();
    const float safeR = std::max(radius, 0.0f);
    if (maxT < 1e-6f)
        return false;
    const Mathematics::Vector3 dir = delta / maxT;

    float t = 0.0f;
    constexpr uint32 kMaxSteps = 24u;
    for (uint32 step = 0u; step < kMaxSteps; ++step)
    {
        const Mathematics::Vector3 p = from + dir * t;
        const float d = EvaluateWorldDistanceField(primitives, meshAtlas, p, 32.0f) - safeR;
        if (d <= 0.005f)
        {
            constexpr float kEps = 0.02f;
            const Mathematics::Vector3 grad{
                EvaluateWorldDistanceField(primitives, meshAtlas, p + Mathematics::Vector3{kEps, 0.0f, 0.0f}, 32.0f) -
                    EvaluateWorldDistanceField(primitives, meshAtlas, p - Mathematics::Vector3{kEps, 0.0f, 0.0f}, 32.0f),
                EvaluateWorldDistanceField(primitives, meshAtlas, p + Mathematics::Vector3{0.0f, kEps, 0.0f}, 32.0f) -
                    EvaluateWorldDistanceField(primitives, meshAtlas, p - Mathematics::Vector3{0.0f, kEps, 0.0f}, 32.0f),
                EvaluateWorldDistanceField(primitives, meshAtlas, p + Mathematics::Vector3{0.0f, 0.0f, kEps}, 32.0f) -
                    EvaluateWorldDistanceField(primitives, meshAtlas, p - Mathematics::Vector3{0.0f, 0.0f, kEps}, 32.0f)};
            const Mathematics::Vector3 n = grad.NormalizeOr(dir * -1.0f);
            outHitNormal = n;
            outHitPos = p - n * (d + safeR);
            return true;
        }
        t += std::max(d, 0.01f);
        if (t > maxT)
            break;
    }
    return false;
}

bool WorldDistanceFieldFeature::SweepWorld(const uint64_t worldId,
                                           const Mathematics::Vector3& from,
                                           const Mathematics::Vector3& to,
                                           const float radius,
                                           Mathematics::Vector3& outHitPos,
                                           Mathematics::Vector3& outHitNormal) const
{
    const WorldEntry* entry = m_Worlds.Find(worldId);
    if (!entry || entry->primitives.empty())
        return false;
    return SweepWorldDistanceField(entry->primitives, entry->meshAtlas, from, to, radius, outHitPos, outHitNormal);
}

bool TraceWorldDistanceField(const std::span<const WdfPrimitiveGPU> primitives,
                             const std::span<const float> meshAtlas,
                             const Mathematics::Vector3& origin,
                             const Mathematics::Vector3& direction,
                             const float maxDistance,
                             float& outHitT,
                             Mathematics::Vector3& outHitNormal)
{
    if (primitives.empty() || maxDistance <= 1e-4f)
        return false;
    const float dirLen = direction.Length();
    if (dirLen < 1e-6f)
        return false;
    const Mathematics::Vector3 dir = direction / dirLen;

    float t = 0.0f;
    constexpr uint32 kMaxSteps = 48u;
    for (uint32 step = 0u; step < kMaxSteps; ++step)
    {
        const Mathematics::Vector3 p = origin + dir * t;
        const float d = EvaluateWorldDistanceField(primitives, meshAtlas, p, maxDistance);
        if (d <= 0.005f)
        {
            constexpr float kEps = 0.02f;
            const Mathematics::Vector3 grad{
                EvaluateWorldDistanceField(primitives, meshAtlas, p + Mathematics::Vector3{kEps, 0.0f, 0.0f}, maxDistance) -
                    EvaluateWorldDistanceField(primitives, meshAtlas, p - Mathematics::Vector3{kEps, 0.0f, 0.0f}, maxDistance),
                EvaluateWorldDistanceField(primitives, meshAtlas, p + Mathematics::Vector3{0.0f, kEps, 0.0f}, maxDistance) -
                    EvaluateWorldDistanceField(primitives, meshAtlas, p - Mathematics::Vector3{0.0f, kEps, 0.0f}, maxDistance),
                EvaluateWorldDistanceField(primitives, meshAtlas, p + Mathematics::Vector3{0.0f, 0.0f, kEps}, maxDistance) -
                    EvaluateWorldDistanceField(primitives, meshAtlas, p - Mathematics::Vector3{0.0f, 0.0f, kEps}, maxDistance)};
            outHitT = t;
            outHitNormal = grad.NormalizeOr(dir * -1.0f);
            return true;
        }
        t += std::max(d, 0.02f);
        if (t > maxDistance)
            break;
    }
    return false;
}

bool WorldDistanceFieldFeature::TraceRay(const uint64_t worldId,
                                         const Mathematics::Vector3& origin,
                                         const Mathematics::Vector3& direction,
                                         const float maxDistance,
                                         float& outHitT,
                                         Mathematics::Vector3& outHitNormal) const
{
    const WorldEntry* entry = m_Worlds.Find(worldId);
    if (!entry || entry->primitives.empty())
        return false;
    return TraceWorldDistanceField(entry->primitives, entry->meshAtlas, origin, direction,
                                   maxDistance, outHitT, outHitNormal);
}

float WorldDistanceFieldFeature::EstimateSkyVisibility(const uint64_t worldId,
                                                       const Mathematics::Vector3& worldPos,
                                                       const float maxDistance) const
{
    const WorldEntry* entry = m_Worlds.Find(worldId);
    if (!entry || entry->primitives.empty())
        return 1.0f;

    const Mathematics::Vector3 kDirs[6] = {
        Mathematics::Vector3{0.0f, 1.0f, 0.0f},
        Mathematics::Vector3{0.58f, 0.81f, 0.0f}.NormalizeOr({0.0f, 1.0f, 0.0f}),
        Mathematics::Vector3{-0.58f, 0.81f, 0.0f}.NormalizeOr({0.0f, 1.0f, 0.0f}),
        Mathematics::Vector3{0.0f, 0.81f, 0.58f}.NormalizeOr({0.0f, 1.0f, 0.0f}),
        Mathematics::Vector3{0.0f, 0.81f, -0.58f}.NormalizeOr({0.0f, 1.0f, 0.0f}),
        Mathematics::Vector3{0.41f, 0.65f, 0.41f}.NormalizeOr({0.0f, 1.0f, 0.0f}),
    };
    const float safeMax = std::max(maxDistance, 1.0f);
    float visSum = 0.0f;
    for (const Mathematics::Vector3& dir : kDirs)
    {
        float coneVis = 1.0f;
        float t = 0.25f;
        for (uint32 step = 0u; step < 12u && t < safeMax; ++step)
        {
            const float d = EvaluateWorldDistanceField(entry->primitives, entry->meshAtlas,
                                                         worldPos + dir * t, safeMax);
            const float coneR = std::max(t * 0.45f, 0.15f);
            coneVis = std::min(coneVis, Math::Clamp01(d / coneR));
            if (coneVis <= 0.01f)
                break;
            t += std::max(d * 0.85f, 0.25f);
        }
        visSum += coneVis;
    }
    return Math::Clamp01(visSum / 6.0f);
}

WdfSelectedLocalLights SelectWdfLocalLights(const std::span<const ExtractedLight> lights,
                                            const Mathematics::Vector3& focusPos)
{
#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4324) // WdfLocalLightGPU is 16-byte aligned for GPU upload
#endif
    struct Candidate
    {
        uint32_t Index = 0u;
        float DistSq = 0.0f;
        WdfLocalLightGPU Gpu{};
    };
#if defined(_MSC_VER)
#pragma warning(pop)
#endif
    std::vector<Candidate> candidates;
    const size_t limit = std::min<size_t>(lights.size(), 255u);
    for (size_t i = 0u; i < limit; ++i)
    {
        const ExtractedLight& l = lights[i];
        if (l.type != Components::LightType::Point && l.type != Components::LightType::Spot)
            continue;
        if (l.range <= 0.05f)
            continue;
        const Mathematics::Vector3 pos{
            static_cast<float>(l.positionWS.X),
            static_cast<float>(l.positionWS.Y),
            static_cast<float>(l.positionWS.Z)};
        const Mathematics::Vector3 d = pos - focusPos;
        const float distSq = d.LengthSquared();
        Candidate c{};
        c.Index = static_cast<uint32_t>(i);
        c.DistSq = distSq;
        c.Gpu.posAndRange = Mathematics::Vector4(pos, l.range);
        const float srcRadius = std::clamp(l.areaRadius > 0.01f ? l.areaRadius : 0.25f, 0.05f, 2.0f);
        if (l.type == Components::LightType::Spot)
            c.Gpu.dirAndSourceRadius = Mathematics::Vector4(l.directionWS[0], l.directionWS[1], l.directionWS[2], srcRadius);
        else
            c.Gpu.dirAndSourceRadius = Mathematics::Vector4(0.0f, 0.0f, 0.0f, srcRadius);
        candidates.push_back(c);
    }

    std::sort(candidates.begin(), candidates.end(),
              [](const Candidate& a, const Candidate& b) { return a.DistSq < b.DistSq; });

    WdfSelectedLocalLights out{};
    out.Count = static_cast<uint32_t>(std::min<size_t>(candidates.size(), 4u));
    out.PackedIndices = 0xFFFFFFFFu;
    for (uint32_t s = 0u; s < out.Count; ++s)
    {
        out.Lights[s] = candidates[s].Gpu;
        out.LightIndices[s] = candidates[s].Index;
        out.PackedIndices &= ~(0xFFu << (s * 8u));
        out.PackedIndices |= ((candidates[s].Index & 0xFFu) << (s * 8u));
    }
    return out;
}

WorldDistanceFieldPass::~WorldDistanceFieldPass()
{
    Shutdown();
}

void WorldDistanceFieldPass::Shutdown()
{
    if (m_Device && m_LinearSampler.IsValid())
        m_Device->DestroySampler(m_LinearSampler);
    if (m_Device && m_PointSampler.IsValid())
        m_Device->DestroySampler(m_PointSampler);
    m_LinearSampler = {};
    m_PointSampler = {};
    m_UpdatePipe = {};
    m_DfaoPipe = {};
    m_SunShadowPipe = {};
    m_CombinePipe = {};
    m_DfaoCompositePipe = {};
    m_LocalShadowPipe = {};
    m_DebugPipe = {};
    m_UpdateLayout = {};
    m_TraceLayout = {};
    m_CombineLayout = {};
    m_DfaoCompositeLayout = {};
    m_DebugLayout = {};
    m_CombineMeta.reset();
    m_DfaoCompositeMeta.reset();
    m_Device = nullptr;
    m_Initialized = false;
}

bool WorldDistanceFieldPass::Initialize(IDevice& device)
{
    Shutdown();
    m_Device = &device;

    SamplerDesc sd{};
    sd.minFilter = 1u; // Linear
    sd.magFilter = 1u;
    sd.mipFilter = 0u;
    sd.addressModeU = 2u; // ClampToEdge
    sd.addressModeV = 2u;
    sd.addressModeW = 2u;
    sd.debugName = "WorldDistanceField.LinearClamp";
    m_LinearSampler = device.CreateSampler(sd);
    m_PointSampler = device.CreateSampler(SamplerDesc::PointClamp("WorldDistanceField.PointClamp"));
    if (!m_LinearSampler.IsValid() || !m_PointSampler.IsValid())
    {
        Shutdown();
        return false;
    }

    m_UpdateLayout = {};
    m_UpdateLayout.bindings = {
        {0u, DescriptorType::StorageBuffer, 1u, kShaderStageCompute},
        {1u, DescriptorType::StorageBuffer, 1u, kShaderStageCompute},
        {2u, DescriptorType::StorageBuffer, 1u, kShaderStageCompute},
        {3u, DescriptorType::StorageBuffer, 1u, kShaderStageCompute},
    };
    m_UpdateLayout.bindings[0].storageReadOnly = true;
    m_UpdateLayout.bindings[1].storageReadOnly = true;
    m_UpdateLayout.bindings[3].storageReadOnly = true;
    m_UpdateLayout.debugName = "WorldDFUpdate.Set0";

    m_TraceLayout = {};
    m_TraceLayout.bindings = {
        {0u, DescriptorType::StorageBuffer, 1u, kShaderStageCompute},
        {1u, DescriptorType::StorageBuffer, 1u, kShaderStageCompute},
        {2u, DescriptorType::CombinedImageSampler, 1u, kShaderStageCompute},
        {3u, DescriptorType::CombinedImageSampler, 1u, kShaderStageCompute},
        {4u, DescriptorType::StorageBuffer, 1u, kShaderStageCompute},
        {5u, DescriptorType::StorageImage, 1u, kShaderStageCompute},
    };
    m_TraceLayout.bindings[0].storageReadOnly = true;
    m_TraceLayout.bindings[1].storageReadOnly = true;
    m_TraceLayout.bindings[2].imageDim = 2u;
    m_TraceLayout.bindings[3].imageDim = 2u;
    m_TraceLayout.bindings[4].storageReadOnly = true;
    m_TraceLayout.bindings[5].storageTexelFormat = static_cast<uint32_t>(TextureFormat::R16G16B16A16_FLOAT);
    m_TraceLayout.debugName = "WorldDFTrace.Set0";

    std::vector<uint8_t> updateCs;
    std::vector<uint8_t> dfaoCs;
    std::vector<uint8_t> sunCs;
    std::vector<uint8_t> localCs;
    if (!LoadComputeShader(device, "Shaders/world_df_update.shaderpkg", updateCs) ||
        !LoadComputeShader(device, "Shaders/dfao.shaderpkg", dfaoCs) ||
        !LoadComputeShader(device, "Shaders/sun_far_shadow.shaderpkg", sunCs))
    {
        Shutdown();
        return false;
    }
    if (LoadComputeShader(device, "Shaders/world_df_local_shadow.shaderpkg", localCs))
    {
        PipelineDesc localDesc{};
        localDesc.type = PipelineType::Compute;
        localDesc.computeShader = std::move(localCs);
        localDesc.descriptorSetLayouts.push_back(m_TraceLayout);
        localDesc.debugName = "WorldDFLocalShadow";
        m_LocalShadowPipe = PipelineDescTranslator::InternCompute(device, localDesc);
    }

    m_DebugLayout = {};
    m_DebugLayout.bindings = {
        {0u, DescriptorType::StorageBuffer, 1u, kShaderStageCompute},
        {1u, DescriptorType::StorageBuffer, 1u, kShaderStageCompute},
        {2u, DescriptorType::CombinedImageSampler, 1u, kShaderStageCompute},
        {3u, DescriptorType::CombinedImageSampler, 1u, kShaderStageCompute},
        {4u, DescriptorType::CombinedImageSampler, 1u, kShaderStageCompute},
        {5u, DescriptorType::CombinedImageSampler, 1u, kShaderStageCompute},
        {6u, DescriptorType::StorageBuffer, 1u, kShaderStageCompute},
        {7u, DescriptorType::StorageImage, 1u, kShaderStageCompute},
    };
    m_DebugLayout.bindings[0].storageReadOnly = true;
    m_DebugLayout.bindings[1].storageReadOnly = true;
    m_DebugLayout.bindings[2].imageDim = 2u;
    m_DebugLayout.bindings[3].imageDim = 2u;
    m_DebugLayout.bindings[4].imageDim = 2u;
    m_DebugLayout.bindings[5].imageDim = 2u;
    m_DebugLayout.bindings[6].storageReadOnly = true;
    m_DebugLayout.bindings[7].storageTexelFormat = static_cast<uint32_t>(TextureFormat::R16G16B16A16_FLOAT);
    m_DebugLayout.debugName = "WorldDFDebug.Set0";
    std::vector<uint8_t> debugCs;
    if (LoadComputeShader(device, "Shaders/world_df_debug.shaderpkg", debugCs))
    {
        PipelineDesc dbgDesc{};
        dbgDesc.type = PipelineType::Compute;
        dbgDesc.computeShader = std::move(debugCs);
        dbgDesc.descriptorSetLayouts.push_back(m_DebugLayout);
        dbgDesc.debugName = "WorldDFDebug";
        m_DebugPipe = PipelineDescTranslator::InternCompute(device, dbgDesc);
    }

    PipelineDesc upDesc{};
    upDesc.type = PipelineType::Compute;
    upDesc.computeShader = std::move(updateCs);
    upDesc.descriptorSetLayouts.push_back(m_UpdateLayout);
    upDesc.pushConstantSize = sizeof(UpdatePushConstants);
    upDesc.pushConstantStagesMask = kShaderStageCompute;
    upDesc.debugName = "WorldDFUpdate";
    m_UpdatePipe = PipelineDescTranslator::InternCompute(device, upDesc);

    PipelineDesc dfaoDesc{};
    dfaoDesc.type = PipelineType::Compute;
    dfaoDesc.computeShader = std::move(dfaoCs);
    dfaoDesc.descriptorSetLayouts.push_back(m_TraceLayout);
    dfaoDesc.debugName = "WorldDFAO";
    m_DfaoPipe = PipelineDescTranslator::InternCompute(device, dfaoDesc);

    PipelineDesc sunDesc{};
    sunDesc.type = PipelineType::Compute;
    sunDesc.computeShader = std::move(sunCs);
    sunDesc.descriptorSetLayouts.push_back(m_TraceLayout);
    sunDesc.debugName = "WorldDFSunFarShadow";
    m_SunShadowPipe = PipelineDescTranslator::InternCompute(device, sunDesc);

    ShaderPackage combinePkg{};
    std::string combineErr;
    if (LoadShaderPkg("Shaders/world_df_shadow_combine.shaderpkg", device.PreferredShaderSource(), combinePkg, &combineErr))
    {
        const auto it = combinePkg.stageBytes.find("cs");
        if (it != combinePkg.stageBytes.end() && !it->second.empty())
        {
            m_CombineMeta = std::make_unique<ShaderMeta>(std::move(combinePkg.meta));
            ComputePipelineDesc combineDesc{};
            combineDesc.ComputeShader = std::make_shared<const std::vector<uint8_t>>(std::move(it->second));
            combineDesc.DebugName = "WorldDFShadowCombine";
            auto captureLayout = [this](uint32_t set, DescriptorSetLayoutDesc& layout)
            {
                if (set == 0u)
                    m_CombineLayout = layout;
            };
            if (MaterialHelper::ApplyShaderMetaToComputeDesc(device, *m_CombineMeta, combineDesc,
                                                             MaterialBuilder::MergeMode::Auto,
                                                             {true, 128u}, captureLayout, &combineErr))
            {
                m_CombinePipe = device.InternComputePipeline(std::move(combineDesc));
            }
        }
    }

    ShaderPackage dfaoCompPkg{};
    std::string dfaoCompErr;
    if (LoadShaderPkg("Shaders/world_df_ao_composite.shaderpkg", device.PreferredShaderSource(), dfaoCompPkg, &dfaoCompErr))
    {
        const auto it = dfaoCompPkg.stageBytes.find("cs");
        if (it != dfaoCompPkg.stageBytes.end() && !it->second.empty())
        {
            m_DfaoCompositeMeta = std::make_unique<ShaderMeta>(std::move(dfaoCompPkg.meta));
            ComputePipelineDesc compDesc{};
            compDesc.ComputeShader = std::make_shared<const std::vector<uint8_t>>(std::move(it->second));
            compDesc.DebugName = "WorldDFDfaoComposite";
            auto captureLayout = [this](uint32_t set, DescriptorSetLayoutDesc& layout)
            {
                if (set == 0u)
                    m_DfaoCompositeLayout = layout;
            };
            if (MaterialHelper::ApplyShaderMetaToComputeDesc(device, *m_DfaoCompositeMeta, compDesc,
                                                             MaterialBuilder::MergeMode::Auto,
                                                             {true, 128u}, captureLayout, &dfaoCompErr))
            {
                m_DfaoCompositePipe = device.InternComputePipeline(std::move(compDesc));
            }
        }
    }

    m_Initialized = m_UpdatePipe.IsValid() && m_DfaoPipe.IsValid() && m_SunShadowPipe.IsValid();
    if (!m_Initialized)
        Shutdown();
    return m_Initialized;
}

void WorldDistanceFieldPass::RequestPipelines(IDevice& device)
{
    if (!m_Initialized && !Initialize(device))
        return;
    device.RequestComputePipeline(m_UpdatePipe);
    device.RequestComputePipeline(m_DfaoPipe);
    device.RequestComputePipeline(m_SunShadowPipe);
    if (m_CombinePipe.IsValid())
        device.RequestComputePipeline(m_CombinePipe);
    if (m_DfaoCompositePipe.IsValid())
        device.RequestComputePipeline(m_DfaoCompositePipe);
    if (m_LocalShadowPipe.IsValid())
        device.RequestComputePipeline(m_LocalShadowPipe);
    if (m_DebugPipe.IsValid())
        device.RequestComputePipeline(m_DebugPipe);
}

bool WorldDistanceFieldPass::DeclareUpdate(RenderGraph::RGFrame& frame,
                                           const std::span<const WdfCascadeGPU> cascades,
                                           const std::span<const WdfPrimitiveGPU> primitives,
                                           const uint32 resolution,
                                           const float maxDistance,
                                           const RenderGraph::RGBuffer outCascades,
                                           const RenderGraph::RGBuffer outDistanceField,
                                           const std::span<const float> meshAtlas,
                                           const uint32 dirtyCascadeMask,
                                           const bool uploadCascades)
{
    if (!m_Initialized || !m_Device || cascades.empty() || resolution == 0u ||
        !outCascades.IsValid() || !outDistanceField.IsValid())
        return false;

    const size_t cascadeBytes = cascades.size() * sizeof(WdfCascadeGPU);
    const size_t primBytes = std::max<size_t>(primitives.size() * sizeof(WdfPrimitiveGPU), sizeof(WdfPrimitiveGPU));
    const size_t atlasBytes = std::max<size_t>(meshAtlas.size() * sizeof(float), 16u);
    const RenderGraph::RGUploadRing::Alloc primUpload = frame.AllocUpload(primBytes);
    const RenderGraph::RGUploadRing::Alloc atlasUpload = frame.AllocUpload(atlasBytes);
    if (!primUpload.Valid() || !atlasUpload.Valid())
        return false;

    if (!primitives.empty())
        std::memcpy(primUpload.Ptr, primitives.data(), primitives.size() * sizeof(WdfPrimitiveGPU));
    else
        std::memset(primUpload.Ptr, 0, primBytes);
    if (!meshAtlas.empty())
        std::memcpy(atlasUpload.Ptr, meshAtlas.data(), meshAtlas.size() * sizeof(float));
    else
        std::memset(atlasUpload.Ptr, 0, atlasBytes);

    const uint32 cascadeCount = static_cast<uint32>(cascades.size());
    const uint32 fullMask = cascadeCount >= 32u ? 0xFFFFFFFFu : ((1u << cascadeCount) - 1u);
    const uint32 effectiveDirtyMask = (dirtyCascadeMask & fullMask) & 0xFFu;
    const uint32 packedCascadeAndMask = (cascadeCount & 0xFFu) | (effectiveDirtyMask << 8u);
    const uint32 primitiveCount = static_cast<uint32>(primitives.size());

    bool uploadOk = true;
    if (uploadCascades)
    {
        const RenderGraph::RGUploadRing::Alloc casUpload = frame.AllocUpload(cascadeBytes);
        if (!casUpload.Valid())
            return false;
        std::memcpy(casUpload.Ptr, cascades.data(), cascadeBytes);

        const RenderGraph::RGPass uploadPass = frame.AddPass(
            "WorldDFUploadCascades",
            static_cast<int32_t>(PassPhase::kEarlySetup),
            [outCascades](RenderGraph::RGPassBuilder& builder)
            {
                builder.Write(outCascades, RenderGraph::RGBufferWrite::CopyDst);
            },
            [outCascades, casUpload, cascadeBytes](RenderGraph::RGContext& ctx)
            {
                if (!ctx.Cmd)
                    return;
                const BufferHandle casBuf = ctx.GetBuffer(outCascades);
                if (casBuf.IsValid())
                    ctx.Cmd->CopyBuffer(casUpload.Buffer, casBuf, cascadeBytes, casUpload.Offset, 0u);
            });
        uploadOk = uploadPass.IsValid();
    }

    const RenderGraph::RGPass pass = frame.AddPass(
        "WorldDFUpdate",
        static_cast<int32_t>(PassPhase::kEarlySetup),
        [this, outCascades, outDistanceField](RenderGraph::RGPassBuilder& builder)
        {
            builder.UsePipeline(m_UpdatePipe);
            builder.Read(outCascades, RenderGraph::RGBufferRead::Storage);
            builder.Write(outDistanceField, RenderGraph::RGBufferWrite::Storage);
        },
        [this, outCascades, outDistanceField, primUpload, atlasUpload, atlasBytes, cascadeBytes, resolution, cascadeCount, packedCascadeAndMask, primitiveCount, maxDistance](RenderGraph::RGContext& ctx)
        {
            if (!ctx.Cmd)
                return;

            const BufferHandle casBuf = ctx.GetBuffer(outCascades);
            const BufferHandle dfBuf = ctx.GetBuffer(outDistanceField);
            if (!casBuf.IsValid() || !dfBuf.IsValid())
                return;

            const PipelineHandle pipe = ctx.GetOrCreatePipelineVariant(m_UpdatePipe);
            if (!pipe.IsValid())
                return;

            DescriptorSetDesc dsDesc{};
            dsDesc.layout = m_UpdateLayout;
            dsDesc.transient = true;
            dsDesc.debugName = "WorldDFUpdate.DS0";
            const DescriptorSetHandle ds = m_Device->CreateDescriptorSet(dsDesc);
            if (!ds.IsValid())
                return;

            m_Device->UpdateStorageBufferBinding(ds, 0u, casBuf, 0u, cascadeBytes);
            m_Device->UpdateStorageBufferBinding(ds, 1u, primUpload.Buffer, primUpload.Offset,
                                                 std::max<uint64>(primitiveCount, 1u) * sizeof(WdfPrimitiveGPU));
            m_Device->UpdateStorageBufferBinding(ds, 2u, dfBuf, 0u, 0u);
            m_Device->UpdateStorageBufferBinding(ds, 3u, atlasUpload.Buffer, atlasUpload.Offset, atlasBytes);

            const UpdatePushConstants pc{resolution, packedCascadeAndMask, primitiveCount, std::max(maxDistance, 1.0f)};
            const uint32 groupsX = (((resolution + 1u) / 2u) + 3u) / 4u;
            const uint32 groupsY = (resolution + 3u) / 4u;
            const uint32 groupsZ = (resolution * cascadeCount + 3u) / 4u;
            ctx.Cmd->SetPipeline(pipe);
            ctx.Cmd->BindDescriptorSet(0u, ds, pipe);
            ctx.Cmd->SetPushConstants(pc);
            ctx.Cmd->Dispatch(groupsX, groupsY, groupsZ);
        });
    return uploadOk && pass.IsValid();
}

bool WorldDistanceFieldPass::DeclareDFAO(RenderGraph::RGFrame& frame,
                                         const RenderGraph::RGBuffer cascadesBuf,
                                         const RenderGraph::RGBuffer distanceFieldBuf,
                                         const RenderGraph::RGTexture depthTex,
                                         const RenderGraph::RGTexture normalTex,
                                         const WdfTraceParamsGPU& traceParams,
                                         const uint32 outWidth,
                                         const uint32 outHeight,
                                         const RenderGraph::RGTexture outDfao)
{
    if (!m_Initialized || !m_Device || !cascadesBuf.IsValid() || !distanceFieldBuf.IsValid() ||
        !depthTex.IsValid() || !normalTex.IsValid() || !outDfao.IsValid() ||
        outWidth == 0u || outHeight == 0u)
        return false;

    const RenderGraph::RGUploadRing::Alloc paramsUpload = frame.AllocUpload(sizeof(WdfTraceParamsGPU));
    if (!paramsUpload.Valid())
        return false;
    std::memcpy(paramsUpload.Ptr, &traceParams, sizeof(WdfTraceParamsGPU));

    const RenderGraph::RGPass pass = frame.AddPass(
        "WorldDFAO",
        static_cast<int32_t>(PassPhase::kEarlySetup) + 1,
        [this, cascadesBuf, distanceFieldBuf, depthTex, normalTex, outDfao](RenderGraph::RGPassBuilder& builder)
        {
            builder.UsePipeline(m_DfaoPipe);
            builder.Read(cascadesBuf, RenderGraph::RGBufferRead::Storage);
            builder.Read(distanceFieldBuf, RenderGraph::RGBufferRead::Storage);
            builder.Read(depthTex, RenderGraph::RGTextureRead::SampledCompute);
            builder.Read(normalTex, RenderGraph::RGTextureRead::SampledCompute);
            builder.Write(outDfao, RenderGraph::RGTextureWrite::Storage);
        },
        [this, cascadesBuf, distanceFieldBuf, depthTex, normalTex, outDfao, paramsUpload, outWidth, outHeight](RenderGraph::RGContext& ctx)
        {
            if (!ctx.Cmd)
                return;

            const PipelineHandle pipe = ctx.GetOrCreatePipelineVariant(m_DfaoPipe);
            const BufferHandle casBuf = ctx.GetBuffer(cascadesBuf);
            const BufferHandle dfBuf = ctx.GetBuffer(distanceFieldBuf);
            const TextureHandle dTex = ctx.GetTexture(depthTex);
            const TextureHandle nTex = ctx.GetTexture(normalTex);
            const TextureHandle oTex = ctx.GetTexture(outDfao);
            if (!pipe.IsValid() || !casBuf.IsValid() || !dfBuf.IsValid() ||
                !dTex.IsValid() || !nTex.IsValid() || !oTex.IsValid())
                return;

            DescriptorSetDesc dsDesc{};
            dsDesc.layout = m_TraceLayout;
            dsDesc.transient = true;
            dsDesc.debugName = "WorldDFAO.DS0";
            const DescriptorSetHandle ds = m_Device->CreateDescriptorSet(dsDesc);
            if (!ds.IsValid())
                return;

            m_Device->UpdateStorageBufferBinding(ds, 0u, casBuf, 0u, 0u);
            m_Device->UpdateStorageBufferBinding(ds, 1u, dfBuf, 0u, 0u);
            m_Device->UpdateCombinedImageSamplerBinding(ds, 2u, dTex, m_LinearSampler);
            m_Device->UpdateCombinedImageSamplerBinding(ds, 3u, nTex, m_LinearSampler);
            m_Device->UpdateStorageBufferBinding(ds, 4u, paramsUpload.Buffer, paramsUpload.Offset, sizeof(WdfTraceParamsGPU));
            m_Device->UpdateStorageImageBinding(ds, 5u, oTex);

            ctx.Cmd->SetPipeline(pipe);
            ctx.Cmd->BindDescriptorSet(0u, ds, pipe);
            ctx.Cmd->Dispatch((outWidth + 7u) / 8u, (outHeight + 7u) / 8u, 1u);
        });
    return pass.IsValid();
}

bool WorldDistanceFieldPass::DeclareSunFarShadow(RenderGraph::RGFrame& frame,
                                                 const RenderGraph::RGBuffer cascadesBuf,
                                                 const RenderGraph::RGBuffer distanceFieldBuf,
                                                 const RenderGraph::RGTexture depthTex,
                                                 const RenderGraph::RGTexture normalTex,
                                                 const WdfSunShadowParamsGPU& sunParams,
                                                 const uint32 outWidth,
                                                 const uint32 outHeight,
                                                 const RenderGraph::RGTexture outShadow)
{
    if (!m_Initialized || !m_Device || !cascadesBuf.IsValid() || !distanceFieldBuf.IsValid() ||
        !depthTex.IsValid() || !normalTex.IsValid() || !outShadow.IsValid() ||
        outWidth == 0u || outHeight == 0u)
        return false;

    const RenderGraph::RGUploadRing::Alloc paramsUpload = frame.AllocUpload(sizeof(WdfSunShadowParamsGPU));
    if (!paramsUpload.Valid())
        return false;
    std::memcpy(paramsUpload.Ptr, &sunParams, sizeof(WdfSunShadowParamsGPU));

    const RenderGraph::RGPass pass = frame.AddPass(
        "WorldDFSunFarShadow",
        static_cast<int32_t>(PassPhase::kEarlySetup) + 2,
        [this, cascadesBuf, distanceFieldBuf, depthTex, normalTex, outShadow](RenderGraph::RGPassBuilder& builder)
        {
            builder.UsePipeline(m_SunShadowPipe);
            builder.Read(cascadesBuf, RenderGraph::RGBufferRead::Storage);
            builder.Read(distanceFieldBuf, RenderGraph::RGBufferRead::Storage);
            builder.Read(depthTex, RenderGraph::RGTextureRead::SampledCompute);
            builder.Read(normalTex, RenderGraph::RGTextureRead::SampledCompute);
            builder.Write(outShadow, RenderGraph::RGTextureWrite::Storage);
        },
        [this, cascadesBuf, distanceFieldBuf, depthTex, normalTex, outShadow, paramsUpload, outWidth, outHeight](RenderGraph::RGContext& ctx)
        {
            if (!ctx.Cmd)
                return;

            const PipelineHandle pipe = ctx.GetOrCreatePipelineVariant(m_SunShadowPipe);
            const BufferHandle casBuf = ctx.GetBuffer(cascadesBuf);
            const BufferHandle dfBuf = ctx.GetBuffer(distanceFieldBuf);
            const TextureHandle dTex = ctx.GetTexture(depthTex);
            const TextureHandle nTex = ctx.GetTexture(normalTex);
            const TextureHandle oTex = ctx.GetTexture(outShadow);
            if (!pipe.IsValid() || !casBuf.IsValid() || !dfBuf.IsValid() ||
                !dTex.IsValid() || !nTex.IsValid() || !oTex.IsValid())
                return;

            DescriptorSetDesc dsDesc{};
            dsDesc.layout = m_TraceLayout;
            dsDesc.transient = true;
            dsDesc.debugName = "WorldDFSunFarShadow.DS0";
            const DescriptorSetHandle ds = m_Device->CreateDescriptorSet(dsDesc);
            if (!ds.IsValid())
                return;

            m_Device->UpdateStorageBufferBinding(ds, 0u, casBuf, 0u, 0u);
            m_Device->UpdateStorageBufferBinding(ds, 1u, dfBuf, 0u, 0u);
            m_Device->UpdateCombinedImageSamplerBinding(ds, 2u, dTex, m_LinearSampler);
            m_Device->UpdateCombinedImageSamplerBinding(ds, 3u, nTex, m_LinearSampler);
            m_Device->UpdateStorageBufferBinding(ds, 4u, paramsUpload.Buffer, paramsUpload.Offset, sizeof(WdfSunShadowParamsGPU));
            m_Device->UpdateStorageImageBinding(ds, 5u, oTex);

            ctx.Cmd->SetPipeline(pipe);
            ctx.Cmd->BindDescriptorSet(0u, ds, pipe);
            ctx.Cmd->Dispatch((outWidth + 7u) / 8u, (outHeight + 7u) / 8u, 1u);
        });
    return pass.IsValid();
}

namespace
{
RenderGraph::RGTexture CreateFallbackNormalTex(RenderGraph::RGFrame& frame, uint32_t viewId)
{
    const auto upload = frame.AllocUpload(sizeof(Mathematics::Vector4), 16u);
    if (!upload.Valid())
        return {};
    // Zero-length normal signals sun_far_shadow.comp and dfao.comp to reconstruct geometric normals from depth.
    const Mathematics::Vector4 zeroSentinel{0.0f, 0.0f, 0.0f, 0.0f};
    std::memcpy(upload.Ptr, &zeroSentinel, sizeof(zeroSentinel));

    TextureDesc td{};
    td.width = 1u;
    td.height = 1u;
    td.mipLevels = 1u;
    td.arrayLayers = 1u;
    td.format = static_cast<uint32_t>(TextureFormat::R32G32B32A32_FLOAT);
    td.usage = static_cast<uint32_t>(TextureUsage::ShaderResource | TextureUsage::TransferDst);
    td.debugName = "WorldDF.FallbackNormal";
    const RenderGraph::RGTexture tex =
        frame.CreateTexture(("WorldDF.FallbackNormal." + std::to_string(viewId)).c_str(), td);
    if (!tex.IsValid())
        return {};

    frame.AddPass(
        "WorldDF.FallbackNormalUpload", PassPhase::kEarlySetup,
        [tex](RenderGraph::RGPassBuilder& p) { p.Write(tex, RenderGraph::RGTextureWrite::CopyDst); },
        [upload, tex](RenderGraph::RGContext& ctx)
        {
            if (ctx.Cmd)
                ctx.Cmd->CopyBufferToTextureSubresource(upload.Buffer, ctx.GetTexture(tex), 0u, 0u, 1u, 1u,
                                                       upload.Offset, sizeof(Mathematics::Vector4), 1u, 0u, 0u, 0u,
                                                       ResourceState::CopyDest);
        });
    return tex;
}

RenderGraph::RGTexture CreateDummyMaskTex(RenderGraph::RGFrame& frame)
{
    const auto upload = frame.AllocUpload(sizeof(uint32_t), 16u);
    if (!upload.Valid())
        return {};
    const uint32_t zero = 0u;
    std::memcpy(upload.Ptr, &zero, sizeof(zero));

    TextureDesc td{};
    td.width = 1u;
    td.height = 1u;
    td.mipLevels = 1u;
    td.arrayLayers = 1u;
    td.format = static_cast<uint32_t>(TextureFormat::R32_UINT);
    td.usage = static_cast<uint32_t>(TextureUsage::ShaderResource | TextureUsage::TransferDst);
    td.debugName = "WorldDF.DummyMask";
    const RenderGraph::RGTexture tex = frame.CreateTexture("WorldDF.DummyMask", td);
    if (!tex.IsValid())
        return {};

    frame.AddPass(
        "WorldDF.DummyMaskUpload", PassPhase::kEarlySetup,
        [tex](RenderGraph::RGPassBuilder& p) { p.Write(tex, RenderGraph::RGTextureWrite::CopyDst); },
        [upload, tex](RenderGraph::RGContext& ctx)
        {
            if (ctx.Cmd)
                ctx.Cmd->CopyBufferToTextureSubresource(upload.Buffer, ctx.GetTexture(tex), 0u, 0u, 1u, 1u,
                                                       upload.Offset, sizeof(uint32_t), 1u, 0u, 0u, 0u,
                                                       ResourceState::CopyDest);
        });
    return tex;
}
} // namespace

bool WorldDistanceFieldPass::DeclareCombineShadowMask(RenderGraph::RGFrame& frame,
                                                      const RenderGraph::RGTexture depthTex,
                                                      const RenderGraph::RGTexture wdfShadowTex,
                                                      const RenderGraph::RGTexture existingMaskTex,
                                                      const uint32 outWidth,
                                                      const uint32 outHeight,
                                                      const RenderGraph::RGTexture outMaskTex)
{
    if (!m_Initialized || !m_Device || !m_CombinePipe.IsValid() || !m_CombineMeta ||
        !depthTex.IsValid() || !wdfShadowTex.IsValid() || !outMaskTex.IsValid() ||
        outWidth == 0u || outHeight == 0u)
        return false;

    const bool hasExisting = existingMaskTex.IsValid();
    const RenderGraph::RGTexture boundExisting = hasExisting ? existingMaskTex : CreateDummyMaskTex(frame);
    if (!boundExisting.IsValid())
        return false;

    const RenderGraph::RGPass pass = frame.AddComputePass(
        "WorldDF.CombineShadowMask",
        PassPhase::kDefault,
        [this, depthTex, wdfShadowTex, boundExisting, outMaskTex](RenderGraph::RGPassBuilder& builder)
        {
            builder.UsePipeline(m_CombinePipe);
            builder.Read(depthTex, RenderGraph::RGTextureRead::SampledCompute);
            builder.Read(wdfShadowTex, RenderGraph::RGTextureRead::SampledCompute);
            builder.Read(boundExisting, RenderGraph::RGTextureRead::SampledCompute);
            builder.Write(outMaskTex, RenderGraph::RGTextureWrite::Storage);
        },
        [this, depthTex, wdfShadowTex, boundExisting, outMaskTex, hasExisting, outWidth, outHeight](RenderGraph::RGContext& ctx)
        {
            if (!ctx.Cmd || !m_CombineMeta)
                return;
            const PipelineHandle pipe = ctx.GetOrCreatePipelineVariant(m_CombinePipe);
            const TextureHandle dTex = ctx.GetTexture(depthTex);
            const TextureHandle wTex = ctx.GetTexture(wdfShadowTex);
            const TextureHandle eTex = ctx.GetTexture(boundExisting);
            const TextureHandle oTex = ctx.GetTexture(outMaskTex);
            if (!pipe.IsValid() || !dTex.IsValid() || !wTex.IsValid() || !eTex.IsValid() || !oTex.IsValid())
                return;

            DescriptorSetDesc dsDesc{};
            dsDesc.layout = m_CombineLayout;
            dsDesc.transient = true;
            dsDesc.debugName = "WorldDFShadowCombine.DS0";
            const DescriptorSetHandle ds = m_Device->CreateDescriptorSet(dsDesc);
            if (!ds.IsValid())
                return;

            NamedDescriptorWriter wd(m_Device, ds, *m_CombineMeta, 0u);
            wd.AddCombinedImageSampler("uDepth", dTex, m_PointSampler);
            wd.AddCombinedImageSampler("uWdfShadow", wTex, m_LinearSampler);
            wd.AddCombinedImageSampler("uExistingMask", eTex, m_PointSampler);
            uint32_t outSlot = 0u;
            DescriptorType outType{};
            if (!TryGetSet0BindingByName(*m_CombineMeta, "uOutMask", outSlot, outType))
                return;
            m_Device->UpdateStorageImageBinding(ds, outSlot, oTex);
            wd.Flush();

            const CombinePushConstants pc{hasExisting ? 1u : 0u, 0u, 0u, 0u};
            ctx.Cmd->SetPipeline(pipe);
            ctx.Cmd->SetPushConstants(pc);
            ctx.Cmd->BindDescriptorSet(0u, ds, pipe);
            ctx.Cmd->Dispatch((outWidth + 7u) / 8u, (outHeight + 7u) / 8u, 1u);
        });
    return pass.IsValid();
}

bool WorldDistanceFieldPass::DeclareDfaoComposite(RenderGraph::RGFrame& frame,
                                                  const RenderGraph::RGTexture dfaoTex,
                                                  const RenderGraph::RGTexture existingAoTex,
                                                  const RenderGraph::RGTexture depthTex,
                                                  const float intensity,
                                                  const uint32 outWidth,
                                                  const uint32 outHeight,
                                                  const RenderGraph::RGTexture outAoTex)
{
    if (!m_Initialized || !m_Device || !m_DfaoCompositePipe.IsValid() || !m_DfaoCompositeMeta ||
        !dfaoTex.IsValid() || !depthTex.IsValid() || !outAoTex.IsValid() || outWidth == 0u || outHeight == 0u)
        return false;

    const bool hasExisting = existingAoTex.IsValid();
    const RenderGraph::RGTexture boundAo = hasExisting ? existingAoTex : dfaoTex;

    const RenderGraph::RGPass pass = frame.AddComputePass(
        "WorldDF.DfaoComposite",
        PassPhase::kDefault,
        [this, dfaoTex, boundAo, depthTex, outAoTex, hasExisting](RenderGraph::RGPassBuilder& builder)
        {
            builder.UsePipeline(m_DfaoCompositePipe);
            builder.Read(dfaoTex, RenderGraph::RGTextureRead::SampledCompute);
            builder.Read(depthTex, RenderGraph::RGTextureRead::SampledCompute);
            if (hasExisting)
                builder.Read(boundAo, RenderGraph::RGTextureRead::SampledCompute);
            builder.Write(outAoTex, RenderGraph::RGTextureWrite::Storage);
        },
        [this, dfaoTex, boundAo, depthTex, outAoTex, intensity, hasExisting, outWidth, outHeight](RenderGraph::RGContext& ctx)
        {
            if (!ctx.Cmd || !m_DfaoCompositeMeta)
                return;
            const PipelineHandle pipe = ctx.GetOrCreatePipelineVariant(m_DfaoCompositePipe);
            const TextureHandle dTex = ctx.GetTexture(dfaoTex);
            const TextureHandle bTex = ctx.GetTexture(boundAo);
            const TextureHandle depTex = ctx.GetTexture(depthTex);
            const TextureHandle oTex = ctx.GetTexture(outAoTex);
            if (!pipe.IsValid() || !dTex.IsValid() || !bTex.IsValid() || !depTex.IsValid() || !oTex.IsValid())
                return;

            DescriptorSetDesc dsDesc{};
            dsDesc.layout = m_DfaoCompositeLayout;
            dsDesc.transient = true;
            dsDesc.debugName = "WorldDFDfaoComposite.DS0";
            const DescriptorSetHandle ds = m_Device->CreateDescriptorSet(dsDesc);
            if (!ds.IsValid())
                return;

            NamedDescriptorWriter wd(m_Device, ds, *m_DfaoCompositeMeta, 0u);
            wd.AddCombinedImageSampler("uDfao", dTex, m_LinearSampler);
            wd.AddCombinedImageSampler("uAOIn", bTex, m_LinearSampler);
            wd.AddCombinedImageSampler("uDepth", depTex, m_PointSampler);
            uint32_t outSlot = 0u;
            DescriptorType outType{};
            if (!TryGetSet0BindingByName(*m_DfaoCompositeMeta, "uAOOut", outSlot, outType))
                return;
            m_Device->UpdateStorageImageBinding(ds, outSlot, oTex);
            wd.Flush();

            const DfaoCompositePushConstants pc{Math::Clamp01(intensity), hasExisting ? 1u : 0u, 0u, 0u};
            ctx.Cmd->SetPipeline(pipe);
            ctx.Cmd->SetPushConstants(pc);
            ctx.Cmd->BindDescriptorSet(0u, ds, pipe);
            ctx.Cmd->Dispatch((outWidth + 7u) / 8u, (outHeight + 7u) / 8u, 1u);
        });
    return pass.IsValid();
}

namespace
{
std::pair<uint32_t, uint32_t> ComputeWdfTraceExtent(const uint32_t fullW, const uint32_t fullH)
{
    if (fullW > 64u && fullH > 64u)
        return {(fullW + 1u) / 2u, (fullH + 1u) / 2u};
    return {fullW, fullH};
}

uint64_t ComputeWdfContentHash(const WorldDistanceFieldConfig& cfg,
                               const std::span<const WdfPrimitiveGPU> primitives,
                               const std::span<const float> meshAtlas)
{
    uint64_t h = Hashing::kFnv1a64OffsetBasis;
    h = Hashing::Fnv1a64Value(h, cfg.resolution);
    h = Hashing::Fnv1a64Value(h, cfg.cascadeCount);
    h = Hashing::Fnv1a64Value(h, cfg.baseVoxelSize);
    h = Hashing::Fnv1a64Value(h, cfg.maxDistance);
    h = Hashing::Fnv1a64Value(h, primitives.size());
    if (!primitives.empty())
        h = Hashing::Fnv1a64(primitives.data(), primitives.size_bytes(), h);
    h = Hashing::Fnv1a64Value(h, meshAtlas.size());
    if (!meshAtlas.empty())
        h = Hashing::Fnv1a64(meshAtlas.data(), meshAtlas.size_bytes(), h);
    return h;
}

uint64_t MakeViewClipmapKey(uint64_t worldId, uint32_t viewId)
{
    uint64_t seed = Hashing::Fnv1a64Value(Hashing::kFnv1a64OffsetBasis, worldId);
    return Hashing::Fnv1a64Value(seed, viewId);
}
} // namespace

WorldDistanceFieldFeature::~WorldDistanceFieldFeature()
{
    Shutdown();
}

void WorldDistanceFieldFeature::Shutdown()
{
    m_ViewClipmaps.Clear();
    m_PersistentClipmaps.Clear();
    m_LastLocalShadows.Clear();
    m_Pass.Shutdown();
    m_Device = nullptr;
}

void WorldDistanceFieldFeature::OnDeviceRebuilt(IDevice* device)
{
    m_ViewClipmaps.Clear();
    m_PersistentClipmaps.Clear();
    m_LastLocalShadows.Clear();
    m_Pass.Shutdown();
    m_Device = device;
}

void WorldDistanceFieldFeature::SetWorldPrimitives(const uint64_t worldId,
                                                 std::vector<WdfPrimitiveGPU> primitives,
                                                 const WorldDistanceFieldConfig& config,
                                                 std::vector<float> meshAtlas)
{
    WorldEntry entry{};
    entry.config = config;
    entry.config.resolution = std::clamp(config.resolution, 8u, 128u) & ~1u;
    entry.config.cascadeCount = std::clamp(config.cascadeCount, 1u, kWdfMaxCascades);
    entry.primitives = std::move(primitives);
    entry.meshAtlas = std::move(meshAtlas);
    entry.contentHash = ComputeWdfContentHash(entry.config, entry.primitives, entry.meshAtlas);
    m_Worlds.InsertOrAssign(worldId, std::move(entry));
}

std::span<const WdfPrimitiveGPU> WorldDistanceFieldFeature::GetWorldPrimitives(const uint64_t worldId) const
{
    const WorldEntry* entry = m_Worlds.Find(worldId);
    return entry ? std::span<const WdfPrimitiveGPU>(entry->primitives) : std::span<const WdfPrimitiveGPU>{};
}

std::span<const float> WorldDistanceFieldFeature::GetWorldMeshAtlas(const uint64_t worldId) const
{
    const WorldEntry* entry = m_Worlds.Find(worldId);
    return entry ? std::span<const float>(entry->meshAtlas) : std::span<const float>{};
}

void WorldDistanceFieldFeature::ClearWorld(const uint64_t worldId)
{
    m_Worlds.Erase(worldId);
    std::vector<uint64_t> staleKeys;
    for (const auto& [k, v] : m_PersistentClipmaps)
    {
        if (v.WorldId == worldId)
            staleKeys.push_back(k);
    }
    for (const uint64_t k : staleKeys)
    {
        m_PersistentClipmaps.Erase(k);
        m_ViewClipmaps.Erase(k);
    }
}

bool WorldDistanceFieldFeature::HasWorldData(const uint64_t worldId) const
{
    const WorldEntry* entry = m_Worlds.Find(worldId);
    return entry && !entry->primitives.empty();
}

bool WorldDistanceFieldFeature::DeclareFrame(RenderGraph::RGFrame& frame,
                                           IDevice& device,
                                           const uint64_t worldId,
                                           const uint32_t viewId,
                                           const Mathematics::Vector3& focusPos,
                                           const Mathematics::Matrix4x4& invViewProj,
                                           const Mathematics::Vector3& sunDir,
                                           RenderGraph::RGTexture depthTex,
                                           RenderGraph::RGTexture normalTex,
                                           const uint32_t width,
                                           const uint32_t height,
                                           RenderGraph::RGTexture* outDfao,
                                           RenderGraph::RGTexture* outFarShadow)
{
    const WorldEntry* entry = m_Worlds.Find(worldId);
    if (!entry || entry->primitives.empty() || !depthTex.IsValid() || width == 0u || height == 0u)
        return false;

    if (m_Device != &device)
        OnDeviceRebuilt(&device);
    if (!m_Pass.IsInitialized() && !m_Pass.Initialize(device))
        return false;

    const WorldDistanceFieldConfig& cfg = entry->config;
    const std::vector<WdfCascadeGPU> cascades =
        ComputeWdfCascades(focusPos, cfg.baseVoxelSize, cfg.resolution, cfg.cascadeCount);
    if (cascades.empty())
        return false;

    const size_t casBytes = cascades.size() * sizeof(WdfCascadeGPU);
    const size_t dfBytes = WdfDistanceBufferBytes(cascades.size(), cfg.resolution);

    BufferDesc casDesc{casBytes,
                       static_cast<uint32>(BufferUsage::Storage | BufferUsage::TransferDst),
                       BufferMemoryUsage::DeviceLocal};
    BufferDesc dfDesc{dfBytes, static_cast<uint32>(BufferUsage::Storage), BufferMemoryUsage::DeviceLocal};

    const std::string casName = "WorldDF.Cascades." + std::to_string(worldId);
    const std::string dfName = "WorldDF.Buffer." + std::to_string(worldId);
    const RenderGraph::RGBuffer casRG = frame.CreateBuffer(casName.c_str(), casDesc);
    const RenderGraph::RGBuffer dfRG = frame.CreateBuffer(dfName.c_str(), dfDesc);
    if (!casRG.IsValid() || !dfRG.IsValid())
        return false;

    RenderGraph::RGTexture effectiveNormal = normalTex;
    if (!effectiveNormal.IsValid())
        effectiveNormal = CreateFallbackNormalTex(frame, viewId);
    if (!effectiveNormal.IsValid())
        return false;

    if (!m_Pass.DeclareUpdate(frame, cascades, entry->primitives, cfg.resolution, cfg.maxDistance, casRG, dfRG,
                              entry->meshAtlas))
        return false;

    TextureDesc outDesc{};
    outDesc.width = width;
    outDesc.height = height;
    outDesc.format = static_cast<uint32_t>(TextureFormat::R16G16B16A16_FLOAT);
    outDesc.usage =
        static_cast<uint32>(TextureUsage::UnorderedAccess | TextureUsage::ShaderResource | TextureUsage::TransferSrc);

    const std::string dfaoName = "WorldDF.DFAO." + std::to_string(viewId);
    const RenderGraph::RGTexture dfaoRG = frame.CreateTexture(dfaoName.c_str(), outDesc);
    if (!dfaoRG.IsValid())
        return false;
    frame.RequireTransferUsage(dfaoRG, TextureUsage::TransferSrc);

    WdfTraceParamsGPU traceParams{};
    traceParams.invViewProj = invViewProj;
    traceParams.originAndMaxDist = Mathematics::Vector4(focusPos.x, focusPos.y, focusPos.z, cfg.traceMaxDistance);
    traceParams.params = Mathematics::Vector4(static_cast<float>(cfg.resolution),
                                              static_cast<float>(cascades.size()),
                                              cfg.maxDistance,
                                              cfg.coneBias);
    if (!m_Pass.DeclareDFAO(frame, casRG, dfRG, depthTex, effectiveNormal, traceParams, width, height, dfaoRG))
        return false;
    frame.MarkOutput(dfaoRG);
    if (outDfao)
        *outDfao = dfaoRG;

    if (cfg.traceSunShadow)
    {
        const std::string sunName = "WorldDF.SunShadow." + std::to_string(viewId);
        const RenderGraph::RGTexture sunRG = frame.CreateTexture(sunName.c_str(), outDesc);
        if (sunRG.IsValid())
        {
            WdfSunShadowParamsGPU sunParams{};
            sunParams.invViewProj = invViewProj;
            sunParams.sunDirAndTanAngle = Mathematics::Vector4(sunDir.x, sunDir.y, sunDir.z, cfg.sunTanAngle);
            sunParams.params = Mathematics::Vector4(static_cast<float>(cfg.resolution),
                                                    static_cast<float>(cascades.size()),
                                                    cfg.maxDistance,
                                                    cfg.traceMaxDistance);
            if (m_Pass.DeclareSunFarShadow(frame, casRG, dfRG, depthTex, effectiveNormal, sunParams, width, height, sunRG))
            {
                frame.MarkOutput(sunRG);
                if (outFarShadow)
                    *outFarShadow = sunRG;
            }
        }
    }

    ++m_DispatchedFrameCount;
    return true;
}

void WorldDistanceFieldFeature::RequestPipelines(IDevice& device)
{
    if (m_Device != &device)
        OnDeviceRebuilt(&device);
    m_Pass.RequestPipelines(device);
}

WdfViewClipmapRG WorldDistanceFieldFeature::FindViewClipmap(const RenderGraph::RGFrame& frame,
                                                            const uint64_t worldId,
                                                            const uint32_t viewId) const
{
    const auto* cached = m_ViewClipmaps.Find(MakeViewClipmapKey(worldId, viewId));
    if (!cached || cached->Frame != &frame || cached->FrameIndex != frame.FrameIndex() ||
        cached->WorldId != worldId || cached->ViewId != viewId || !cached->IsValid())
        return {};
    return *cached;
}

namespace
{
uint64_t HashMeshAtlas(const std::span<const float> meshAtlas)
{
    uint64_t h = Hashing::Fnv1a64Value(Hashing::kFnv1a64OffsetBasis, meshAtlas.size());
    if (!meshAtlas.empty())
        h = Hashing::Fnv1a64(meshAtlas.data(), meshAtlas.size_bytes(), h);
    return h;
}

bool PrimitiveBoundsOverlapCascade(const WdfPrimitiveGPU& prim, const WdfCascadeGPU& cas, const float maxDistance)
{
    uint32 ptypeRaw = 0u;
    std::memcpy(&ptypeRaw, &prim.centerAndType.w, sizeof(ptypeRaw));
    const auto ptype = static_cast<WdfPrimitiveType>(ptypeRaw);
    if (ptype == WdfPrimitiveType::Plane)
        return true;

    float boundRadius = 0.0f;
    if (ptype == WdfPrimitiveType::Sphere)
        boundRadius = std::max(prim.extentAndParam.x, 0.0f);
    else if (ptype == WdfPrimitiveType::Capsule)
        boundRadius = std::max(prim.extentAndParam.x, 0.0f) + std::max(prim.extentAndParam.y, 0.0f);
    else
        boundRadius = Mathematics::Vector3{prim.extentAndParam.x, prim.extentAndParam.y, prim.extentAndParam.z}.Length();

    const float halfExt = cas.centerAndExtent.w;
    const float dx = std::max(std::abs(prim.centerAndType.x - cas.centerAndExtent.x) - halfExt, 0.0f);
    const float dy = std::max(std::abs(prim.centerAndType.y - cas.centerAndExtent.y) - halfExt, 0.0f);
    const float dz = std::max(std::abs(prim.centerAndType.z - cas.centerAndExtent.z) - halfExt, 0.0f);
    const float distToBox = std::sqrt(dx * dx + dy * dy + dz * dz) - boundRadius;
    return distToBox <= (maxDistance + std::max(prim.blendAndFlags.x, 0.0f) + 1e-3f);
}
} // namespace

WdfViewClipmapRG WorldDistanceFieldFeature::EnsureViewClipmap(RenderGraph::RGFrame& frame,
                                                              IDevice& device,
                                                              const uint64_t worldId,
                                                              const uint32_t viewId,
                                                              const Mathematics::Vector3& focusPos,
                                                              const float maxTraceDistance)
{
    if (const WdfViewClipmapRG existing = FindViewClipmap(frame, worldId, viewId); existing.IsValid())
        return existing;

    const WorldEntry* entry = m_Worlds.Find(worldId);
    if (!entry || entry->primitives.empty())
        return {};

    if (m_Device != &device)
        OnDeviceRebuilt(&device);
    if (!m_Pass.IsInitialized() && !m_Pass.Initialize(device))
        return {};

    const WorldDistanceFieldConfig& cfg = entry->config;
    const float effectiveMaxTrace = std::clamp(maxTraceDistance, 4.0f, 256.0f);
    const float outerScale = static_cast<float>(1u << (std::clamp(cfg.cascadeCount, 1u, kWdfMaxCascades) - 1u));
    const float halfResMinusMargin = std::max(0.5f * static_cast<float>(cfg.resolution) - 1.5f, 1.0f);
    const float autoBaseVoxel =
        std::clamp((effectiveMaxTrace * 1.1f) / (outerScale * halfResMinusMargin), 0.20f, 1.50f);
    const float effectiveBaseVoxel = cfg.baseVoxelSize > 0.0f ? cfg.baseVoxelSize : autoBaseVoxel;
    const std::vector<WdfCascadeGPU> cascades =
        ComputeWdfCascades(focusPos, effectiveBaseVoxel, cfg.resolution, cfg.cascadeCount);
    if (cascades.empty())
        return {};

    const size_t casBytes = cascades.size() * sizeof(WdfCascadeGPU);
    const size_t dfBytes = WdfDistanceBufferBytes(cascades.size(), cfg.resolution);

    BufferDesc casDesc{casBytes,
                       static_cast<uint32>(BufferUsage::Storage | BufferUsage::TransferDst),
                       BufferMemoryUsage::DeviceLocal};
    BufferDesc dfDesc{dfBytes,
                      static_cast<uint32>(BufferUsage::Storage | BufferUsage::TransferDst),
                      BufferMemoryUsage::DeviceLocal};

    const std::string casName = "WorldDF.SharedCascades." + std::to_string(worldId) + ".V" + std::to_string(viewId);
    const std::string dfName = "WorldDF.SharedBuffer." + std::to_string(worldId) + ".V" + std::to_string(viewId);
    const RenderGraph::RGBuffer casRG = frame.ImportPersistentBuffer(casName.c_str(), casDesc);
    const RenderGraph::RGBuffer dfRG = frame.ImportPersistentBuffer(dfName.c_str(), dfDesc);
    if (!casRG.IsValid() || !dfRG.IsValid())
        return {};

    const BufferHandle casHandle = frame.PhysicalBuffer(casRG);
    const BufferHandle dfHandle = frame.PhysicalBuffer(dfRG);
    const uint64_t key = MakeViewClipmapKey(worldId, viewId);
    const uint64_t meshAtlasHash = HashMeshAtlas(entry->meshAtlas);
    PersistentClipmapState& state = m_PersistentClipmaps.GetOrInsert(key);
    const uint32_t cascadeCount = static_cast<uint32_t>(cascades.size());
    const uint32_t fullMask = cascadeCount >= 32u ? 0xFFFFFFFFu : ((1u << cascadeCount) - 1u);
    uint32_t dirtyMask = 0u;
    bool uploadCascades = false;

    const bool structuralReset = !state.Initialized ||
                                 state.LastCascadesHandle != casHandle ||
                                 state.LastDfHandle != dfHandle ||
                                 state.Resolution != cfg.resolution ||
                                 state.CascadeCount != cascadeCount ||
                                 state.MaxDistance != cfg.maxDistance;
    if (structuralReset)
    {
        dirtyMask = fullMask;
        uploadCascades = true;
    }
    else
    {
        for (uint32_t c = 0u; c < cascadeCount; ++c)
        {
            if (std::memcmp(&cascades[c], &state.LastCascades[c], sizeof(WdfCascadeGPU)) != 0)
            {
                dirtyMask |= (1u << c);
                uploadCascades = true;
            }
        }

        if (state.ContentHash != entry->contentHash)
        {
            if (state.MeshAtlasHash != meshAtlasHash ||
                state.LastPrimitives.size() != entry->primitives.size())
            {
                dirtyMask = fullMask;
            }
            else
            {
                for (size_t i = 0u; i < entry->primitives.size(); ++i)
                {
                    if (std::memcmp(&entry->primitives[i], &state.LastPrimitives[i], sizeof(WdfPrimitiveGPU)) == 0)
                        continue;
                    for (uint32_t c = 0u; c < cascadeCount; ++c)
                    {
                        if ((dirtyMask & (1u << c)) != 0u)
                            continue;
                        if (PrimitiveBoundsOverlapCascade(state.LastPrimitives[i], state.LastCascades[c], cfg.maxDistance) ||
                            PrimitiveBoundsOverlapCascade(entry->primitives[i], cascades[c], cfg.maxDistance))
                        {
                            dirtyMask |= (1u << c);
                        }
                    }
                    if (dirtyMask == fullMask)
                        break;
                }
            }
        }
    }

    if (dirtyMask != 0u)
    {
        if (!m_Pass.DeclareUpdate(frame, cascades, entry->primitives, cfg.resolution, cfg.maxDistance, casRG, dfRG,
                                  entry->meshAtlas, dirtyMask, uploadCascades))
            return {};
        state.WorldId = worldId;
        state.ContentHash = entry->contentHash;
        state.MeshAtlasHash = meshAtlasHash;
        state.Resolution = cfg.resolution;
        state.CascadeCount = cascadeCount;
        state.MaxDistance = cfg.maxDistance;
        state.LastCascadesHandle = casHandle;
        state.LastDfHandle = dfHandle;
        for (uint32_t c = 0u; c < cascadeCount; ++c)
            state.LastCascades[c] = cascades[c];
        state.LastPrimitives = entry->primitives;
        state.Initialized = true;
        ++m_ClipmapBuildCount;
    }
    else
    {
        state.ContentHash = entry->contentHash;
        state.LastPrimitives = entry->primitives;
        ++m_ClipmapCacheHitCount;
    }

    WdfViewClipmapRG out{};
    out.Frame = &frame;
    out.FrameIndex = frame.FrameIndex();
    out.WorldId = worldId;
    out.ViewId = viewId;
    out.CascadesBuf = casRG;
    out.DistanceFieldBuf = dfRG;
    out.Resolution = cfg.resolution;
    out.CascadeCount = cascadeCount;
    out.MaxDistance = cfg.maxDistance;
    out.BaseVoxelSize = effectiveBaseVoxel;
    m_ViewClipmaps.InsertOrAssign(key, out);
    return out;
}

RenderGraph::RGTexture WorldDistanceFieldFeature::DeclareDfaoOverlay(
    RenderGraph::RGFrame& frame,
    IDevice& device,
    const uint64_t worldId,
    const uint32_t viewId,
    const Mathematics::Vector3& focusPos,
    const Mathematics::Matrix4x4& invViewProj,
    const RenderGraph::RGTexture depthTex,
    const RenderGraph::RGTexture existingAoTex,
    const float intensity,
    const float maxTraceDistance,
    const uint32_t width,
    const uint32_t height,
    const RenderGraph::RGTexture normalTex)
{
    if (!depthTex.IsValid() || width == 0u || height == 0u || intensity <= 1e-4f)
        return existingAoTex;

    const WdfViewClipmapRG clipmap =
        EnsureViewClipmap(frame, device, worldId, viewId, focusPos, maxTraceDistance);
    if (!clipmap.IsValid())
        return existingAoTex;

    RenderGraph::RGTexture effectiveNormal = normalTex;
    if (!effectiveNormal.IsValid())
        effectiveNormal = CreateFallbackNormalTex(frame, viewId);
    if (!effectiveNormal.IsValid())
        return existingAoTex;

    const auto [traceW, traceH] = ComputeWdfTraceExtent(width, height);
    TextureDesc dfaoDesc{};
    dfaoDesc.width = traceW;
    dfaoDesc.height = traceH;
    dfaoDesc.depth = dfaoDesc.mipLevels = dfaoDesc.arrayLayers = dfaoDesc.sampleCount = 1u;
    dfaoDesc.format = static_cast<uint32_t>(TextureFormat::R16G16B16A16_FLOAT);
    dfaoDesc.usage = static_cast<uint32_t>(TextureUsage::UnorderedAccess | TextureUsage::ShaderResource);

    TextureDesc aoDesc = dfaoDesc;
    aoDesc.width = width;
    aoDesc.height = height;

    const std::string dfaoName = "WorldDF.DFAO.Overlay." + std::to_string(viewId);
    const RenderGraph::RGTexture dfaoRG = frame.CreateTexture(dfaoName.c_str(), dfaoDesc);
    if (!dfaoRG.IsValid())
        return existingAoTex;

    const float traceDist = std::clamp(maxTraceDistance * 0.25f, 4.0f, 16.0f);
    WdfTraceParamsGPU traceParams{};
    traceParams.invViewProj = invViewProj;
    traceParams.originAndMaxDist = Mathematics::Vector4(focusPos.x, focusPos.y, focusPos.z, traceDist);
    traceParams.params = Mathematics::Vector4(static_cast<float>(clipmap.Resolution),
                                              static_cast<float>(clipmap.CascadeCount),
                                              clipmap.MaxDistance,
                                              0.1f);
    if (!m_Pass.DeclareDFAO(frame, clipmap.CascadesBuf, clipmap.DistanceFieldBuf,
                            depthTex, effectiveNormal, traceParams, traceW, traceH, dfaoRG))
        return existingAoTex;

    const std::string outName = "WorldDF.DFAO.Out.View" + std::to_string(viewId);
    aoDesc.debugName = outName.c_str();
    const RenderGraph::RGTexture outRG = frame.ImportPersistentTexture(outName.c_str(), aoDesc);
    if (!outRG.IsValid() || !frame.PhysicalTexture(outRG).IsValid())
        return existingAoTex;
    if (!m_Pass.DeclareDfaoComposite(frame, dfaoRG, existingAoTex, depthTex, intensity, width, height, outRG))
        return existingAoTex;

    ++m_DispatchedFrameCount;
    return outRG;
}

RenderGraph::RGTexture WorldDistanceFieldFeature::DeclareSunShadowMask(
    RenderGraph::RGFrame& frame,
    IDevice& device,
    const uint64_t worldId,
    const uint32_t viewId,
    const Mathematics::Vector3& focusPos,
    const Mathematics::Matrix4x4& invViewProj,
    const Mathematics::Vector3& sunDir,
    const float sunTanAngle,
    const float maxTraceDistance,
    const RenderGraph::RGTexture depthTex,
    const RenderGraph::RGTexture existingMaskTex,
    const RenderGraph::RGTexture normalTex)
{
    const WorldEntry* entry = m_Worlds.Find(worldId);
    if (!entry || entry->primitives.empty() || !depthTex.IsValid())
        return {};

    const auto source = frame.Graph().ResourceDesc(depthTex.Id);
    if (source.Width == 0u || source.Height == 0u || source.SampleCount > 1u)
        return {};
    if (!device.IsTextureFormatSupported(
            TextureFormat::R32_UINT,
            static_cast<uint32_t>(TextureUsage::UnorderedAccess | TextureUsage::ShaderResource)))
        return {};

    const float effectiveMaxTrace = std::clamp(maxTraceDistance, 4.0f, 256.0f);
    const WdfViewClipmapRG clipmap =
        EnsureViewClipmap(frame, device, worldId, viewId, focusPos, effectiveMaxTrace);
    if (!clipmap.IsValid())
        return {};

    RenderGraph::RGTexture effectiveNormal = normalTex;
    if (!effectiveNormal.IsValid())
        effectiveNormal = CreateFallbackNormalTex(frame, viewId);
    if (!effectiveNormal.IsValid())
        return {};

    const auto [traceW, traceH] = ComputeWdfTraceExtent(source.Width, source.Height);
    TextureDesc sunDesc{};
    sunDesc.width = traceW;
    sunDesc.height = traceH;
    sunDesc.format = static_cast<uint32_t>(TextureFormat::R16G16B16A16_FLOAT);
    sunDesc.usage = static_cast<uint32_t>(TextureUsage::UnorderedAccess | TextureUsage::ShaderResource);
    const std::string sunName = "WorldDF.SunShadow." + std::to_string(viewId);
    const RenderGraph::RGTexture sunRG = frame.CreateTexture(sunName.c_str(), sunDesc);
    if (!sunRG.IsValid())
        return {};

    WdfSunShadowParamsGPU sunParams{};
    sunParams.invViewProj = invViewProj;
    sunParams.sunDirAndTanAngle = Mathematics::Vector4(sunDir.x, sunDir.y, sunDir.z, std::clamp(sunTanAngle, 0.005f, 0.5f));
    sunParams.params = Mathematics::Vector4(static_cast<float>(clipmap.Resolution),
                                            static_cast<float>(clipmap.CascadeCount),
                                            clipmap.MaxDistance,
                                            effectiveMaxTrace);
    if (!m_Pass.DeclareSunFarShadow(frame, clipmap.CascadesBuf, clipmap.DistanceFieldBuf,
                                    depthTex, effectiveNormal, sunParams, traceW, traceH, sunRG))
        return {};

    const std::string maskName = "WorldDF.SunShadowMask.View" + std::to_string(viewId);
    TextureDesc maskDesc{};
    maskDesc.width = source.Width;
    maskDesc.height = source.Height;
    maskDesc.depth = maskDesc.mipLevels = maskDesc.arrayLayers = maskDesc.sampleCount = 1u;
    maskDesc.format = static_cast<uint32_t>(TextureFormat::R32_UINT);
    maskDesc.usage = static_cast<uint32_t>(TextureUsage::UnorderedAccess | TextureUsage::ShaderResource);
    maskDesc.debugName = maskName.c_str();
    const RenderGraph::RGTexture maskRG = frame.ImportPersistentTexture(maskName.c_str(), maskDesc);
    if (!maskRG.IsValid() || !frame.PhysicalTexture(maskRG).IsValid())
        return {};

    if (!m_Pass.DeclareCombineShadowMask(frame, depthTex, sunRG, existingMaskTex, source.Width, source.Height, maskRG))
        return {};

    ++m_DispatchedFrameCount;
    return maskRG;
}

bool WorldDistanceFieldPass::DeclareLocalLightShadows(RenderGraph::RGFrame& frame,
                                                      const RenderGraph::RGBuffer cascadesBuf,
                                                      const RenderGraph::RGBuffer distanceFieldBuf,
                                                      const RenderGraph::RGTexture depthTex,
                                                      const RenderGraph::RGTexture normalTex,
                                                      const WdfLocalShadowParamsGPU& localParams,
                                                      const uint32 outWidth,
                                                      const uint32 outHeight,
                                                      const RenderGraph::RGTexture outLocalShadow)
{
    if (!m_Initialized || !m_Device || !m_LocalShadowPipe.IsValid() || !cascadesBuf.IsValid() ||
        !distanceFieldBuf.IsValid() || !depthTex.IsValid() || !normalTex.IsValid() ||
        !outLocalShadow.IsValid() || outWidth == 0u || outHeight == 0u)
        return false;

    const RenderGraph::RGUploadRing::Alloc paramsUpload = frame.AllocUpload(sizeof(WdfLocalShadowParamsGPU));
    if (!paramsUpload.Valid())
        return false;
    std::memcpy(paramsUpload.Ptr, &localParams, sizeof(WdfLocalShadowParamsGPU));

    const RenderGraph::RGPass pass = frame.AddComputePass(
        "WorldDFLocalShadow",
        PassPhase::kDefault,
        [this, cascadesBuf, distanceFieldBuf, depthTex, normalTex, outLocalShadow](RenderGraph::RGPassBuilder& builder)
        {
            builder.UsePipeline(m_LocalShadowPipe);
            builder.Read(cascadesBuf, RenderGraph::RGBufferRead::Storage);
            builder.Read(distanceFieldBuf, RenderGraph::RGBufferRead::Storage);
            builder.Read(depthTex, RenderGraph::RGTextureRead::SampledCompute);
            builder.Read(normalTex, RenderGraph::RGTextureRead::SampledCompute);
            builder.Write(outLocalShadow, RenderGraph::RGTextureWrite::Storage);
        },
        [this, cascadesBuf, distanceFieldBuf, depthTex, normalTex, outLocalShadow, paramsUpload, outWidth, outHeight](RenderGraph::RGContext& ctx)
        {
            if (!ctx.Cmd)
                return;
            const PipelineHandle pipe = ctx.GetOrCreatePipelineVariant(m_LocalShadowPipe);
            const BufferHandle casBuf = ctx.GetBuffer(cascadesBuf);
            const BufferHandle dfBuf = ctx.GetBuffer(distanceFieldBuf);
            const TextureHandle dTex = ctx.GetTexture(depthTex);
            const TextureHandle nTex = ctx.GetTexture(normalTex);
            const TextureHandle oTex = ctx.GetTexture(outLocalShadow);
            if (!pipe.IsValid() || !casBuf.IsValid() || !dfBuf.IsValid() ||
                !dTex.IsValid() || !nTex.IsValid() || !oTex.IsValid())
                return;

            DescriptorSetDesc dsDesc{};
            dsDesc.layout = m_TraceLayout;
            dsDesc.transient = true;
            dsDesc.debugName = "WorldDFLocalShadow.DS0";
            const DescriptorSetHandle ds = m_Device->CreateDescriptorSet(dsDesc);
            if (!ds.IsValid())
                return;

            m_Device->UpdateStorageBufferBinding(ds, 0u, casBuf, 0u, 0u);
            m_Device->UpdateStorageBufferBinding(ds, 1u, dfBuf, 0u, 0u);
            m_Device->UpdateCombinedImageSamplerBinding(ds, 2u, dTex, m_LinearSampler);
            m_Device->UpdateCombinedImageSamplerBinding(ds, 3u, nTex, m_LinearSampler);
            m_Device->UpdateStorageBufferBinding(ds, 4u, paramsUpload.Buffer, paramsUpload.Offset, sizeof(WdfLocalShadowParamsGPU));
            m_Device->UpdateStorageImageBinding(ds, 5u, oTex);

            ctx.Cmd->SetPipeline(pipe);
            ctx.Cmd->BindDescriptorSet(0u, ds, pipe);
            ctx.Cmd->Dispatch((outWidth + 7u) / 8u, (outHeight + 7u) / 8u, 1u);
        });
    return pass.IsValid();
}

RenderGraph::RGTexture WorldDistanceFieldFeature::EnsureEmptyReceiverMask(
    RenderGraph::RGFrame& frame,
    IDevice& device,
    const uint32_t viewId)
{
    if (!device.IsTextureFormatSupported(
            TextureFormat::R32_UINT,
            static_cast<uint32_t>(TextureUsage::TransferDst | TextureUsage::ShaderResource)))
        return {};
    const std::string name = "WorldDF.EmptyReceiverMask.View" + std::to_string(viewId);
    TextureDesc td{};
    td.width = 1u;
    td.height = 1u;
    td.depth = td.mipLevels = td.arrayLayers = td.sampleCount = 1u;
    td.format = static_cast<uint32_t>(TextureFormat::R32_UINT);
    td.usage = static_cast<uint32_t>(TextureUsage::TransferDst | TextureUsage::ShaderResource);
    td.debugName = name.c_str();
    const RenderGraph::RGTexture tex = frame.ImportPersistentTexture(name.c_str(), td);
    if (!tex.IsValid() || !frame.PhysicalTexture(tex).IsValid())
        return {};

    const auto upload = frame.AllocUpload(sizeof(uint32_t), 16u);
    if (!upload.Valid())
        return {};
    const uint32_t zero = 0u;
    std::memcpy(upload.Ptr, &zero, sizeof(zero));
    frame.AddPass(
        "WorldDF.EmptyReceiverMaskUpload", PassPhase::kEarlySetup,
        [tex](RenderGraph::RGPassBuilder& p) { p.Write(tex, RenderGraph::RGTextureWrite::CopyDst); },
        [upload, tex](RenderGraph::RGContext& ctx)
        {
            if (ctx.Cmd)
                ctx.Cmd->CopyBufferToTextureSubresource(upload.Buffer, ctx.GetTexture(tex), 0u, 0u, 1u, 1u,
                                                       upload.Offset, sizeof(uint32_t), 1u, 0u, 0u, 0u,
                                                       ResourceState::CopyDest);
        });
    return tex;
}

RenderGraph::RGTexture WorldDistanceFieldFeature::DeclareLocalLightShadows(
    RenderGraph::RGFrame& frame,
    IDevice& device,
    const uint64_t worldId,
    const uint32_t viewId,
    const Mathematics::Vector3& focusPos,
    const Mathematics::Matrix4x4& invViewProj,
    const WdfSelectedLocalLights& selectedLights,
    const float maxTraceDistance,
    const RenderGraph::RGTexture depthTex,
    const RenderGraph::RGTexture normalTex)
{
    if (selectedLights.Count == 0u || !depthTex.IsValid())
        return {};
    const auto source = frame.Graph().ResourceDesc(depthTex.Id);
    if (source.Width == 0u || source.Height == 0u || source.SampleCount > 1u)
        return {};

    const WdfViewClipmapRG clipmap =
        EnsureViewClipmap(frame, device, worldId, viewId, focusPos, maxTraceDistance);
    if (!clipmap.IsValid())
        return {};

    RenderGraph::RGTexture effectiveNormal = normalTex;
    if (!effectiveNormal.IsValid())
        effectiveNormal = CreateFallbackNormalTex(frame, viewId);
    if (!effectiveNormal.IsValid())
        return {};

    const auto [traceW, traceH] = ComputeWdfTraceExtent(source.Width, source.Height);
    const std::string outName = "WorldDF.LocalShadow.View" + std::to_string(viewId);
    TextureDesc outDesc{};
    outDesc.width = traceW;
    outDesc.height = traceH;
    outDesc.depth = outDesc.mipLevels = outDesc.arrayLayers = outDesc.sampleCount = 1u;
    outDesc.format = static_cast<uint32_t>(TextureFormat::R16G16B16A16_FLOAT);
    outDesc.usage = static_cast<uint32_t>(TextureUsage::UnorderedAccess | TextureUsage::ShaderResource);
    outDesc.debugName = outName.c_str();
    const RenderGraph::RGTexture outRG = frame.ImportPersistentTexture(outName.c_str(), outDesc);
    if (!outRG.IsValid() || !frame.PhysicalTexture(outRG).IsValid())
        return {};

    WdfLocalShadowParamsGPU localParams{};
    localParams.invViewProj = invViewProj;
    localParams.params = Mathematics::Vector4(static_cast<float>(clipmap.Resolution),
                                              static_cast<float>(clipmap.CascadeCount),
                                              clipmap.MaxDistance,
                                              static_cast<float>(selectedLights.Count));
    for (uint32_t i = 0u; i < 4u; ++i)
        localParams.lights[i] = selectedLights.Lights[i];

    if (!m_Pass.DeclareLocalLightShadows(frame, clipmap.CascadesBuf, clipmap.DistanceFieldBuf,
                                         depthTex, effectiveNormal, localParams,
                                         traceW, traceH, outRG))
        return {};

    m_LastLocalShadows.InsertOrAssign(MakeViewClipmapKey(worldId, viewId),
                                      ViewLocalShadowRG{&frame, frame.FrameIndex(), outRG});
    ++m_DispatchedFrameCount;
    return outRG;
}

bool WorldDistanceFieldPass::DeclareDebugOverlay(RenderGraph::RGFrame& frame,
                                                 const RenderGraph::RGBuffer cascadesBuf,
                                                 const RenderGraph::RGBuffer distanceFieldBuf,
                                                 const RenderGraph::RGTexture sceneColor,
                                                 const RenderGraph::RGTexture depthTex,
                                                 const RenderGraph::RGTexture gtaoTex,
                                                 const RenderGraph::RGTexture localShadowTex,
                                                 const WdfDebugParamsGPU& debugParams,
                                                 const uint32 outWidth,
                                                 const uint32 outHeight,
                                                 const RenderGraph::RGTexture outColor)
{
    if (!m_Initialized || !m_Device || !m_DebugPipe.IsValid() || !cascadesBuf.IsValid() ||
        !distanceFieldBuf.IsValid() || !sceneColor.IsValid() || !depthTex.IsValid() ||
        !outColor.IsValid() || outWidth == 0u || outHeight == 0u)
        return false;

    const RenderGraph::RGTexture boundGtao = gtaoTex.IsValid() ? gtaoTex : sceneColor;
    const RenderGraph::RGTexture boundLocal = localShadowTex.IsValid() ? localShadowTex : sceneColor;
    const RenderGraph::RGUploadRing::Alloc paramsUpload = frame.AllocUpload(sizeof(WdfDebugParamsGPU));
    if (!paramsUpload.Valid())
        return false;
    std::memcpy(paramsUpload.Ptr, &debugParams, sizeof(WdfDebugParamsGPU));

    const RenderGraph::RGPass pass = frame.AddComputePass(
        "WorldDFDebugOverlay",
        PassPhase::kDefault,
        [this, cascadesBuf, distanceFieldBuf, sceneColor, depthTex, boundGtao, boundLocal, outColor](
            RenderGraph::RGPassBuilder& builder)
        {
            builder.UsePipeline(m_DebugPipe);
            builder.Read(cascadesBuf, RenderGraph::RGBufferRead::Storage);
            builder.Read(distanceFieldBuf, RenderGraph::RGBufferRead::Storage);
            builder.Read(sceneColor, RenderGraph::RGTextureRead::SampledCompute);
            builder.Read(depthTex, RenderGraph::RGTextureRead::SampledCompute);
            if (boundGtao.Id != sceneColor.Id)
                builder.Read(boundGtao, RenderGraph::RGTextureRead::SampledCompute);
            if (boundLocal.Id != sceneColor.Id && boundLocal.Id != boundGtao.Id)
                builder.Read(boundLocal, RenderGraph::RGTextureRead::SampledCompute);
            builder.Write(outColor, RenderGraph::RGTextureWrite::Storage);
        },
        [this, cascadesBuf, distanceFieldBuf, sceneColor, depthTex, boundGtao, boundLocal, outColor,
         paramsUpload, outWidth, outHeight](RenderGraph::RGContext& ctx)
        {
            if (!ctx.Cmd)
                return;
            const PipelineHandle pipe = ctx.GetOrCreatePipelineVariant(m_DebugPipe);
            const BufferHandle casBuf = ctx.GetBuffer(cascadesBuf);
            const BufferHandle dfBuf = ctx.GetBuffer(distanceFieldBuf);
            const TextureHandle scTex = ctx.GetTexture(sceneColor);
            const TextureHandle dTex = ctx.GetTexture(depthTex);
            const TextureHandle gTex = ctx.GetTexture(boundGtao);
            const TextureHandle lTex = ctx.GetTexture(boundLocal);
            const TextureHandle oTex = ctx.GetTexture(outColor);
            if (!pipe.IsValid() || !casBuf.IsValid() || !dfBuf.IsValid() || !scTex.IsValid() ||
                !dTex.IsValid() || !gTex.IsValid() || !lTex.IsValid() || !oTex.IsValid())
                return;

            DescriptorSetDesc dsDesc{};
            dsDesc.layout = m_DebugLayout;
            dsDesc.transient = true;
            dsDesc.debugName = "WorldDFDebug.DS0";
            const DescriptorSetHandle ds = m_Device->CreateDescriptorSet(dsDesc);
            if (!ds.IsValid())
                return;

            m_Device->UpdateStorageBufferBinding(ds, 0u, casBuf, 0u, 0u);
            m_Device->UpdateStorageBufferBinding(ds, 1u, dfBuf, 0u, 0u);
            m_Device->UpdateCombinedImageSamplerBinding(ds, 2u, scTex, m_LinearSampler);
            m_Device->UpdateCombinedImageSamplerBinding(ds, 3u, dTex, m_PointSampler);
            m_Device->UpdateCombinedImageSamplerBinding(ds, 4u, gTex, m_LinearSampler);
            m_Device->UpdateCombinedImageSamplerBinding(ds, 5u, lTex, m_LinearSampler);
            m_Device->UpdateStorageBufferBinding(ds, 6u, paramsUpload.Buffer, paramsUpload.Offset,
                                                 sizeof(WdfDebugParamsGPU));
            m_Device->UpdateStorageImageBinding(ds, 7u, oTex);

            ctx.Cmd->SetPipeline(pipe);
            ctx.Cmd->BindDescriptorSet(0u, ds, pipe);
            ctx.Cmd->Dispatch((outWidth + 7u) / 8u, (outHeight + 7u) / 8u, 1u);
        });
    return pass.IsValid();
}

RenderGraph::RGTexture WorldDistanceFieldFeature::DeclareDebugOverlay(
    RenderGraph::RGFrame& frame,
    IDevice& device,
    const uint64_t worldId,
    const uint32_t viewId,
    const Mathematics::Vector3& focusPos,
    const Mathematics::Matrix4x4& invViewProj,
    const RenderGraph::RGTexture sceneColor,
    const RenderGraph::RGTexture depthTex,
    const RenderGraph::RGTexture gtaoTex,
    const uint32_t width,
    const uint32_t height,
    const RenderGraph::RGTexture explicitOut)
{
    if (m_DebugMode == WdfDebugMode::Off || !sceneColor.IsValid() || !depthTex.IsValid() ||
        width == 0u || height == 0u)
        return sceneColor;

    const WdfViewClipmapRG clipmap = EnsureViewClipmap(frame, device, worldId, viewId, focusPos, 48.0f);
    if (!clipmap.IsValid())
        return sceneColor;

    RenderGraph::RGTexture localMask{};
    if (const auto* cached = m_LastLocalShadows.Find(MakeViewClipmapKey(worldId, viewId));
        cached && cached->Frame == &frame && cached->FrameIndex == frame.FrameIndex())
    {
        localMask = cached->Mask;
    }

    RenderGraph::RGTexture outRG = explicitOut;
    if (!outRG.IsValid())
    {
        TextureDesc od{};
        od.width = width;
        od.height = height;
        od.depth = od.mipLevels = od.arrayLayers = od.sampleCount = 1u;
        od.format = static_cast<uint32_t>(TextureFormat::R16G16B16A16_FLOAT);
        od.usage = static_cast<uint32_t>(TextureUsage::UnorderedAccess | TextureUsage::ShaderResource);
        const std::string outName = "WorldDF.DebugOverlay." + std::to_string(viewId);
        outRG = frame.CreateTexture(outName.c_str(), od);
    }
    if (!outRG.IsValid())
        return sceneColor;

    WdfDebugParamsGPU params{};
    params.invViewProj = invViewProj;
    params.params = Mathematics::Vector4(static_cast<float>(clipmap.Resolution),
                                         static_cast<float>(clipmap.CascadeCount),
                                         clipmap.MaxDistance,
                                         static_cast<float>(static_cast<uint8_t>(m_DebugMode)));
    if (!m_Pass.DeclareDebugOverlay(frame, clipmap.CascadesBuf, clipmap.DistanceFieldBuf,
                                    sceneColor, depthTex, gtaoTex, localMask, params, width, height, outRG))
        return sceneColor;

    return outRG;
}

} // namespace GameEngine::Engine::Renderer
