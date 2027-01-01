#include "Rendering/Core/RenderDiagnostics.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <string>

namespace GameEngine::Rendering
{
namespace
{

TEST(RenderDiagnostics, ShaderTrialControllerParsesAndRejectsInvalidTokens)
{
    RenderShaderTrialController all;
    std::string err;
    ASSERT_TRUE(RenderShaderTrialController::ParseList("all", 2, all, &err)) << err;
    EXPECT_TRUE(all.IsActive());
    EXPECT_EQ(all.CurrentTrial(), RenderShaderTrial::Normal);
    EXPECT_EQ(all.CurrentTrialMask(), 0u);

    RenderShaderTrialController named;
    ASSERT_TRUE(RenderShaderTrialController::ParseList("normal, no_sun_shadows, 4", 2, named, &err)) << err;
    EXPECT_TRUE(named.RecordFrameGpuMs(10.0) == false);
    EXPECT_TRUE(named.RecordFrameGpuMs(12.0));
    EXPECT_EQ(named.CurrentTrial(), RenderShaderTrial::NoSunShadows);
    EXPECT_EQ(named.CurrentTrialMask(), 1u << static_cast<uint32_t>(RenderShaderTrial::NoSunShadows));

    EXPECT_TRUE(named.RecordFrameGpuMs(9.0) == false);
    EXPECT_TRUE(named.RecordFrameGpuMs(9.0));
    ASSERT_EQ(named.CompletedStats().size(), 2u);
    EXPECT_DOUBLE_EQ(named.CompletedStats()[0].MedianMs, 11.0);
    EXPECT_DOUBLE_EQ(named.CompletedStats()[1].DeltaVsNormalMs, -2.0);
    EXPECT_NE(named.FormatSummaryReport().find("no_sun_shadows"), std::string::npos);

    RenderShaderTrialController bad;
    EXPECT_FALSE(RenderShaderTrialController::ParseList("normal, nonexistent_trial", 2, bad, &err));
    EXPECT_FALSE(bad.IsActive());
    EXPECT_FALSE(err.empty());
}

TEST(RenderDiagnostics, ShaderTrialSwitchTogglesCompileTimeMacro)
{
    const std::string src = "#version 460\n#define GE_SHADER_TRIALS 0\nvoid main() {}\n";
    const std::string enabled = RenderShaderTrialController::ApplyShaderTrialSwitch(src, true);
    EXPECT_NE(enabled.find("#define GE_SHADER_TRIALS 1"), std::string::npos);
    const std::string disabled = RenderShaderTrialController::ApplyShaderTrialSwitch(enabled, false);
    EXPECT_NE(disabled.find("#define GE_SHADER_TRIALS 0"), std::string::npos);

    const std::string injected = RenderShaderTrialController::ApplyShaderTrialSwitch("void main() {}\n", true);
    EXPECT_EQ(injected.find("#define GE_SHADER_TRIALS 1"), 0u);
}

TEST(RenderDiagnostics, FrameRebuildMeterDistinguishesBurstFromSteadyRegression)
{
    FrameRebuildMeter meter;
    // One initial burst frame followed by steady frames is healthy.
    meter.NoteRebuild(RendererTableKind::DrawSources);
    meter.EndFrame();
    for (int i = 0; i < 10; ++i)
        meter.EndFrame();
    EXPECT_EQ(meter.GetTotalRebuilds(RendererTableKind::DrawSources), 1u);
    EXPECT_EQ(meter.GetSteadyWindowRebuildFrames(RendererTableKind::DrawSources), 1u);
    EXPECT_FALSE(meter.HasSteadyStateRegression(RendererTableKind::DrawSources, 1u));

    // Rebuilding every frame flags a regression.
    for (int i = 0; i < 5; ++i)
    {
        meter.NoteRebuild(RendererTableKind::InstancedBatchLayout);
        meter.EndFrame();
    }
    EXPECT_TRUE(meter.HasSteadyStateRegression(RendererTableKind::InstancedBatchLayout, 1u));
    EXPECT_NE(meter.FormatSummary().find("instanced_batch_layout=5f"), std::string::npos);
}

TEST(RenderDiagnostics, MirrorAuditReportsEveryDivergenceCategory)
{
    const AuditDrawableRecord world[] = {
        {1, 100, 300, 5, {0.0f, 0.0f, 0.0f}},
        {2, 100, 300, 5, {0.0f, 0.0f, 0.0f}}, // missing in GPU
        {3, 100, 300, 5, {0.0f, 0.0f, 0.0f}}, // geometry mismatch
        {4, 100, 300, 5, {0.0f, 0.0f, 0.0f}}, // material mismatch
        {5, 100, 300, 5, {0.0f, 0.0f, 0.0f}}, // transform drift
    };
    const AuditDrawableRecord gpu[] = {
        {1, 100, 300, 5, {0.0f, 0.0f, 0.0f}},
        {3, 104, 300, 5, {0.0f, 0.0f, 0.0f}},
        {4, 100, 300, 9, {0.0f, 0.0f, 0.0f}},
        {5, 100, 300, 5, {0.0f, 0.1f, 0.0f}},
        {99, 10, 30, 1, {0.0f, 0.0f, 0.0f}},  // orphan in GPU
    };

    const MirrorAuditReport clean = AuditSceneMirror(world, world);
    EXPECT_TRUE(clean.IsClean());

    const MirrorAuditReport report = AuditSceneMirror(world, gpu, 1e-3f);
    EXPECT_FALSE(report.IsClean());
    ASSERT_EQ(report.MissingInGpu.size(), 1u);
    EXPECT_EQ(report.MissingInGpu[0], 2u);
    ASSERT_EQ(report.OrphanInGpu.size(), 1u);
    EXPECT_EQ(report.OrphanInGpu[0], 99u);
    ASSERT_EQ(report.GeometryMismatch.size(), 1u);
    EXPECT_EQ(report.GeometryMismatch[0], 3u);
    ASSERT_EQ(report.MaterialMismatch.size(), 1u);
    EXPECT_EQ(report.MaterialMismatch[0], 4u);
    ASSERT_EQ(report.TransformDrift.size(), 1u);
    EXPECT_EQ(report.TransformDrift[0], 5u);
}

TEST(RenderDiagnostics, ResourceCensusTrackerDetectsMonotonicLeaksOnly)
{
    ResourceCensusTracker tracker;
    for (uint32_t i = 0; i < 6; ++i)
    {
        tracker.Record(ResourceCensusSnapshot{
            i,
            100 + i, // monotonic leak
            50,      // plateau
            20 + (i % 2),
            10,
            5,
            1024 + static_cast<uint64_t>(i) * 256, // monotonic leak
        });
    }

    const std::vector<std::string> leaks = tracker.DetectMonotonicLeaks(5);
    EXPECT_NE(std::find(leaks.begin(), leaks.end(), "buffers"), leaks.end());
    EXPECT_NE(std::find(leaks.begin(), leaks.end(), "gpu_bytes"), leaks.end());
    EXPECT_EQ(std::find(leaks.begin(), leaks.end(), "textures"), leaks.end());
    EXPECT_EQ(std::find(leaks.begin(), leaks.end(), "pipelines"), leaks.end());
}

} // namespace
} // namespace GameEngine::Rendering
