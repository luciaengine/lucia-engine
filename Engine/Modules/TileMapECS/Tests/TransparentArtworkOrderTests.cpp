#include "Engine/Rendering/SortedTransparentComposition.h"
#include "Engine/Rendering/2D/SpriteRenderFeature.h"
#include "Engine/Rendering/RenderServices.h"
#include "TileMapECS/TileMapRenderFeature.h"

#include <array>
#include <gtest/gtest.h>

using namespace GameEngine;
using namespace GameEngine::Engine::Renderer;

TEST(TransparentArtworkOrder, SharedAtlasSpritesSplitAtDepthBoundaries)
{
    RenderSortKey back{}, front{};
    back.Depth = 10;
    front.Depth = -10;
    SpriteBatch batch{};
    batch.Sort = back;
    EXPECT_FALSE(CanAppendSpriteBatch(batch, {}, {}, front, false));
    EXPECT_TRUE(CanAppendSpriteBatch(batch, {}, {}, back, false));
}

TEST(TransparentArtworkOrder, AuthoredPriorityPrecedesStableFamilyTie)
{
    std::vector<SortedTransparentCommand> draws(3);
    draws[0].Family = 1;
    draws[0].Sorting.Layer = 2;
    draws[1].Family = 2;
    draws[1].Sorting.Layer = 1;
    draws[2].Family = 3;
    draws[2].Sorting.Layer = 1;
    SortedTransparentRunPartition partition;
    std::vector<uint32> meshOrder;
    std::vector<TransparentCompositionSlot> slots;
    std::pmr::monotonic_buffer_resource scratch;
    BuildTransparentComposition({}, {}, {}, draws, scratch, partition, meshOrder, slots, false);
    ASSERT_EQ(slots.size(), 3u);
    EXPECT_EQ(slots[0].Index, 1u);
    EXPECT_EQ(slots[1].Index, 2u);
    EXPECT_EQ(slots[2].Index, 0u);
    std::swap(draws[0], draws[2]);
    BuildTransparentComposition({}, {}, {}, draws, scratch, partition, meshOrder, slots, false);
    EXPECT_EQ(draws[slots[0].Index].Family, 2u);
    EXPECT_EQ(draws[slots[1].Index].Family, 3u);
    EXPECT_EQ(draws[slots[2].Index].Family, 1u);
}

TEST(TransparentArtworkOrder, ExtractedArtworkOnlyAppearsInItsOwningWorld)
{
    RenderServices services;
    SpriteRenderFeature sprites(services);
    TileMapECS::TileMapRenderFeature tiles(services);
    std::vector<SpriteDraw> spriteDraws(1);
    sprites.SetSpriteDraws(17, spriteDraws);
    tiles.SetLayerDraws(17, std::vector<TileMapECS::TileMapLayerDraw>(1));
    EXPECT_TRUE(sprites.HasSpriteDraws(17));
    EXPECT_TRUE(tiles.HasLayerDraws(17));
    EXPECT_FALSE(sprites.HasSpriteDraws(23));
    EXPECT_FALSE(tiles.HasLayerDraws(23));
    EXPECT_TRUE(sprites.HasSpriteDraws(0));
    EXPECT_TRUE(tiles.HasLayerDraws(0));
    spriteDraws.clear();
    sprites.SetSpriteDraws(17, spriteDraws);
    tiles.SetLayerDraws(17, {});
    EXPECT_FALSE(sprites.HasSpriteDraws(17));
    EXPECT_FALSE(tiles.HasLayerDraws(17));
}

TEST(TransparentArtworkOrder, UninterruptedSpriteContributorsCoalesceAcrossDepths)
{
    const StringId spriteFamily = HashStringId("Sprite2D");
    const StringId tileFamily = HashStringId("TileMap2D");
    Rendering::GraphicsPipelineId pipe{};
    pipe.Value = 1;
    Rendering::BufferHandle quadIb{2};
    Rendering::BufferHandle instBuf{3};
    Rendering::TextureHandle atlasA{4};
    Rendering::SamplerHandle samp{5};

    std::array<DrawBindings::BufferEntry, 1> bufs{{{HashStringId("Instances"), instBuf}}};
    std::array<DrawBindings::TextureEntry, 1> texs{{{HashStringId("uAtlas"), atlasA, samp}}};
    std::array<SpritePushConstants, 3> pushes{};
    for (uint32 i = 0; i < 3; ++i)
    {
        pushes[i].InvExposure[0] = 1.0f;
        pushes[i].InvExposure[1] = 0.25f;
        pushes[i].InvExposure[2] = 0.5f;
        pushes[i].Batch[0] = i;
    }

    auto makeSprite = [&](uint32 i, float64 depth) {
        SortedTransparentCommand cmd{};
        cmd.Family = spriteFamily;
        cmd.Sorting.Depth = depth;
        cmd.Command.InternedPipeline = pipe;
        cmd.Command.Geometry.AltGeom.IB = quadIb;
        cmd.Command.IndexCount = 6;
        cmd.Command.InstanceCount = 1;
        cmd.Command.Bindings.Buffers = bufs;
        cmd.Command.Bindings.Textures = texs;
        cmd.Command.Bindings.PushConstants = std::as_bytes(std::span(&pushes[i], 1));
        return cmd;
    };

    // Uninterrupted sprites at different depths coalesce into 1 instanced draw.
    std::vector<SortedTransparentCommand> uninterrupted = {
        makeSprite(0, 10.0), makeSprite(1, 8.0), makeSprite(2, 5.0)};
    std::vector<DrawCommand> merged;
    bool prevSprite = false;
    for (const auto& c : uninterrupted)
        AppendCoalescedSortedTransparentContributor(merged, prevSprite, c, spriteFamily);
    ASSERT_EQ(merged.size(), 1u);
    EXPECT_EQ(merged[0].InstanceCount, 3u);

    // An interleaving tilemap contributor splits the run safely while coalescing each side.
    SortedTransparentCommand tile{};
    tile.Family = tileFamily;
    tile.Sorting.Depth = 7.0;
    std::vector<SortedTransparentCommand> interleaved = {
        makeSprite(0, 10.0), makeSprite(1, 8.0), tile, makeSprite(2, 5.0)};
    merged.clear();
    prevSprite = false;
    for (const auto& c : interleaved)
        AppendCoalescedSortedTransparentContributor(merged, prevSprite, c, spriteFamily);
    ASSERT_EQ(merged.size(), 3u);
    EXPECT_EQ(merged[0].InstanceCount, 2u);
    EXPECT_EQ(merged[2].InstanceCount, 1u);
}
