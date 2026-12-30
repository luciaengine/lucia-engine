#include "Diagnostics/ProfilingHints.h"

#include <gtest/gtest.h>

using namespace GameEngine::Editor;

TEST(ProfilingHintsTests, DetectsGpuCpuDrawCallsAndHotPasses)
{
    FrameProfileSummary gpu{};
    gpu.FrameMs = 24.0;
    gpu.CpuFrameMs = 8.0;
    gpu.GpuFrameMs = 22.0;
    gpu.TotalDrawCalls = 3200;
    gpu.TargetBudgetMs = 16.67;
    gpu.Passes.push_back(PassTimingSample{"Shadows", 7.5, 1.0, 600});
    gpu.Passes.push_back(PassTimingSample{"UI", 0.5, 0.4, 20});

    const auto gpuHints = AnalyzeProfilingHints(gpu);
    ASSERT_GE(gpuHints.size(), 3u);
    EXPECT_EQ(gpuHints[0].Category, "gpu-bound");
    EXPECT_EQ(gpuHints[0].Severity, ProfilingHintSeverity::Critical);
    EXPECT_EQ(gpuHints[1].Category, "draw-calls");
    EXPECT_EQ(gpuHints[2].Category, "hot-pass");

    FrameProfileSummary cpu{};
    cpu.FrameMs = 25.0;
    cpu.CpuFrameMs = 23.0;
    cpu.GpuFrameMs = 6.0;
    cpu.TargetBudgetMs = 16.67;

    const auto cpuHints = AnalyzeProfilingHints(cpu);
    ASSERT_EQ(cpuHints.size(), 1u);
    EXPECT_EQ(cpuHints[0].Category, "cpu-bound");
}
