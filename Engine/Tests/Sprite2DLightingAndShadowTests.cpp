#include <gtest/gtest.h>

#include "Components/Animation/AnimatedSprite2D.h"
#include "Components/Rendering/Light2D.h"
#include "Components/Rendering/ShadowOccluder2D.h"
#include "Components/Transform.h"
#include "Engine/Rendering/2D/Shadow2D.h"
#include "Engine/Rendering/2D/SpriteRenderFeature.h"

#include <cmath>
#include <vector>

using namespace GameEngine;
using namespace GameEngine::Engine::Renderer;

TEST(Sprite2DLightingAndShadow, AnimatedSprite2DCarriesLitAndNormalFields)
{
    Components::AnimatedSprite2D sprite{};
    EXPECT_FALSE(sprite.Lit);
    EXPECT_FALSE(sprite.LinearFiltering);
    EXPECT_FLOAT_EQ(sprite.NormalStrength, 1.0f);
    EXPECT_TRUE(sprite.NormalMap.IsNull());

    const GUID normalGuid = GUID::Generate();
    sprite.Lit = true;
    sprite.LinearFiltering = true;
    sprite.NormalStrength = 1.75f;
    sprite.NormalMap.Set(normalGuid);
    EXPECT_TRUE(sprite.Lit);
    EXPECT_TRUE(sprite.LinearFiltering);
    EXPECT_FLOAT_EQ(sprite.NormalStrength, 1.75f);
    EXPECT_EQ(sprite.NormalMap.ToGuid(), normalGuid);
}

TEST(Sprite2DLightingAndShadow, ExtractOccluderSegmentsClosedAndOpenWithTransform)
{
    Components::ShadowOccluder2D occ{};
    occ.AddVertex(0.0f, -1.0f);
    occ.AddVertex(0.0f, 1.0f);
    occ.AddVertex(2.0f, 1.0f);
    occ.Closed = true;
    occ.Opacity = 0.8f;
    occ.MinZ = -5.0f;
    occ.MaxZ = 5.0f;

    Components::WorldTransform xf{};
    xf.Position = Mathematics::WorldPosition(10.0, 20.0, 0.0);
    // 90-degree rotation around Z: local (x, y) -> (-y, x)
    xf.Basis[0] = glm::vec3(0.0f, 1.0f, 0.0f);
    xf.Basis[1] = glm::vec3(-1.0f, 0.0f, 0.0f);
    xf.Basis[2] = glm::vec3(0.0f, 0.0f, 1.0f);

    std::vector<SpriteShadowSegmentWorld> segments;
    ExtractOccluderSegments2D(occ, xf, segments);
    ASSERT_EQ(segments.size(), 3u);
    EXPECT_NEAR(segments[0].A.X, 11.0, 1e-4);
    EXPECT_NEAR(segments[0].A.Y, 20.0, 1e-4);
    EXPECT_NEAR(segments[0].B.X, 9.0, 1e-4);
    EXPECT_NEAR(segments[0].B.Y, 20.0, 1e-4);
    EXPECT_FLOAT_EQ(segments[0].Opacity, 0.8f);

    occ.Closed = false;
    segments.clear();
    ExtractOccluderSegments2D(occ, xf, segments);
    ASSERT_EQ(segments.size(), 2u);
}

TEST(Sprite2DLightingAndShadow, HardShadowSoftPenumbraAndZBandFiltering)
{
    SpriteShadowSegment wall{};
    wall.Endpoints[0] = 0.0f;
    wall.Endpoints[1] = -1.0f;
    wall.Endpoints[2] = 0.0f;
    wall.Endpoints[3] = 1.0f;
    wall.Params[0] = -2.0f;
    wall.Params[1] = 2.0f;
    wall.Params[2] = 1.0f;
    const std::vector<SpriteShadowSegment> segments{wall};

    // Light at (+2, 0), receiver behind wall at (-2, 0): fully shadowed.
    EXPECT_FLOAT_EQ(EvaluateShadowVisibility2D({-2.0f, 0.0f}, 0.0f, {2.0f, 0.0f}, false, {}, 0.0f, segments), 0.0f);

    // Receiver far above wall at (-2, 5): unoccluded.
    EXPECT_FLOAT_EQ(EvaluateShadowVisibility2D({-2.0f, 5.0f}, 0.0f, {2.0f, 0.0f}, false, {}, 0.0f, segments), 1.0f);

    // Receiver outside wall's Z band: unoccluded.
    EXPECT_FLOAT_EQ(EvaluateShadowVisibility2D({-2.0f, 0.0f}, 10.0f, {2.0f, 0.0f}, false, {}, 0.0f, segments), 1.0f);

    // Near the penumbra edge with softness > 0: partial visibility in (0, 1).
    const float32 soft = EvaluateShadowVisibility2D({-2.0f, 2.0f}, 0.0f, {2.0f, 0.0f}, false, {}, 0.5f, segments);
    EXPECT_GT(soft, 0.0f);
    EXPECT_LT(soft, 1.0f);
}

TEST(Sprite2DLightingAndShadow, DirectionalShadowAndPartialOpacity)
{
    SpriteShadowSegment glass{};
    glass.Endpoints[0] = 0.0f;
    glass.Endpoints[1] = -5.0f;
    glass.Endpoints[2] = 0.0f;
    glass.Endpoints[3] = 5.0f;
    glass.Params[0] = -10.0f;
    glass.Params[1] = 10.0f;
    glass.Params[2] = 0.4f;
    const std::vector<SpriteShadowSegment> segments{glass};

    // Directional light shining left (-1, 0): receiver at (-2, 0) looks right (+1, 0) through glass.
    const float32 vis = EvaluateShadowVisibility2D({-2.0f, 0.0f}, 0.0f, {}, true, {-1.0f, 0.0f}, 0.0f, segments);
    EXPECT_NEAR(vis, 0.6f, 1e-4f);

    // Receiver on lit side (+2, 0): unoccluded.
    const float32 lit = EvaluateShadowVisibility2D({2.0f, 0.0f}, 0.0f, {}, true, {-1.0f, 0.0f}, 0.0f, segments);
    EXPECT_FLOAT_EQ(lit, 1.0f);
}
