#include "Rendering/RayTracing/RTReflectionsSettings.h"

#include "Mathematics/Interpolation.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace GameEngine
{
namespace Rendering
{

ReflectionMode ResolveEffectiveReflectionMode(ReflectionMode requested, bool deviceSupportsRayTracing)
{
    if (!deviceSupportsRayTracing &&
        (requested == ReflectionMode::RayTraced || requested == ReflectionMode::Hybrid))
    {
        return ReflectionMode::ScreenSpace;
    }
    return requested;
}

bool ShouldTraceReflectionRay(float32 roughness, const RTReflectionsConfig& config)
{
    return roughness <= Math::Clamp01(config.RoughnessCutoff);
}

Mathematics::Vector3 SampleGGXVndfReflectionDir(const Mathematics::Vector3& viewDirWS,
                                               const Mathematics::Vector3& normalWS,
                                               float32 roughness,
                                               float32 u1,
                                               float32 u2)
{
    const Mathematics::Vector3 N = normalWS.NormalizeOr({0.0f, 1.0f, 0.0f});
    const Mathematics::Vector3 V = viewDirWS.NormalizeOr(N);
    const float32 alpha = std::max(roughness * roughness, 1.0e-3f);

    const Mathematics::Vector3 ref =
        (std::abs(N.y) < 0.99f) ? Mathematics::Vector3{0.0f, 1.0f, 0.0f} : Mathematics::Vector3{1.0f, 0.0f, 0.0f};
    const Mathematics::Vector3 T = Mathematics::Vector3::Cross(ref, N).NormalizeOr({1.0f, 0.0f, 0.0f});
    const Mathematics::Vector3 B = Mathematics::Vector3::Cross(N, T).NormalizeOr({0.0f, 0.0f, 1.0f});

    // Transform view vector into tangent frame where N = +Z
    const Mathematics::Vector3 Vlocal(
        Mathematics::Vector3::Dot(V, T),
        Mathematics::Vector3::Dot(V, B),
        std::max(Mathematics::Vector3::Dot(V, N), 1.0e-4f));

    // Stretch view vector for anisotropic/isotropic GGX ellipsoid
    const Mathematics::Vector3 Vh = Mathematics::Vector3(alpha * Vlocal.x, alpha * Vlocal.y, Vlocal.z).Normalize();

    const float32 lensq = Vh.x * Vh.x + Vh.y * Vh.y;
    const Mathematics::Vector3 T1 =
        (lensq > 0.0f) ? Mathematics::Vector3(-Vh.y, Vh.x, 0.0f) * (1.0f / std::sqrt(lensq))
                       : Mathematics::Vector3(1.0f, 0.0f, 0.0f);
    const Mathematics::Vector3 T2 = Mathematics::Vector3::Cross(Vh, T1);

    const float32 r = std::sqrt(std::clamp(u1, 1.0e-6f, 0.999999f));
    const float32 phi = 2.0f * std::numbers::pi_v<float32> * Math::Clamp01(u2);
    const float32 t1 = r * std::cos(phi);
    float32 t2 = r * std::sin(phi);
    const float32 s = 0.5f * (1.0f + Vh.z);
    t2 = (1.0f - s) * std::sqrt(std::max(0.0f, 1.0f - t1 * t1)) + s * t2;

    const Mathematics::Vector3 Nh =
        T1 * t1 + T2 * t2 + Vh * std::sqrt(std::max(0.0f, 1.0f - t1 * t1 - t2 * t2));
    const Mathematics::Vector3 Hlocal =
        Mathematics::Vector3(alpha * Nh.x, alpha * Nh.y, std::max(0.0f, Nh.z)).Normalize();

    const Mathematics::Vector3 H = (T * Hlocal.x + B * Hlocal.y + N * Hlocal.z).Normalize();
    const float32 vDotH = Mathematics::Vector3::Dot(V, H);
    const Mathematics::Vector3 L = (H * (2.0f * vDotH) - V).Normalize();

    // If grazing sample dips beneath geometric normal, mirror reflection over N cleanly.
    if (Mathematics::Vector3::Dot(L, N) <= 0.0f)
    {
        const float32 vDotN = Mathematics::Vector3::Dot(V, N);
        return (N * (2.0f * vDotN) - V).Normalize();
    }
    return L;
}

} // namespace Rendering
} // namespace GameEngine
