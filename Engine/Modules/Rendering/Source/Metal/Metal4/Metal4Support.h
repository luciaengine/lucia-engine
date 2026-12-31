#pragma once

#include <Metal/Metal.hpp>

#include <array>
#include <cstdint>

namespace GameEngine::Rendering
{

struct ResourceBarrier;

/// One coalesced pending Metal 4 barrier bucket keyed by stage pair and cache visibility.
struct Metal4PendingBarrierEntry
{
    MTL::Stages After = 0;
    MTL::Stages Before = 0;
    MTL4::VisibilityOptions Visibility = MTL4::VisibilityOptionNone;
};

/// Fixed-capacity barrier bucket list that keeps independent producer/consumer stage pairs and
/// execution-only vs. device-visibility barriers from widening into one cross-product stall.
class Metal4PendingBarrierBuckets
{
  public:
    static constexpr uint32_t kMaxBuckets = 8;

    void Add(MTL::Stages after, MTL::Stages before, MTL4::VisibilityOptions visibility);
    void Clear();
    bool Empty() const { return m_Count == 0; }
    uint32_t Count() const { return m_Count; }
    MTL::Stages AllAfterStages() const;
    MTL::Stages AllBeforeStages() const;

    /// Extracts entries whose `Before` mask intersects `encoderStages` into `out` (with `Before`
    /// masked to `encoderStages`), removes `encoderStages` from each bucket's `Before`, and
    /// compacts empty buckets.
    uint32_t DrainForEncoder(MTL::Stages encoderStages, Metal4PendingBarrierEntry* out, uint32_t maxOut);

  private:
    std::array<Metal4PendingBarrierEntry, kMaxBuckets> m_Entries{};
    uint32_t m_Count = 0;
};

/// True when the device records through the Metal 4 command API: the GPU is in the Metal 4 family,
/// it binds through Tier 2 argument buffers, and neither GE_METAL_DISABLE_METAL4 nor GE_FORCE_COMPAT
/// is set. Otherwise the device records through the Metal 3 command API.
bool IsMetal4Available(MTL::Device* device);

/// The stages of earlier work that a barrier waits for (`source`) and the stages of later work that
/// it holds back. An explicit engine stage mask wins over the stage that the resource state implies.
/// Copies, fills and clears map to every stage that can carry them on Metal 4: the blit stage, the
/// dispatch stage of the compute fill, and the fragment stage of render-pass clears and mip blits.
MTL::Stages Metal4BarrierSourceStages(const ResourceBarrier& barrier);
MTL::Stages Metal4BarrierDestinationStages(const ResourceBarrier& barrier);

/// True when the work before the barrier (`Source`) or after it (`Destination`) writes the resource.
/// An explicit engine access mask wins over the access that the resource state implies.
bool Metal4BarrierSourceWrites(const ResourceBarrier& barrier);
bool Metal4BarrierDestinationWrites(const ResourceBarrier& barrier);
/// Cache visibility required for a Metal 4 barrier: device visibility for write hazards, or
/// execution-only (`VisibilityOptionNone`) for read-after-read / write-after-read ordering.
MTL4::VisibilityOptions Metal4BarrierVisibility(const ResourceBarrier& barrier);
/// True when the work after the barrier reads the resource as draw or dispatch arguments.
bool Metal4BarrierFeedsArguments(const ResourceBarrier& barrier);
/// Translates engine PipelineStageMask bits to Metal 4 stages.
MTL::Stages Metal4StagesForEngineMask(uint64_t mask);

} // namespace GameEngine::Rendering
