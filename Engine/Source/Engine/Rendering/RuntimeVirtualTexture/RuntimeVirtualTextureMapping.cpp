#include "Engine/Rendering/RuntimeVirtualTexture/RuntimeVirtualTextureMapping.h"

#include "Mathematics/Interpolation.h"
#include <algorithm>
#include <cmath>

namespace GameEngine::Engine::Renderer
{

RuntimeVirtualTextureMapping::RuntimeVirtualTextureMapping(const RuntimeVirtualTextureDesc& desc)
    : m_Desc(desc)
{
    m_Valid = desc.IsValid();
    if (!m_Valid)
        return;

    m_DimsX = desc.PageCountX * desc.PageSize;
    m_DimsY = desc.PageCountY * desc.PageSize;
    m_MipCount = 1u;
    uint32 width = m_DimsX;
    uint32 height = m_DimsY;
    while (std::max(width, height) > desc.PageSize && m_MipCount < desc.MaxMipLevels)
    {
        width = std::max(1u, (width + 1u) / 2u);
        height = std::max(1u, (height + 1u) / 2u);
        ++m_MipCount;
    }
    if (m_MipCount == 0u)
        m_Valid = false;
}

uint32 RuntimeVirtualTextureMapping::MipWidth(uint32 mip) const
{
    if (!m_Valid || mip >= m_MipCount)
        return 0u;
    const uint32 scale = 1u << mip;
    return std::max(1u, (m_DimsX + scale - 1u) / scale);
}

uint32 RuntimeVirtualTextureMapping::MipHeight(uint32 mip) const
{
    if (!m_Valid || mip >= m_MipCount)
        return 0u;
    const uint32 scale = 1u << mip;
    return std::max(1u, (m_DimsY + scale - 1u) / scale);
}

uint32 RuntimeVirtualTextureMapping::PagesX(uint32 mip) const
{
    const uint32 width = MipWidth(mip);
    return width == 0u ? 0u : (width + m_Desc.PageSize - 1u) / m_Desc.PageSize;
}

uint32 RuntimeVirtualTextureMapping::PagesY(uint32 mip) const
{
    const uint32 height = MipHeight(mip);
    return height == 0u ? 0u : (height + m_Desc.PageSize - 1u) / m_Desc.PageSize;
}

uint32 RuntimeVirtualTextureMapping::TableWordCount() const
{
    if (!m_Valid)
        return 0u;
    uint32 words = kRuntimeVirtualTextureTableHeaderWords + kRuntimeVirtualTextureMipDirectoryWords * m_MipCount;
    for (uint32 mip = 0u; mip < m_MipCount; ++mip)
        words += PagesX(mip) * PagesY(mip);
    return words;
}

Mathematics::Vector2 RuntimeVirtualTextureMapping::WorldToUV(const Mathematics::Vector3& world) const
{
    const Mathematics::Vector3 extent = m_Desc.WorldMax - m_Desc.WorldMin;
    float u = 0.0f;
    float v = 0.0f;
    switch (m_Desc.Projection)
    {
    case RuntimeVirtualTextureProjection::XZ:
        u = (world.x - m_Desc.WorldMin.x) / extent.x;
        v = (world.z - m_Desc.WorldMin.z) / extent.z;
        break;
    case RuntimeVirtualTextureProjection::XY:
        u = (world.x - m_Desc.WorldMin.x) / extent.x;
        v = (world.y - m_Desc.WorldMin.y) / extent.y;
        break;
    case RuntimeVirtualTextureProjection::YZ:
        u = (world.y - m_Desc.WorldMin.y) / extent.y;
        v = (world.z - m_Desc.WorldMin.z) / extent.z;
        break;
    }
    return Mathematics::Vector2(u, v);
}

Mathematics::Vector3 RuntimeVirtualTextureMapping::UVToWorld(const Mathematics::Vector2& uv) const
{
    const Mathematics::Vector3 extent = m_Desc.WorldMax - m_Desc.WorldMin;
    const float u = Math::Clamp01(uv.x);
    const float v = Math::Clamp01(uv.y);
    switch (m_Desc.Projection)
    {
    case RuntimeVirtualTextureProjection::XZ:
        return Mathematics::Vector3(m_Desc.WorldMin.x + u * extent.x, m_Desc.WorldMin.y,
                                    m_Desc.WorldMin.z + v * extent.z);
    case RuntimeVirtualTextureProjection::XY:
        return Mathematics::Vector3(m_Desc.WorldMin.x + u * extent.x, m_Desc.WorldMin.y + v * extent.y,
                                    m_Desc.WorldMin.z);
    case RuntimeVirtualTextureProjection::YZ:
        return Mathematics::Vector3(m_Desc.WorldMin.x, m_Desc.WorldMin.y + u * extent.y,
                                    m_Desc.WorldMin.z + v * extent.z);
    }
    return m_Desc.WorldMin;
}

RuntimeVirtualTexturePageKey RuntimeVirtualTextureMapping::PageForUV(const Mathematics::Vector2& uv,
                                                                     uint32 mip) const
{
    RuntimeVirtualTexturePageKey key{};
    key.Mip = std::min(mip, m_MipCount == 0u ? 0u : m_MipCount - 1u);
    if (!m_Valid)
        return key;
    const uint32 pagesX = PagesX(key.Mip);
    const uint32 pagesY = PagesY(key.Mip);
    const uint32 width = MipWidth(key.Mip);
    const uint32 height = MipHeight(key.Mip);
    const float clampedU = Math::Clamp01(uv.x);
    const float clampedV = Math::Clamp01(uv.y);
    const uint32 texelX = std::min(static_cast<uint32>(clampedU * static_cast<float>(width)),
                                   width > 0u ? width - 1u : 0u);
    const uint32 texelY = std::min(static_cast<uint32>(clampedV * static_cast<float>(height)),
                                   height > 0u ? height - 1u : 0u);
    key.X = std::min(texelX / m_Desc.PageSize, pagesX > 0u ? pagesX - 1u : 0u);
    key.Y = std::min(texelY / m_Desc.PageSize, pagesY > 0u ? pagesY - 1u : 0u);
    return key;
}

RuntimeVirtualTexturePageKey RuntimeVirtualTextureMapping::PageForWorld(
    const Mathematics::Vector3& world, uint32 mip) const
{
    return PageForUV(WorldToUV(world), mip);
}

bool RuntimeVirtualTextureMapping::PageToWorldBounds(const RuntimeVirtualTexturePageKey& key,
                                                     Mathematics::Vector3& outMin,
                                                     Mathematics::Vector3& outMax) const
{
    if (!m_Valid || key.Mip >= m_MipCount || key.X >= PagesX(key.Mip) || key.Y >= PagesY(key.Mip))
        return false;
    const uint32 width = MipWidth(key.Mip);
    const uint32 height = MipHeight(key.Mip);
    const uint32 x0 = key.X * m_Desc.PageSize;
    const uint32 y0 = key.Y * m_Desc.PageSize;
    const uint32 x1 = std::min(width, x0 + m_Desc.PageSize);
    const uint32 y1 = std::min(height, y0 + m_Desc.PageSize);
    const Mathematics::Vector3 extent = m_Desc.WorldMax - m_Desc.WorldMin;
    const float u0 = static_cast<float>(x0) / static_cast<float>(width);
    const float v0 = static_cast<float>(y0) / static_cast<float>(height);
    const float u1 = static_cast<float>(x1) / static_cast<float>(width);
    const float v1 = static_cast<float>(y1) / static_cast<float>(height);
    switch (m_Desc.Projection)
    {
    case RuntimeVirtualTextureProjection::XZ:
        outMin = Mathematics::Vector3(m_Desc.WorldMin.x + u0 * extent.x, m_Desc.WorldMin.y,
                                      m_Desc.WorldMin.z + v0 * extent.z);
        outMax = Mathematics::Vector3(m_Desc.WorldMin.x + u1 * extent.x, m_Desc.WorldMax.y,
                                      m_Desc.WorldMin.z + v1 * extent.z);
        break;
    case RuntimeVirtualTextureProjection::XY:
        outMin = Mathematics::Vector3(m_Desc.WorldMin.x + u0 * extent.x, m_Desc.WorldMin.y + v0 * extent.y,
                                      m_Desc.WorldMin.z);
        outMax = Mathematics::Vector3(m_Desc.WorldMin.x + u1 * extent.x, m_Desc.WorldMin.y + v1 * extent.y,
                                      m_Desc.WorldMax.z);
        break;
    case RuntimeVirtualTextureProjection::YZ:
        outMin = Mathematics::Vector3(m_Desc.WorldMin.x, m_Desc.WorldMin.y + u0 * extent.y,
                                      m_Desc.WorldMin.z + v0 * extent.z);
        outMax = Mathematics::Vector3(m_Desc.WorldMax.x, m_Desc.WorldMin.y + u1 * extent.y,
                                      m_Desc.WorldMin.z + v1 * extent.z);
        break;
    }
    return true;
}

bool RuntimeVirtualTextureMapping::PageRectForWorldBounds(const Mathematics::Vector3& boundsMin,
                                                          const Mathematics::Vector3& boundsMax,
                                                          uint32 mip, uint32& outX0, uint32& outY0,
                                                          uint32& outX1, uint32& outY1) const
{
    if (!m_Valid)
        return false;
    const Mathematics::Vector2 uvMin = WorldToUV(boundsMin);
    const Mathematics::Vector2 uvMax = WorldToUV(boundsMax);
    const Mathematics::Vector2 lo(std::min(uvMin.x, uvMax.x), std::min(uvMin.y, uvMax.y));
    const Mathematics::Vector2 hi(std::max(uvMin.x, uvMax.x), std::max(uvMin.y, uvMax.y));
    if (hi.x < 0.0f || hi.y < 0.0f || lo.x > 1.0f || lo.y > 1.0f)
        return false;
    const RuntimeVirtualTexturePageKey first = PageForUV(lo, mip);
    const RuntimeVirtualTexturePageKey last = PageForUV(hi, mip);
    outX0 = first.X;
    outY0 = first.Y;
    outX1 = last.X;
    outY1 = last.Y;
    return true;
}

bool RuntimeVirtualTextureMapping::PageIntersectsWorldBounds(const RuntimeVirtualTexturePageKey& key,
                                                             const Mathematics::Vector3& boundsMin,
                                                             const Mathematics::Vector3& boundsMax) const
{
    Mathematics::Vector3 pageMin{};
    Mathematics::Vector3 pageMax{};
    if (!PageToWorldBounds(key, pageMin, pageMax))
        return false;
    return pageMax.x >= boundsMin.x && pageMin.x <= boundsMax.x && pageMax.y >= boundsMin.y &&
           pageMin.y <= boundsMax.y && pageMax.z >= boundsMin.z && pageMin.z <= boundsMax.z;
}

float RuntimeVirtualTextureMapping::TexelWorldSize(uint32 mip) const
{
    if (!m_Valid || mip >= m_MipCount)
        return 0.0f;
    const Mathematics::Vector3 extent = m_Desc.WorldMax - m_Desc.WorldMin;
    const float projectedX = m_Desc.Projection == RuntimeVirtualTextureProjection::YZ ? extent.y : extent.x;
    const float projectedY = m_Desc.Projection == RuntimeVirtualTextureProjection::XY ? extent.y : extent.z;
    return std::max(projectedX / static_cast<float>(MipWidth(mip)),
                    projectedY / static_cast<float>(MipHeight(mip)));
}

uint32 RuntimeVirtualTextureMapping::MipForWorldFootprint(float footprintWorld) const
{
    if (!m_Valid || footprintWorld <= 0.0f)
        return 0u;
    uint32 mip = 0u;
    while (mip + 1u < m_MipCount && TexelWorldSize(mip + 1u) <= footprintWorld)
        ++mip;
    return mip;
}

} // namespace GameEngine::Engine::Renderer
