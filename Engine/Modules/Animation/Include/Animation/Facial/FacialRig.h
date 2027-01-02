#pragma once

#include "Animation/Facial/FacialChannel.h"
#include "Animation/Facial/FacialPose.h"
#include "Types/Types.h"

#include <array>
#include <span>
#include <string>
#include <string_view>

namespace GameEngine::Animation
{

/// Maps each canonical FacialChannel to a mesh morph target index and name.
class FacialRig
{
  public:
    static constexpr uint32 kInvalidMorphTargetIndex = ~0u;

    bool SetMapping(FacialChannel channel,
                    uint32 morphTargetIndex,
                    std::string morphTargetName,
                    uint32 morphTargetCount);
    void ClearMapping(FacialChannel channel);
    void Clear();

    /// Match morph target names to FacialChannel values (exact or ASCII case-insensitive).
    /// Existing mappings are cleared first. Returns the number of channels mapped.
    uint32 BuildFromTargetNames(std::span<const std::string> targetNames);

    bool IsMapped(FacialChannel channel) const;
    uint32 GetMorphTargetIndex(FacialChannel channel) const;
    std::string_view GetMorphTargetName(FacialChannel channel) const;
    uint32 GetMappedChannelCount() const { return m_MappedChannelCount; }

    /// Write clamped weights from `pose` into `outMorphWeights` with bounds checking.
    /// Returns the number of mapped channels written.
    size_t ApplyToWeights(const FacialPose& pose, std::span<float> outMorphWeights) const;

    /// Read mapped morph weights into `outPose` (reset first, clamped to [0, 1]).
    /// Returns the number of mapped channels read.
    size_t ExtractFromWeights(std::span<const float> morphWeights, FacialPose& outPose) const;

  private:
    struct Entry
    {
        uint32 MorphTargetIndex = kInvalidMorphTargetIndex;
        std::string MorphTargetName;
    };

    std::array<Entry, kFacialChannelCount> m_Entries{};
    uint32 m_MappedChannelCount = 0u;
};

} // namespace GameEngine::Animation
