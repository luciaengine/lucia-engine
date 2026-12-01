// HudRasterContent and HudRasterRectSet: when two UI contents can share a
// raster, and which pixels differ between their rasters. CPU only.

#include <gtest/gtest.h>

#include "HudRaster/HudRasterContent.h"
#include "HudRaster/HudRasterRectSet.h"

#include "Mathematics/RectInt.h"
#include "UI/UIPrimitive.h"

#include <cstdint>
#include <random>
#include <vector>

using namespace GameEngine;
using GameEngine::Mathematics::RectInt;
using GameEngine::UI::HudRasterContent;
using GameEngine::UI::HudRasterRectSet;

namespace
{

constexpr uint32_t kTargetW = 640;
constexpr uint32_t kTargetH = 360;

UI::UIPrimitive MakeRect(float x, float y, float w, float h, uint32_t color)
{
    UI::UIPrimitive p{};
    p.X = x;
    p.Y = y;
    p.W = w;
    p.H = h;
    p.FillColor = color;
    p.ModeAndFlags = static_cast<uint32_t>(UI::PrimitiveMode::Rect);
    return p;
}

UI::UIPrimitive MakeGlyph(float x, float y, float w, float h)
{
    UI::UIPrimitive p = MakeRect(x, y, w, h, 0xffffffffu);
    p.ModeAndFlags = static_cast<uint32_t>(UI::PrimitiveMode::Slug);
    p.RadiiY[0] = 1.0f;        // outline width
    p.ShadowOffsetY = 2.0f;    // text-shadow 0 2px 1px
    p.ShadowSoftness = 1.0f;
    return p;
}

// Owns the stores a HudRasterContent reads, so a test edits them like the
// manager does and captures a content at any time.
struct Stores
{
    std::vector<UI::UIPrimitive> Primitives;
    std::vector<uint32_t> DrawOrder;
    std::vector<UI::UIClipRect> Clips{UI::UIClipRect{}};
    std::vector<UI::UITransformSlot> Transforms{UI::UITransformSlot{}};
    HudRasterContent::Params Parameters{.TargetWidth = kTargetW,
                                        .TargetHeight = kTargetH,
                                        .LayoutWidth = kTargetW,
                                        .LayoutHeight = kTargetH};

    void Append(const UI::UIPrimitive& p)
    {
        DrawOrder.push_back(static_cast<uint32_t>(Primitives.size()));
        Primitives.push_back(p);
    }

    HudRasterContent Capture() const
    {
        return HudRasterContent({Primitives, DrawOrder, Clips, Transforms, Parameters});
    }
};

Stores MakeHud()
{
    Stores s;
    s.Append(MakeRect(20, 20, 120, 40, 0x80202020u));
    s.Append(MakeGlyph(30, 28, 12, 20));
    s.Append(MakeGlyph(44, 28, 12, 20));
    s.Append(MakeRect(500, 300, 100, 30, 0xff3060a0u));
    return s;
}

bool Contains(const HudRasterRectSet& set, int32_t x, int32_t y)
{
    for (const RectInt& r : set.Rects())
        if (r.Contains(x, y))
            return true;
    return false;
}

bool ContainsRect(const HudRasterRectSet& set, const RectInt& r)
{
    for (int32_t y = r.Y; y < r.Bottom(); ++y)
        for (int32_t x = r.X; x < r.Right(); ++x)
            if (!Contains(set, x, y))
                return false;
    return true;
}

bool PairwiseDisjoint(const HudRasterRectSet& set)
{
    const auto rects = set.Rects();
    for (size_t a = 0; a < rects.size(); ++a)
        for (size_t b = a + 1; b < rects.size(); ++b)
            if (rects[a].X < rects[b].Right() && rects[b].X < rects[a].Right() && rects[a].Y < rects[b].Bottom() &&
                rects[b].Y < rects[a].Bottom())
                return false;
    return true;
}

} // namespace

TEST(HudRasterRectSet, StaysDisjointUnderTheCapAndKeepsEveryAddedPixel)
{
    std::mt19937 rng(7);
    std::uniform_int_distribution<int32_t> pos(0, 200);
    std::uniform_int_distribution<int32_t> size(1, 40);
    for (int round = 0; round < 200; ++round)
    {
        HudRasterRectSet set(4);
        std::vector<RectInt> added;
        for (int i = 0; i < 12; ++i)
        {
            const RectInt r{pos(rng), pos(rng), size(rng), size(rng)};
            set.Add(r);
            added.push_back(r);
        }
        ASSERT_LE(set.Rects().size(), 4u);
        ASSERT_TRUE(PairwiseDisjoint(set)) << "round " << round;
        for (const RectInt& r : added)
            ASSERT_TRUE(ContainsRect(set, r)) << "round " << round;
    }
}

TEST(HudRasterContent, RewrittenStoresWithTheSameBytesNeedNoRaster)
{
    const Stores hud = MakeHud();
    const HudRasterContent was = hud.Capture();
    const HudRasterContent now = hud.Capture();
    EXPECT_EQ(was.ChangeTo(now).Kind, HudRasterContent::ChangeKind::Same);
}

TEST(HudRasterContent, ChangedGlyphDirtiesOnlyItsOldAndNewBounds)
{
    Stores hud = MakeHud();
    const HudRasterContent was = hud.Capture();
    // A digit changes and its successor glyph shifts by one pixel.
    hud.Primitives[2].X += 1.0f;
    hud.Primitives[2].UvRect[0] = 0.25f;
    const HudRasterContent now = hud.Capture();

    const HudRasterContent::Change change = was.ChangeTo(now);
    ASSERT_EQ(change.Kind, HudRasterContent::ChangeKind::Partial);
    // The glyph quad, its outline, its shadow and the AA dilation are inside.
    EXPECT_TRUE(ContainsRect(change.Dirty, RectInt{44 - 3, 28 - 3, 13 + 6, 20 + 8}));
    // The panel's far corner and the other panel are not.
    EXPECT_FALSE(Contains(change.Dirty, 22, 58));
    EXPECT_FALSE(Contains(change.Dirty, 550, 310));
}

TEST(HudRasterContent, InsertedPrimitiveDirtiesOnlyTheMiddleOfBothLists)
{
    Stores hud = MakeHud();
    const HudRasterContent was = hud.Capture();
    hud.Append(MakeGlyph(58, 28, 12, 20));
    // Draw it after the second glyph: before the far panel in the order.
    std::swap(hud.DrawOrder[3], hud.DrawOrder[4]);
    const HudRasterContent now = hud.Capture();

    const HudRasterContent::Change change = was.ChangeTo(now);
    ASSERT_EQ(change.Kind, HudRasterContent::ChangeKind::Partial);
    EXPECT_TRUE(Contains(change.Dirty, 64, 38));
    // The far panel moved one place in the order but is the common tail: it
    // still draws after the same primitives everywhere it covers.
    EXPECT_FALSE(Contains(change.Dirty, 550, 310));
}

TEST(HudRasterContent, ChangesItCannotBoundAreFull)
{
    const Stores base = MakeHud();
    const HudRasterContent was = base.Capture();

    Stores transformed = base;
    transformed.Transforms.push_back(UI::UITransformSlot{});
    transformed.Primitives[1].TransformIndex = 1;
    EXPECT_EQ(was.ChangeTo(transformed.Capture()).Kind, HudRasterContent::ChangeKind::Full) << "transform store";

    Stores clipped = base;
    clipped.Clips[0].Rect[2] = 10.0f;
    EXPECT_EQ(was.ChangeTo(clipped.Capture()).Kind, HudRasterContent::ChangeKind::Full) << "clip store";

    Stores retextured = base;
    retextured.Parameters.SampledTextureRevision = 2;
    EXPECT_EQ(was.ChangeTo(retextured.Capture()).Kind, HudRasterContent::ChangeKind::Full) << "texture slots";

    Stores resized = base;
    resized.Parameters.LayoutWidth = kTargetW / 2;
    EXPECT_EQ(was.ChangeTo(resized.Capture()).Kind, HudRasterContent::ChangeKind::Full) << "layout size";

    Stores emptied = base;
    emptied.DrawOrder.clear();
    EXPECT_EQ(was.ChangeTo(emptied.Capture()).Kind, HudRasterContent::ChangeKind::Full) << "empty list";

    Stores large = base;
    large.Primitives[3] = MakeRect(0, 0, kTargetW, kTargetH, 0xff000000u);
    EXPECT_EQ(was.ChangeTo(large.Capture()).Kind, HudRasterContent::ChangeKind::Full) << "area";
}

TEST(HudRasterContent, CoverHoldsEveryPrimitiveAndNothingElse)
{
    const HudRasterContent hud = MakeHud().Capture();
    ASSERT_TRUE(hud.IsBounded());
    EXPECT_TRUE(ContainsRect(hud.Cover(), RectInt{20, 20, 120, 40}));
    EXPECT_TRUE(ContainsRect(hud.Cover(), RectInt{500, 300, 100, 30}));
    EXPECT_TRUE(PairwiseDisjoint(hud.Cover()));
    EXPECT_FALSE(Contains(hud.Cover(), 300, 200));

    Stores transformed = MakeHud();
    transformed.Transforms.push_back(UI::UITransformSlot{});
    transformed.Primitives[0].TransformIndex = 1;
    EXPECT_FALSE(transformed.Capture().IsBounded());
}
