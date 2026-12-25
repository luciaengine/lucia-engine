#include <gtest/gtest.h>

#include "Rendering/Core/Device.h"
#include "Vulkan/VulkanLowLatency.h"

#include <limits>

using namespace GameEngine::Rendering;
using namespace GameEngine::Rendering::VulkanLowLatency;

using LowLatencyMode = IDevice::LowLatencyMode;
using LowLatencyMarker = IDevice::LowLatencyMarker;
using LowLatencyFrameTimings = IDevice::LowLatencyFrameTimings;

TEST(VulkanLowLatency, AdvancePresentIdIsMonotonicAndSkipsZero)
{
    uint64_t counter = 0u;
    EXPECT_EQ(AdvanceLowLatencyPresentId(counter), 1u);
    EXPECT_EQ(AdvanceLowLatencyPresentId(counter), 2u);
    counter = std::numeric_limits<uint64_t>::max();
    EXPECT_EQ(AdvanceLowLatencyPresentId(counter), 1u);
}

#if defined(VK_NV_low_latency2)
TEST(VulkanLowLatency, SleepModeInfoMapsAllModesAndMinimumInterval)
{
    const auto off = MakeLatencySleepModeInfo(LowLatencyMode::Off, 0u);
    EXPECT_EQ(off.sType, VK_STRUCTURE_TYPE_LATENCY_SLEEP_MODE_INFO_NV);
    EXPECT_EQ(off.lowLatencyMode, VK_FALSE);
    EXPECT_EQ(off.lowLatencyBoost, VK_FALSE);
    EXPECT_EQ(off.minimumIntervalUs, 0u);

    const auto on = MakeLatencySleepModeInfo(LowLatencyMode::On, 8333u);
    EXPECT_EQ(on.lowLatencyMode, VK_TRUE);
    EXPECT_EQ(on.lowLatencyBoost, VK_FALSE);
    EXPECT_EQ(on.minimumIntervalUs, 8333u);

    const auto boost = MakeLatencySleepModeInfo(LowLatencyMode::OnPlusBoost, 4166u);
    EXPECT_EQ(boost.lowLatencyMode, VK_TRUE);
    EXPECT_EQ(boost.lowLatencyBoost, VK_TRUE);
    EXPECT_EQ(boost.minimumIntervalUs, 4166u);
}

TEST(VulkanLowLatency, LatencyMarkersMapToVulkanConstants)
{
    EXPECT_EQ(ToVkLatencyMarker(LowLatencyMarker::SimulationStart), VK_LATENCY_MARKER_SIMULATION_START_NV);
    EXPECT_EQ(ToVkLatencyMarker(LowLatencyMarker::SimulationEnd), VK_LATENCY_MARKER_SIMULATION_END_NV);
    EXPECT_EQ(ToVkLatencyMarker(LowLatencyMarker::RenderSubmitStart), VK_LATENCY_MARKER_RENDERSUBMIT_START_NV);
    EXPECT_EQ(ToVkLatencyMarker(LowLatencyMarker::RenderSubmitEnd), VK_LATENCY_MARKER_RENDERSUBMIT_END_NV);
    EXPECT_EQ(ToVkLatencyMarker(LowLatencyMarker::PresentStart), VK_LATENCY_MARKER_PRESENT_START_NV);
    EXPECT_EQ(ToVkLatencyMarker(LowLatencyMarker::PresentEnd), VK_LATENCY_MARKER_PRESENT_END_NV);
    EXPECT_EQ(ToVkLatencyMarker(LowLatencyMarker::InputSample), VK_LATENCY_MARKER_INPUT_SAMPLE_NV);
}

TEST(VulkanLowLatency, ConvertFrameReportCopiesAllTimestamps)
{
    VkLatencyTimingsFrameReportNV report{};
    report.presentID = 42u;
    report.inputSampleTimeUs = 100u;
    report.simStartTimeUs = 110u;
    report.simEndTimeUs = 200u;
    report.renderSubmitStartTimeUs = 210u;
    report.renderSubmitEndTimeUs = 300u;
    report.presentStartTimeUs = 310u;
    report.presentEndTimeUs = 400u;
    report.driverStartTimeUs = 410u;
    report.driverEndTimeUs = 500u;
    report.gpuRenderStartTimeUs = 510u;
    report.gpuRenderEndTimeUs = 600u;

    const LowLatencyFrameTimings converted = ConvertLatencyFrameReport(report);
    EXPECT_EQ(converted.presentId, 42u);
    EXPECT_EQ(converted.inputSampleTimeUs, 100u);
    EXPECT_EQ(converted.simStartTimeUs, 110u);
    EXPECT_EQ(converted.simEndTimeUs, 200u);
    EXPECT_EQ(converted.renderSubmitStartTimeUs, 210u);
    EXPECT_EQ(converted.renderSubmitEndTimeUs, 300u);
    EXPECT_EQ(converted.presentStartTimeUs, 310u);
    EXPECT_EQ(converted.presentEndTimeUs, 400u);
    EXPECT_EQ(converted.driverStartTimeUs, 410u);
    EXPECT_EQ(converted.driverEndTimeUs, 500u);
    EXPECT_EQ(converted.gpuRenderStartTimeUs, 510u);
    EXPECT_EQ(converted.gpuRenderEndTimeUs, 600u);
}
#endif

TEST(VulkanLowLatency, HeadlessDeviceDegradesGracefullyWithoutExtension)
{
    DeviceDesc desc{};
    desc.preferredAPI = GraphicsAPI::Vulkan;
    desc.enableSwapchain = false;
    auto device = DeviceFactory::CreateDevice(desc);
    if (!device || !device->Initialize(desc))
        GTEST_SKIP() << "No headless Vulkan device available";

    EXPECT_FALSE(device->SupportsLowLatency());
    EXPECT_FALSE(device->SetLowLatencyMode(LowLatencyMode::On, 0u));
    EXPECT_EQ(device->GetLowLatencyMode(), LowLatencyMode::Off);
    device->LowLatencySleep();
    device->SetLowLatencyMarker(LowLatencyMarker::SimulationStart);
    LowLatencyFrameTimings timings{};
    EXPECT_FALSE(device->GetLatestLowLatencyTimings(timings));
    device->Shutdown();
}
