#include "Platform/AdaptiveThermalGovernor.h"

#if defined(__APPLE__) && !defined(GE_PLATFORM_MOBILE)

#import <Foundation/Foundation.h>

namespace GameEngine::Platform::Detail
{
namespace
{

bool QueryAppleThermalLevel(NSProcessInfo* processInfo, ThermalLevel& outLevel) noexcept
{
    if (@available(macOS 10.10.3, *))
    {
        switch (processInfo.thermalState)
        {
        case NSProcessInfoThermalStateNominal:
            outLevel = ThermalLevel::Nominal;
            break;
        case NSProcessInfoThermalStateFair:
            outLevel = ThermalLevel::Elevated;
            break;
        case NSProcessInfoThermalStateSerious:
            outLevel = ThermalLevel::High;
            break;
        case NSProcessInfoThermalStateCritical:
            outLevel = ThermalLevel::Emergency;
            break;
        default:
            outLevel = ThermalLevel::Nominal;
            break;
        }
        return true;
    }
    return false;
}

bool IsAppleLowPowerModeEnabled(NSProcessInfo* processInfo) noexcept
{
    if (@available(macOS 12.0, *))
        return processInfo.lowPowerModeEnabled != NO;
    return false;
}

} // namespace

bool SampleAppleThermalPlatform(ThermalSample& outSample) noexcept
{
    @autoreleasepool
    {
        NSProcessInfo* processInfo = [NSProcessInfo processInfo];
        if (processInfo == nil)
            return false;

        outSample.HasOsThermalStatus = QueryAppleThermalLevel(processInfo, outSample.OsThermalStatus);
        outSample.BatterySaverEnabled = IsAppleLowPowerModeEnabled(processInfo);
        return outSample.HasOsThermalStatus;
    }
}

} // namespace GameEngine::Platform::Detail

#endif // __APPLE__ && !GE_PLATFORM_MOBILE
