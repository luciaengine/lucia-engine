#pragma once

#include "Rendering/Core/Device.h"

#include <vulkan/vulkan.h>

#include <cstdint>

namespace GameEngine::Rendering::VulkanLowLatency
{

inline uint64_t AdvanceLowLatencyPresentId(uint64_t& counter)
{
    ++counter;
    if (counter == 0u)
        counter = 1u;
    return counter;
}

#if defined(VK_NV_low_latency2)
inline VkLatencySleepModeInfoNV MakeLatencySleepModeInfo(IDevice::LowLatencyMode mode, uint32_t minimumIntervalUs)
{
    VkLatencySleepModeInfoNV info{};
    info.sType = VK_STRUCTURE_TYPE_LATENCY_SLEEP_MODE_INFO_NV;
    info.lowLatencyMode = (mode != IDevice::LowLatencyMode::Off) ? VK_TRUE : VK_FALSE;
    info.lowLatencyBoost = (mode == IDevice::LowLatencyMode::OnPlusBoost) ? VK_TRUE : VK_FALSE;
    info.minimumIntervalUs = minimumIntervalUs;
    return info;
}

inline VkLatencyMarkerNV ToVkLatencyMarker(IDevice::LowLatencyMarker marker)
{
    switch (marker)
    {
    case IDevice::LowLatencyMarker::SimulationStart: return VK_LATENCY_MARKER_SIMULATION_START_NV;
    case IDevice::LowLatencyMarker::SimulationEnd: return VK_LATENCY_MARKER_SIMULATION_END_NV;
    case IDevice::LowLatencyMarker::RenderSubmitStart: return VK_LATENCY_MARKER_RENDERSUBMIT_START_NV;
    case IDevice::LowLatencyMarker::RenderSubmitEnd: return VK_LATENCY_MARKER_RENDERSUBMIT_END_NV;
    case IDevice::LowLatencyMarker::PresentStart: return VK_LATENCY_MARKER_PRESENT_START_NV;
    case IDevice::LowLatencyMarker::PresentEnd: return VK_LATENCY_MARKER_PRESENT_END_NV;
    case IDevice::LowLatencyMarker::InputSample: return VK_LATENCY_MARKER_INPUT_SAMPLE_NV;
    }
    return VK_LATENCY_MARKER_SIMULATION_START_NV;
}

inline IDevice::LowLatencyFrameTimings ConvertLatencyFrameReport(const VkLatencyTimingsFrameReportNV& report)
{
    IDevice::LowLatencyFrameTimings out{};
    out.presentId = report.presentID;
    out.inputSampleTimeUs = report.inputSampleTimeUs;
    out.simStartTimeUs = report.simStartTimeUs;
    out.simEndTimeUs = report.simEndTimeUs;
    out.renderSubmitStartTimeUs = report.renderSubmitStartTimeUs;
    out.renderSubmitEndTimeUs = report.renderSubmitEndTimeUs;
    out.presentStartTimeUs = report.presentStartTimeUs;
    out.presentEndTimeUs = report.presentEndTimeUs;
    out.driverStartTimeUs = report.driverStartTimeUs;
    out.driverEndTimeUs = report.driverEndTimeUs;
    out.gpuRenderStartTimeUs = report.gpuRenderStartTimeUs;
    out.gpuRenderEndTimeUs = report.gpuRenderEndTimeUs;
    return out;
}
#endif

} // namespace GameEngine::Rendering::VulkanLowLatency
