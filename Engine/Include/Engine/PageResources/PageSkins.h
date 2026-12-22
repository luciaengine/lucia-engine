#pragma once

// The skins a page poses itself (ge_skin_create): one skeleton runtime per handle, whose skin
// matrices the page writes before each frame. A page skin has no hierarchy or bind pose of its
// own, because the page computes the skin matrices, so skins of one joint count share one
// skeleton.

#include "Core/EngineAPI.h"
#include "Types/FlatMap.h"

#include <cstdint>
#include <string_view>

namespace GameEngine::PageResources
{

/// The skeleton and the runtime of one page skin. The runtime holds one reference for the handle.
struct PageSkin
{
    uint32_t SkeletonId = 0;
    uint32_t RuntimeId = 0;
    uint32_t JointCount = 0;
};

/// Every call checks its arguments and handle first and fails with the last error naming `call`.
class PageSkins
{
public:
    /// A skin of `jointCount` joints, in its bind pose until SetPose; 0 on failure.
    GE_API uint32_t Create(uint32_t jointCount, std::string_view call);
    /// Ends the handle. An entity bound to the skin keeps its runtime until it loses its SkeletonRef.
    GE_API bool Destroy(uint32_t handle, std::string_view call);
    /// Writes the skin matrices of every joint: `jointCount` column-major 4x4 matrices in the
    /// mesh's own space, each the joint's world matrix times its inverse bind matrix, made
    /// relative to the mesh.
    GE_API bool SetPose(uint32_t handle, const float* matrices, uint32_t jointCount, std::string_view call);
    /// The skin of a live handle; null, with the last error naming `call`, otherwise.
    GE_API const PageSkin* Find(uint32_t handle, std::string_view call) const;

    /// Ends every handle (at shutdown).
    GE_API void Clear();

private:
    uint32_t SkeletonFor(uint32_t jointCount);

    FlatMap<uint32_t, PageSkin> m_Skins;
    /// The shared skeleton of each joint count. Skeletons live as long as the process.
    FlatMap<uint32_t, uint32_t> m_Skeletons;
    uint32_t m_NextHandle = 1;
};

} // namespace GameEngine::PageResources
