// SkyRenderer::CameraState is unused by the live sky path
// (SkyRenderNode::ExtractCameraVectors copies view row 2). Its default is still
// the look a future SetCamera caller would inherit — pin LH +Z so it cannot
// silently go back to the right-handed (0,0,-1) default.

#include <gtest/gtest.h>

#include "Rendering/Sky/SkyRenderer.h"

TEST(SkyRendererCameraState, DefaultForwardIsPlusZ)
{
    const GameEngine::Rendering::SkyRenderer::CameraState s{};
    EXPECT_FLOAT_EQ(s.forward[0], 0.0f);
    EXPECT_FLOAT_EQ(s.forward[1], 0.0f);
    EXPECT_FLOAT_EQ(s.forward[2], 1.0f);
}

TEST(SkyRendererProgressiveRefine, HalvesMarchStepsDuringScrubAndRefinesWhenStable)
{
    using namespace GameEngine::Rendering;
    SkyRenderer renderer;

    // First frame starts converged at 64 steps so reference/single-frame renders keep full quality.
    const auto f1 = renderer.AdvanceSkyViewRefine(0x1111u, 1u);
    EXPECT_EQ(f1.Stage, SkyRefineStage::Converged);
    EXPECT_EQ(renderer.CurrentSkyViewMarchSteps(), 64u);

    // Changing settings digest on the next frame drops into 32-step interactive preview.
    const auto f2 = renderer.AdvanceSkyViewRefine(0x2222u, 2u);
    EXPECT_EQ(f2.Stage, SkyRefineStage::Preview);
    EXPECT_EQ(renderer.CurrentSkyViewMarchSteps(), 32u);

    // Second pipeline declare in the same frame index reuses the Preview decision without advancing.
    const auto f2Dup = renderer.AdvanceSkyViewRefine(0x2222u, 2u);
    EXPECT_EQ(f2Dup.Stage, SkyRefineStage::Preview);
    EXPECT_EQ(renderer.CurrentSkyViewMarchSteps(), 32u);

    // Once scrubbing stops on the next frame, march steps return to 64 to refine the LUT.
    const auto f3 = renderer.AdvanceSkyViewRefine(0x2222u, 3u);
    EXPECT_EQ(f3.Stage, SkyRefineStage::Refining);
    EXPECT_EQ(renderer.CurrentSkyViewMarchSteps(), 64u);
}
