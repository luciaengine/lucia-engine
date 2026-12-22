#include "TerrainECS/GrassWindVolumeRing.h"
#include "TerrainECS/GrassInteractionVolumeGPU.h"

#include <type_traits>

#include "Rendering/Core/Device.h"

#include <algorithm>
#include <cstring>

namespace GameEngine
{
namespace
{

template <typename Record>
Rendering::BufferHandle CreateUploadStorageBuffer(Rendering::IDevice& device, uint32 recordCount,
                                                  const char* debugName)
{
    Rendering::BufferDesc desc{};
    desc.size = static_cast<size_t>(recordCount) * sizeof(Record);
    desc.usage = static_cast<uint32>(Rendering::BufferUsage::Storage);
    desc.memoryUsage = Rendering::BufferMemoryUsage::Upload;
    desc.persistent = true;
    if constexpr (std::is_same_v<Record, TerrainECS::GrassInteractionVolumeGPU>)
        desc.debugName = "TerrainGrass_InteractionVolumes";
    else
        desc.debugName = debugName;
    return device.CreateBuffer(desc);
}

} // namespace

template <typename Record>
void GrassVolumeRing<Record>::EnsureZeroRecord(Rendering::IDevice& device)
{
    if (m_ZeroRecord.IsValid())
        return;
    m_ZeroRecord = CreateUploadStorageBuffer<Record>(device, 1u, "TerrainGrass_WindVolumesNone");
    if (!m_ZeroRecord.IsValid())
        return;
    if (void* mapped = device.MapBuffer(m_ZeroRecord))
    {
        const Record empty{};
        std::memcpy(mapped, &empty, sizeof(empty));
        device.UnmapBuffer(m_ZeroRecord);
    }
}

template <typename Record>
void GrassVolumeRing<Record>::Initialize(Rendering::IDevice& device)
{
    EnsureZeroRecord(device);
}

template <typename Record>
void GrassVolumeRing<Record>::Upload(Rendering::IDevice& device, uint32 slot,
                                 const Record* volumes, uint32 count)
{
    EnsureZeroRecord(device);

    Element& element = m_Elements[slot % kSlots];
    // Reset first so a failed upload publishes "no volumes" rather than last frame's count
    // against whatever bytes the buffer holds.
    element.Count = 0;

    const uint32 recordCount = volumes ? count : 0u;
    const uint32 requiredCapacity = std::max(1u, recordCount);
    if (requiredCapacity > element.Capacity || !element.Buffer.IsValid())
    {
        // The device defers the destroy past the frames in flight.
        if (element.Buffer.IsValid())
            device.DestroyBuffer(element.Buffer);
        element.Buffer = CreateUploadStorageBuffer<Record>(device, requiredCapacity, "TerrainGrass_WindVolumes");
        element.Capacity = element.Buffer.IsValid() ? requiredCapacity : 0u;
    }
    if (!element.Buffer.IsValid())
        return;

    void* mapped = device.MapBuffer(element.Buffer);
    if (!mapped)
    {
        // Buffer(slot) answers with the zero record until a later upload succeeds.
        device.DestroyBuffer(element.Buffer);
        element.Buffer = {};
        element.Capacity = 0;
        return;
    }
    const Record empty{};
    std::memcpy(mapped, recordCount ? volumes : &empty,
                static_cast<size_t>(requiredCapacity) * sizeof(Record));
    device.UnmapBuffer(element.Buffer);
    element.Count = recordCount;
}

template <typename Record>
Rendering::BufferHandle GrassVolumeRing<Record>::Buffer(uint32 slot) const
{
    const Element& element = m_Elements[slot % kSlots];
    return element.Buffer.IsValid() ? element.Buffer : m_ZeroRecord;
}

template <typename Record>
void GrassVolumeRing<Record>::Destroy(Rendering::IDevice& device)
{
    for (Element& element : m_Elements)
    {
        if (element.Buffer.IsValid())
            device.DestroyBuffer(element.Buffer);
        element = {};
    }
    if (m_ZeroRecord.IsValid())
        device.DestroyBuffer(m_ZeroRecord);
    m_ZeroRecord = {};
}

template <typename Record>
void GrassVolumeRing<Record>::ForgetAfterDeviceRebuild()
{
    for (Element& element : m_Elements)
        element = {};
    m_ZeroRecord = {};
}

// The DLL export filter omits template members. Export the two out-of-line
// wind operations used outside Engine without exporting private handle types.
#if defined(_WIN32)
template __declspec(dllexport) void GrassVolumeRing<Rendering::WindVolumeGPU>::Upload(
    Rendering::IDevice&, uint32, const Rendering::WindVolumeGPU*, uint32);
template __declspec(dllexport) Rendering::BufferHandle GrassVolumeRing<Rendering::WindVolumeGPU>::Buffer(uint32) const;
template void GrassVolumeRing<Rendering::WindVolumeGPU>::Initialize(Rendering::IDevice&);
template void GrassVolumeRing<Rendering::WindVolumeGPU>::Destroy(Rendering::IDevice&);
template void GrassVolumeRing<Rendering::WindVolumeGPU>::ForgetAfterDeviceRebuild();
#else
template class GrassVolumeRing<Rendering::WindVolumeGPU>;
#endif
template class GrassVolumeRing<TerrainECS::GrassInteractionVolumeGPU>;

} // namespace GameEngine
