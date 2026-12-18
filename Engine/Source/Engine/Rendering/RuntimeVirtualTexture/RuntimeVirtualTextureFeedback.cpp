#include "RuntimeVirtualTextureFeedback.h"

#include "Engine/Rendering/MeshLODThresholds.h"
#include "Engine/Rendering/RuntimeVirtualTexture/RuntimeVirtualTextureMapping.h"
#include "Engine/Rendering/ViewLodPolicy.h"
#include "Rendering/Camera/CameraTypes.h"
#include "Rendering/Common/Frustum.h"

#include <algorithm>
#include <array>

namespace GameEngine::Engine::Renderer
{
struct RuntimeVirtualTextureFeedback::View
{
    const RuntimeVirtualTextureMapping& Mapping;
    Rendering::LodProjection Projection;
    Mathematics::Vector3 Eye;
    std::array<Mathematics::Vector4, 6> Planes{};
};

void RuntimeVirtualTextureFeedback::Enqueue(const View& view, RuntimeVirtualTexturePageKey key)
{
    Mathematics::Vector3 lo, hi;
    if (!view.Mapping.PageToWorldBounds(key, lo, hi) || !Rendering::TestAabbFrustum(lo, hi, view.Planes.data()))
        return;
    const Mathematics::Vector3 closest{std::clamp(view.Eye.x, lo.x, hi.x), std::clamp(view.Eye.y, lo.y, hi.y),
                                       std::clamp(view.Eye.z, lo.z, hi.z)};
    const float distance = (closest - view.Eye).Length();
    if (m_Range > 0.0f && distance > m_Range)
        return;
    const float pixels = view.Projection.ScaleY > 0.0f
        ? view.Projection.Coverage(view.Mapping.TexelWorldSize(key.Mip), distance) * 0.5f * m_Height
        : static_cast<float>(1u << key.Mip) * 2.0f;
    const auto center = (lo + hi) * 0.5f;
    const auto clip = m_ViewProjection.Transform(Mathematics::Vector4(center, 1.0f));
    const float w2 = std::max(clip.w * clip.w, 1.0e-8f);
    const float priority = pixels * w2 / ((1u << key.Mip) * (w2 + clip.x * clip.x + clip.y * clip.y));
    m_Queue.push_back({key, priority, pixels});
    std::push_heap(m_Queue.begin(), m_Queue.end());
}

void RuntimeVirtualTextureFeedback::Update(const RuntimeVirtualTextureMapping& mapping,
                                           const Rendering::CameraData& camera,
                                           uint32 viewportHeight, float cullingRange)
{
    const uint32 height = viewportHeight ? viewportHeight : Rendering::kLodSseFallbackViewportH;
    if (m_Height == height && m_ViewProjection == camera.viewProj && m_Projection == camera.proj &&
        m_Range == cullingRange && m_Eye.x == camera.cameraPos.x && m_Eye.y == camera.cameraPos.y &&
        m_Eye.z == camera.cameraPos.z && m_Eye.w == camera.cameraPos.w)
        return;
    m_Height = height;
    m_ViewProjection = camera.viewProj;
    m_Eye = camera.cameraPos;
    m_Projection = camera.proj;
    m_Range = cullingRange;
    m_Queue.clear();
    m_Pages.clear();
    m_Parents.clear();

    View view{mapping, ViewLodPolicy::Projection(camera), {m_Eye.x, m_Eye.y, m_Eye.z}};
    Rendering::ExtractFrustumPlanes(camera.viewProj, view.Planes.data());
    const uint32 capacity = mapping.Desc().PhysicalPages;
    const uint32 tail = mapping.MipCount() - 1u;
    for (uint32 y = 0; y < mapping.PagesY(tail); ++y)
        for (uint32 x = 0; x < mapping.PagesX(tail); ++x)
            Enqueue(view, {tail, x, y});

    // Keep a visible tail even in a two-layer cache. Refine the most undersampled
    // tiles first, then use spare layers for intermediate fallback levels.
    while (!m_Queue.empty() && m_Pages.size() < capacity)
    {
        std::pop_heap(m_Queue.begin(), m_Queue.end());
        const Candidate tile = m_Queue.back();
        m_Queue.pop_back();
        const auto key = tile.Key;
        const bool refine = key.Mip > 0u && tile.PixelsPerTexel > 1.0f;
        if (key.Mip == tail || !refine)
            m_Pages.push_back(key);
        else
            m_Parents.push_back(key);
        if (!refine)
            continue;
        for (uint32 y = 0; y < 2; ++y)
            for (uint32 x = 0; x < 2; ++x)
                Enqueue(view, {key.Mip - 1u, key.X * 2u + x, key.Y * 2u + y});
    }
    for (const auto& parent : m_Parents)
    {
        if (m_Pages.size() == capacity)
            break;
        m_Pages.push_back(parent);
    }
}
} // namespace GameEngine::Engine::Renderer
