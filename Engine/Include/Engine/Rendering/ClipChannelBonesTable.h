#pragma once

#include "Animation/Skeleton/ClipChannelBones.h"
#include "Types/Types.h"

namespace GameEngine
{
namespace Animation
{
struct SkeletonData;
}

namespace Engine::Renderer
{

/// The channel bones of each (skeleton id, clip index) pair that one system samples. A system owns its table and
/// reads it only inside its own update, so the table takes no lock. An entry binds again when the skeleton's write
/// stamp or the revision of the clip's runtime data differs from the ones it was made from.
class ClipChannelBonesTable
{
public:
    /// The bones of `clip`'s channels on `skeleton`, bound and logged on the first ask and again after a write of
    /// either. The reference is valid until the next call.
    const Animation::ClipChannelBones& GetOrBind(uint32 skeletonId, uint32 clipIndex,
                                                 const Animation::SkeletonData& skeleton,
                                                 const Animation::AnimationClipData* data);

private:
    FastHashMap<uint64, Animation::ClipChannelBones> m_Entries;
};

} // namespace Engine::Renderer
} // namespace GameEngine
