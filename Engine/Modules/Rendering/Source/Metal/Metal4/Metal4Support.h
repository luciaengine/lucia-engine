#pragma once

#include <Metal/Metal.hpp>

namespace GameEngine::Rendering
{

struct ResourceBarrier;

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
/// True when the work after the barrier reads the resource as draw or dispatch arguments.
bool Metal4BarrierFeedsArguments(const ResourceBarrier& barrier);
/// Translates engine PipelineStageMask bits to Metal 4 stages.
MTL::Stages Metal4StagesForEngineMask(uint64_t mask);

} // namespace GameEngine::Rendering
