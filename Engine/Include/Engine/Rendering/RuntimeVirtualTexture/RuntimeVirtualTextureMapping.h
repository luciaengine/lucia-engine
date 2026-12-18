#pragma once

#include "Engine/Rendering/RuntimeVirtualTexture/RuntimeVirtualTextureTypes.h"
#include "Mathematics/Vector2.h"
#include "Mathematics/Vector3.h"

namespace GameEngine::Engine::Renderer
{

/// World-to-page mapping of one runtime virtual texture volume. It owns only the geometry of the
/// projection: world bounds, projection axis, mip dimensions, page grid, and page coverage queries.
class RuntimeVirtualTextureMapping
{
  public:
    RuntimeVirtualTextureMapping() = default;
    explicit RuntimeVirtualTextureMapping(const RuntimeVirtualTextureDesc& desc);

    bool IsValid() const { return m_Valid; }
    const RuntimeVirtualTextureDesc& Desc() const { return m_Desc; }
    uint32 MipCount() const { return m_MipCount; }
    uint32 MipWidth(uint32 mip) const;
    uint32 MipHeight(uint32 mip) const;
    uint32 PagesX(uint32 mip) const;
    uint32 PagesY(uint32 mip) const;
    uint32 PhysicalSize() const { return m_Desc.PageSize + 2u * m_Desc.Gutter; }
    uint32 TableWordCount() const;

    Mathematics::Vector2 WorldToUV(const Mathematics::Vector3& world) const;
    Mathematics::Vector3 UVToWorld(const Mathematics::Vector2& uv) const;
    RuntimeVirtualTexturePageKey PageForUV(const Mathematics::Vector2& uv, uint32 mip) const;
    RuntimeVirtualTexturePageKey PageForWorld(const Mathematics::Vector3& world, uint32 mip) const;
    bool PageToWorldBounds(const RuntimeVirtualTexturePageKey& key, Mathematics::Vector3& outMin,
                           Mathematics::Vector3& outMax) const;
    bool PageRectForWorldBounds(const Mathematics::Vector3& boundsMin,
                                const Mathematics::Vector3& boundsMax, uint32 mip,
                                uint32& outX0, uint32& outY0, uint32& outX1, uint32& outY1) const;
    bool PageIntersectsWorldBounds(const RuntimeVirtualTexturePageKey& key,
                                   const Mathematics::Vector3& boundsMin,
                                   const Mathematics::Vector3& boundsMax) const;
    float TexelWorldSize(uint32 mip) const;
    uint32 MipForWorldFootprint(float footprintWorld) const;

  private:
    RuntimeVirtualTextureDesc m_Desc{};
    bool m_Valid = false;
    uint32 m_MipCount = 0u;
    uint32 m_DimsX = 0u;
    uint32 m_DimsY = 0u;
};

} // namespace GameEngine::Engine::Renderer
