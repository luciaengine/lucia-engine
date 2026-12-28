#include "Platform/AdaptiveThermalGovernor.h"

#if defined(__APPLE__) && !defined(GE_PLATFORM_MOBILE)

#import <Foundation/Foundation.h>

namespace GameEngine::Platform::Detail
{

bool SampleAppleThermalPlatform(ThermalSample& outSample) noexcept
{
    @autoreleasepool
    {
        NSProcessInfo* processInfo = [NSProcessInfo processInfo];
        if (processInfo == nil)
            return false;

        if (@available(macOS 10.10.3, *))
        {
            switch (processInfo.thermalState)
            {
            case NSProcessInfoThermalStateNominal:
                outSample.OsThermalStatus = ThermalLevel::Nominal;
                break;
            case NSProcessInfoThermalStateFair:
                outSample.OsThermalStatus = ThermalLevel::Elevated;
                break;
            case NSProcessInfoThermalStateSerious:
                outSample.OsThermalStatus = ThermalLevel::High;
                break;
            case NSProcessInfoThermalStateCritical:
                outSample.OsThermalStatus = ThermalLevel::Emergency;
                break;
            default:
                outSample.OsThermalStatus = ThermalLevel::Nominal;
                break;
            }
            outSample.HasOsThermalStatus = true;
        }

        if (@available(macOS 12.0, *))
        {
            outSample.BatterySaverEnabled = processInfo.lowPowerModeEnabled != NO;
        }

        return outSample.HasOsThermalStatus;
    }
}

} // namespace GameEngine::Platform::Detail

#endif // __APPLE__ && !GE_PLATFORM_MOBILE
