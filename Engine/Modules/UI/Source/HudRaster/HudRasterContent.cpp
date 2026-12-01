#include "HudRasterContent.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace GameEngine
{
namespace UI
{
namespace
{

using Mathematics::RectInt;

// Quad growth that ui_sdf.vert applies, in target pixels. Each value is an
// upper bound of the shader constant it names.
// Rect mode: kRectAADilatePx. Applied to every mode.
constexpr float kRectAntiAliasDilatePx = 1.0f;
// Slug mode: kSlugDilatePixels, at most kTextOutlineReachPx + 1/3 = 1.1 + 1/3.
constexpr float kSlugDilateBoundPx = 1.5f;
// uiTextEffectReachPx (ui_sdf_common.glsl): outline width + 1, width + 2 glow
// radii, or shadow offset + width + 1.5 blurs + 1. The sum of all the terms
// bounds each of the three arms.
constexpr float kTextEffectRampPx = 1.0f;
constexpr float kTextGlowReachRadii = 2.0f;
constexpr float kTextShadowReachBlurs = 1.5f;
// One more pixel covers float rounding between this code and the vertex stage.
constexpr float kRoundingGuardPx = 1.0f;

template <class T> bool SameBytes(const std::vector<T>& a, const std::vector<T>& b)
{
    return a.size() == b.size() && (a.empty() || std::memcmp(a.data(), b.data(), a.size() * sizeof(T)) == 0);
}

bool SamePrimitive(const UIPrimitive& a, const UIPrimitive& b)
{
    return std::memcmp(&a, &b, sizeof(UIPrimitive)) == 0;
}

int32_t ClampToEdge(float v, float edge)
{
    return static_cast<int32_t>(std::clamp(v, 0.0f, edge));
}

} // namespace

HudRasterContent::HudRasterContent(const Sources& sources)
    : m_Clips(sources.Clips.begin(), sources.Clips.end()),
      m_Transforms(sources.Transforms.begin(), sources.Transforms.end()),
      m_Params(sources.Parameters)
{
    m_Primitives.reserve(sources.DrawOrder.size());
    for (const uint32_t slot : sources.DrawOrder)
        m_Primitives.push_back(sources.Primitives[slot]);

    for (const UIPrimitive& primitive : m_Primitives)
    {
        if (!AddBounds(primitive, m_Cover))
        {
            m_Bounded = false;
            m_Cover.Clear();
            return;
        }
    }
}

bool HudRasterContent::Bounds(const UIPrimitive& p, uint32_t targetWidth, uint32_t targetHeight, RectInt& out)
{
    // A transformed quad lands where its transform chain puts it; only the
    // vertex stage composes that chain.
    if (p.TransformIndex != kNoTransform)
        return false;
    float pad = kRectAntiAliasDilatePx + kRoundingGuardPx;
    if ((p.ModeAndFlags & kPrimModeMask) == static_cast<uint32_t>(PrimitiveMode::Slug))
    {
        // RadiiY[0] is the outline width; the shadow and glow fields are the
        // shader's prim.effects.
        const float effects[] = {p.RadiiY[0], p.ShadowOffsetX, p.ShadowOffsetY, p.ShadowSoftness, p.GlowRadius};
        for (const float value : effects)
            if (!std::isfinite(value))
                return false;
        pad += kSlugDilateBoundPx + std::max(p.RadiiY[0], 0.0f) + kTextEffectRampPx +
               std::max(std::fabs(p.ShadowOffsetX), std::fabs(p.ShadowOffsetY)) +
               kTextShadowReachBlurs * std::max(p.ShadowSoftness, 0.0f) +
               kTextGlowReachRadii * std::max(p.GlowRadius, 0.0f);
    }
    const float x0 = std::min(p.X, p.X + p.W) - pad;
    const float y0 = std::min(p.Y, p.Y + p.H) - pad;
    const float x1 = std::max(p.X, p.X + p.W) + pad;
    const float y1 = std::max(p.Y, p.Y + p.H) + pad;
    if (!std::isfinite(x0) || !std::isfinite(y0) || !std::isfinite(x1) || !std::isfinite(y1))
        return false;
    const float w = static_cast<float>(targetWidth);
    const float h = static_cast<float>(targetHeight);
    const int32_t left = ClampToEdge(std::floor(x0), w);
    const int32_t top = ClampToEdge(std::floor(y0), h);
    out = RectInt{left, top, ClampToEdge(std::ceil(x1), w) - left, ClampToEdge(std::ceil(y1), h) - top};
    return true;
}

bool HudRasterContent::AddBounds(const UIPrimitive& primitive, HudRasterRectSet& rects) const
{
    RectInt bounds{};
    if (!Bounds(primitive, m_Params.TargetWidth, m_Params.TargetHeight, bounds))
        return false;
    rects.Add(bounds);
    return true;
}

HudRasterContent::Change HudRasterContent::ChangeTo(const HudRasterContent& next) const
{
    Change change;
    // An empty draw list records no draw, so only the attachment clear can
    // empty the raster.
    if (next.m_Primitives.empty())
        return change;
    if (!(m_Params == next.m_Params))
        return change;
    // Dirty rects are target pixels; the pass draws in layout pixels. Only when
    // the two agree is a dirty-rect scissor inside the full pass's scissor.
    if (next.m_Params.LayoutWidth != next.m_Params.TargetWidth ||
        next.m_Params.LayoutHeight != next.m_Params.TargetHeight)
        return change;
    // A primitive names its clips and transforms by index, so equal stores
    // make equal primitive bytes mean equal pixels.
    if (!SameBytes(m_Transforms, next.m_Transforms) || !SameBytes(m_Clips, next.m_Clips))
        return change;

    change.Kind = DiffPrimitives(next, change.Dirty);
    if (change.Kind != ChangeKind::Partial)
        return change;
    const uint64_t targetArea =
        static_cast<uint64_t>(next.m_Params.TargetWidth) * next.m_Params.TargetHeight;
    if (change.Dirty.Area() * 100u > targetArea * kMaxPartialAreaPercent)
        change.Kind = ChangeKind::Full;
    return change;
}

HudRasterContent::ChangeKind HudRasterContent::DiffPrimitives(const HudRasterContent& next,
                                                              HudRasterRectSet& dirty) const
{
    const std::vector<UIPrimitive>& was = m_Primitives;
    const std::vector<UIPrimitive>& now = next.m_Primitives;
    size_t head = 0;
    while (head < was.size() && head < now.size() && SamePrimitive(was[head], now[head]))
        ++head;
    size_t tail = 0;
    while (tail < was.size() - head && tail < now.size() - head &&
           SamePrimitive(was[was.size() - 1 - tail], now[now.size() - 1 - tail]))
        ++tail;

    bool bounded = true;
    if (was.size() == now.size())
    {
        // Position i draws at the same place in the order in both lists, so
        // only positions whose bytes differ can change a pixel.
        for (size_t i = head; i < was.size() - tail; ++i)
        {
            if (SamePrimitive(was[i], now[i]))
                continue;
            bounded = AddBounds(was[i], dirty) && bounded;
            bounded = AddBounds(now[i], dirty) && bounded;
        }
    }
    else
    {
        // The common head and tail keep their order around the middle; every
        // primitive of either middle can change a pixel.
        for (size_t i = head; i < was.size() - tail; ++i)
            bounded = AddBounds(was[i], dirty) && bounded;
        for (size_t i = head; i < now.size() - tail; ++i)
            bounded = AddBounds(now[i], dirty) && bounded;
    }
    if (!bounded)
        return ChangeKind::Full;
    // Nothing changed, or only primitives wholly off the target.
    return dirty.Empty() ? ChangeKind::Same : ChangeKind::Partial;
}

} // namespace UI
} // namespace GameEngine
