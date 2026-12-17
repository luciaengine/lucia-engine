#pragma once

#include "Rendering/Core/VariableRateShading.h"

#include <Foundation/NSSharedPtr.hpp>

namespace MTL
{
class RasterizationRateMap;
} // namespace MTL

namespace GameEngine::Rendering
{

class MetalDevice;

/// Metal backend implementation of IRasterizationRateMap backed by MTL::RasterizationRateMap.
class MetalRasterizationRateMap final : public IRasterizationRateMap
{
  public:
    static std::unique_ptr<MetalRasterizationRateMap> Create(MetalDevice& device,
                                                             const RasterizationRateMapDesc& desc);

    MetalRasterizationRateMap(MetalDevice& device, NS::SharedPtr<MTL::RasterizationRateMap> map,
                              uint32_t screenWidth, uint32_t screenHeight,
                              uint32_t physicalWidth, uint32_t physicalHeight, size_t parameterBytes);
    ~MetalRasterizationRateMap() override;

    uint32_t ScreenWidth() const override { return m_ScreenWidth; }
    uint32_t ScreenHeight() const override { return m_ScreenHeight; }
    uint32_t PhysicalWidth() const override { return m_PhysicalWidth; }
    uint32_t PhysicalHeight() const override { return m_PhysicalHeight; }
    size_t ParameterDataSizeBytes() const override { return m_ParameterBytes; }
    bool CopyParameterData(BufferHandle dstBuffer, size_t offsetBytes = 0) const override;
    bool BuildScreenToPhysicalLut(std::vector<float>& outMapX, std::vector<float>& outMapY) const override;

    MTL::RasterizationRateMap* GetMTLMap() const { return m_Map.get(); }

  private:
    MetalDevice& m_Device;
    NS::SharedPtr<MTL::RasterizationRateMap> m_Map;
    uint32_t m_ScreenWidth = 0;
    uint32_t m_ScreenHeight = 0;
    uint32_t m_PhysicalWidth = 0;
    uint32_t m_PhysicalHeight = 0;
    size_t m_ParameterBytes = 0;
};

} // namespace GameEngine::Rendering
