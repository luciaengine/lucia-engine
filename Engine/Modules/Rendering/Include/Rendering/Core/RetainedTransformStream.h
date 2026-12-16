#pragma once

#include "Mathematics/Matrix4x4.h"
#include "Mathematics/Vector3.h"
#include "Mathematics/Vector4.h"
#include "Rendering/Core/Handle.h"
#include "Rendering/Core/Pipeline/PipelineIdentifiers.h"
#include "Rendering/Core/Pipeline/PipelineTypes.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
#include "Types/Types.h"

#include <cstddef>
#include <cstdint>
#include <span>

namespace GameEngine::Rendering
{
class CommandList;
class IDevice;

inline constexpr uint32 kRetainedTransformShiftPrev = 1u;
inline constexpr uint32 kRetainedTransformUpdateMirroredFlag = 2u;
inline constexpr uint32 kRetainedTransformUpdateBounds = 4u;
inline constexpr uint32 kRetainedTransformDefaultFlags =
    kRetainedTransformShiftPrev | kRetainedTransformUpdateMirroredFlag | kRetainedTransformUpdateBounds;
inline constexpr uint32 kRetainedTransformMaxSpan = 256u;
inline constexpr uint32 kRetainedTransformMaxHeadSlot = 0x00FFFFFFu;

struct alignas(16) RetainedTransformRecordGPU
{
    Mathematics::Vector4 row0{1.0f, 0.0f, 0.0f, 0.0f};
    Mathematics::Vector4 row1{0.0f, 1.0f, 0.0f, 0.0f};
    Mathematics::Vector4 row2{0.0f, 0.0f, 1.0f, 0.0f};
    Mathematics::Vector4 boundingSphere{0.0f, 0.0f, 0.0f, 1.0f};
    uint32 sectorPacked0 = 0u;
    uint32 sectorPacked1 = 0u;
    uint32 slotAndSpan = 0u; // [0..23] head slot, [24..31] spanCount - 1
    uint32 flags = kRetainedTransformDefaultFlags;
};
static_assert(sizeof(RetainedTransformRecordGPU) == 80, "RetainedTransformRecordGPU must match std430");
static_assert(offsetof(RetainedTransformRecordGPU, boundingSphere) == 48,
              "RetainedTransformRecordGPU::boundingSphere offset drift");
static_assert(offsetof(RetainedTransformRecordGPU, sectorPacked0) == 64,
              "RetainedTransformRecordGPU::sectorPacked0 offset drift");

struct alignas(16) RetainedTransformScatterPush
{
    uint32 recordCount = 0u;
    uint32 instanceCapacity = 0u;
    uint32 pad0 = 0u;
    uint32 pad1 = 0u;
};
static_assert(sizeof(RetainedTransformScatterPush) == 16, "RetainedTransformScatterPush must be 16 bytes");

/// Packs a compact 80-byte GPU transform stream record updating `spanCount` consecutive GPUInstance slots from `headSlot`.
RetainedTransformRecordGPU PackRetainedTransformRecord(
    uint32 headSlot, uint32 spanCount, const Mathematics::Matrix4x4& transform,
    const Mathematics::Vector3& boundingCenter, float boundingRadius, uint32 sectorPacked0 = 0u,
    uint32 sectorPacked1 = 0u, uint32 flags = kRetainedTransformDefaultFlags);

/// Manages compute pipeline state and RenderGraph dispatch for compact retained GPUInstance transform scattering.
class RetainedTransformStream
{
  public:
    RetainedTransformStream() = default;
    ~RetainedTransformStream();

    RetainedTransformStream(const RetainedTransformStream&) = delete;
    RetainedTransformStream& operator=(const RetainedTransformStream&) = delete;

    bool Initialize(IDevice& device);
    void Shutdown();
    void RequestPipelinesAhead() const;

    bool IsInitialized() const { return m_Initialized; }
    ComputePipelineId PipelineId() const { return m_PipeId; }

    void RecordScatter(CommandList& cmd, BufferHandle recordsBuf, uint64 recordsOffset, BufferHandle instancesBuf,
                       uint32 recordCount, uint32 instanceCapacity);

    bool DeclareScatterPass(RenderGraph::RGFrame& frame, RenderGraph::RGBuffer instancesBuf,
                            std::span<const RetainedTransformRecordGPU> records, uint32 instanceCapacity,
                            const char* passName, int32 phase);

  private:
    IDevice* m_Device = nullptr;
    DescriptorSetLayoutDesc m_Layout{};
    ComputePipelineId m_PipeId{};
    bool m_Initialized = false;
};

} // namespace GameEngine::Rendering
