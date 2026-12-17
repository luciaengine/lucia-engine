#include "MetalRasterizationRateMap.h"

#include "MetalDevice.h"

#include "Logger/Logger.h"

#include <Metal/Metal.hpp>

#include <algorithm>

namespace GameEngine::Rendering
{

std::unique_ptr<MetalRasterizationRateMap> MetalRasterizationRateMap::Create(MetalDevice& device,
                                                                             const RasterizationRateMapDesc& desc)
{
    MTL::Device* mtlDevice = device.GetMTLDevice();
    if (mtlDevice == nullptr || !mtlDevice->supportsRasterizationRateMap(1))
        return nullptr;
    if (desc.ScreenWidth == 0u || desc.ScreenHeight == 0u ||
        desc.HorizontalRates.empty() || desc.VerticalRates.empty())
        return nullptr;

    const MTL::Size sampleCount = MTL::Size::Make(desc.HorizontalRates.size(), desc.VerticalRates.size(), 1u);
    MTL::RasterizationRateLayerDescriptor* layerDesc =
        MTL::RasterizationRateLayerDescriptor::alloc()->init(sampleCount, desc.HorizontalRates.data(),
                                                             desc.VerticalRates.data());
    if (layerDesc == nullptr)
        return nullptr;

    MTL::RasterizationRateMapDescriptor* mapDesc = MTL::RasterizationRateMapDescriptor::alloc()->init();
    if (mapDesc == nullptr)
    {
        layerDesc->release();
        return nullptr;
    }
    mapDesc->setScreenSize(MTL::Size::Make(desc.ScreenWidth, desc.ScreenHeight, 1u));
    mapDesc->setLayer(layerDesc, 0u);
    mapDesc->setLabel(NS::String::string("GE.RasterizationRateMap", NS::UTF8StringEncoding));

    NS::SharedPtr<MTL::RasterizationRateMap> map = NS::TransferPtr(mtlDevice->newRasterizationRateMap(mapDesc));
    mapDesc->release();
    layerDesc->release();
    if (!map)
    {
        Logger::Log::Warning("MetalRasterizationRateMap: newRasterizationRateMap({}x{}, samples={}x{}) returned null",
                             desc.ScreenWidth, desc.ScreenHeight, desc.HorizontalRates.size(),
                             desc.VerticalRates.size());
        return nullptr;
    }

    const MTL::Size physSize = map->physicalSize(0u);
    const MTL::SizeAndAlign paramSize = map->parameterBufferSizeAndAlign();
    return std::make_unique<MetalRasterizationRateMap>(
        device, std::move(map), desc.ScreenWidth, desc.ScreenHeight,
        static_cast<uint32_t>(std::max<NS::UInteger>(1u, physSize.width)),
        static_cast<uint32_t>(std::max<NS::UInteger>(1u, physSize.height)),
        static_cast<size_t>(paramSize.size));
}

MetalRasterizationRateMap::MetalRasterizationRateMap(MetalDevice& device, NS::SharedPtr<MTL::RasterizationRateMap> map,
                                                     uint32_t screenWidth, uint32_t screenHeight,
                                                     uint32_t physicalWidth, uint32_t physicalHeight,
                                                     size_t parameterBytes)
    : m_Device(device), m_Map(std::move(map)), m_ScreenWidth(screenWidth), m_ScreenHeight(screenHeight),
      m_PhysicalWidth(physicalWidth), m_PhysicalHeight(physicalHeight), m_ParameterBytes(parameterBytes)
{
}

MetalRasterizationRateMap::~MetalRasterizationRateMap()
{
    if (m_Map)
        m_Device.DeferRelease(m_Map->retain());
}

bool MetalRasterizationRateMap::CopyParameterData(BufferHandle dstBuffer, size_t offsetBytes) const
{
    if (!m_Map || !dstBuffer.IsValid())
        return false;
    MetalBuffer* buffer = m_Device.GetMetalBuffer(dstBuffer);
    if (buffer == nullptr || buffer->buffer == nullptr)
        return false;
    if (offsetBytes + m_ParameterBytes > buffer->buffer->length())
        return false;
    m_Map->copyParameterDataToBuffer(buffer->buffer, static_cast<NS::UInteger>(offsetBytes));
    return true;
}

bool MetalRasterizationRateMap::BuildScreenToPhysicalLut(std::vector<float>& outMapX, std::vector<float>& outMapY) const
{
    if (!m_Map || m_ScreenWidth == 0u || m_ScreenHeight == 0u)
        return false;

    MTL::RasterizationRateMap* map = m_Map.get();
    outMapX.resize(m_ScreenWidth);
    for (uint32_t x = 0u; x < m_ScreenWidth; ++x)
    {
        const MTL::Coordinate2D phys = map->mapScreenToPhysicalCoordinates(
            MTL::Coordinate2D::Make(static_cast<float>(x) + 0.5f, 0.5f), 0u);
        outMapX[x] = phys.x;
    }

    outMapY.resize(m_ScreenHeight);
    for (uint32_t y = 0u; y < m_ScreenHeight; ++y)
    {
        const MTL::Coordinate2D phys = map->mapScreenToPhysicalCoordinates(
            MTL::Coordinate2D::Make(0.5f, static_cast<float>(y) + 0.5f), 0u);
        outMapY[y] = phys.y;
    }
    return true;
}

} // namespace GameEngine::Rendering
