#pragma once

#include "HudRasterRectSet.h"

#include "Mathematics/RectInt.h"
#include "UI/UIPrimitive.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace GameEngine
{
namespace UI
{

/// The CPU-side input of one UI raster: the primitives in draw order, the clip
/// and transform stores they index, and the draw parameters. The raster the UI
/// pass produces is a function of this value alone, so two values compare to
/// tell which target pixels differ between their rasters.
class HudRasterContent
{
  public:
    /// Everything besides the stores that the UI pass reads.
    struct Params
    {
        uint64_t SampledTextureRevision = 0; // UITextureRegistry::GetSampledContentRevision
        uint64_t DeviceGeneration = 0;
        uint32_t TargetWidth = 0;
        uint32_t TargetHeight = 0;
        uint32_t TargetFormat = 0;
        int32_t OutputEncoding = 0;
        float TextContrast = 0.0f;
        float TextBlendGamma = 0.0f;
        float EdgeSoftness = 0.0f;
        uint32_t LayoutWidth = 0; // the pass viewport
        uint32_t LayoutHeight = 0;
        bool operator==(const Params&) const = default;
    };

    /// Every slot of DrawOrder indexes Primitives.
    struct Sources
    {
        std::span<const UIPrimitive> Primitives;
        std::span<const uint32_t> DrawOrder;
        std::span<const UIClipRect> Clips;
        std::span<const UITransformSlot> Transforms;
        Params Parameters;
    };

    enum class ChangeKind
    {
        Same,    // the two rasters are equal
        Partial, // they differ only inside Dirty
        Full,    // no bounded difference is known
    };

    struct Change
    {
        ChangeKind Kind = ChangeKind::Full;
        HudRasterRectSet Dirty{kMaxDirtyRects};
    };

    /// Each dirty rect costs one pass over the draw list's vertices.
    static constexpr size_t kMaxDirtyRects = 4;
    static constexpr size_t kMaxCoverRects = 8;
    /// Above this share of the target, a partial fill costs about as much as a
    /// full one and the change is Full.
    static constexpr uint64_t kMaxPartialAreaPercent = 40;

    explicit HudRasterContent(const Sources& sources);

    /// What turns a raster of this content into a raster of `next`. For
    /// Partial, every pixel outside Dirty has the same ordered list of covering
    /// primitives, byte for byte, in both contents.
    Change ChangeTo(const HudRasterContent& next) const;

    /// False when a primitive has no screen bound (a CSS transform, non-finite
    /// geometry); Cover is then empty and means nothing.
    bool IsBounded() const { return m_Bounded; }

    /// Disjoint rects that hold every pixel a primitive can write. Outside them
    /// the raster is its clear value.
    const HudRasterRectSet& Cover() const { return m_Cover; }

  private:
    static bool Bounds(const UIPrimitive& primitive, uint32_t targetWidth, uint32_t targetHeight,
                       Mathematics::RectInt& out);
    bool AddBounds(const UIPrimitive& primitive, HudRasterRectSet& rects) const;
    ChangeKind DiffPrimitives(const HudRasterContent& next, HudRasterRectSet& dirty) const;

    std::vector<UIPrimitive> m_Primitives; // in draw order
    std::vector<UIClipRect> m_Clips;
    std::vector<UITransformSlot> m_Transforms;
    Params m_Params;
    HudRasterRectSet m_Cover{kMaxCoverRects};
    bool m_Bounded = true;
};

} // namespace UI
} // namespace GameEngine
