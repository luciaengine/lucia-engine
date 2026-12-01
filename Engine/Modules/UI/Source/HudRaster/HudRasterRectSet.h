#pragma once

#include "Mathematics/RectInt.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace GameEngine
{
namespace UI
{

/// A set of pairwise disjoint pixel rects, at most a fixed count. A pass that
/// draws once per rect under that rect's scissor touches each covered pixel
/// exactly once. Rects are in target pixels; empty rects are never stored.
class HudRasterRectSet
{
  public:
    explicit HudRasterRectSet(size_t maxRects) : m_MaxRects(maxRects < 1 ? 1 : maxRects) {}

    /// Adds every pixel of `rect`. A stored rect that intersects it merges with
    /// it; over the cap, the pair whose union adds the fewest pixels merges.
    void Add(Mathematics::RectInt rect);

    void Clear() { m_Rects.clear(); }
    bool Empty() const { return m_Rects.empty(); }
    std::span<const Mathematics::RectInt> Rects() const { return m_Rects; }

    /// The pixels the set covers.
    uint64_t Area() const;

  private:
    void MergeClosestPair();

    std::vector<Mathematics::RectInt> m_Rects;
    size_t m_MaxRects;
};

} // namespace UI
} // namespace GameEngine
