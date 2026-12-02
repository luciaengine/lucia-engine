#include "Platform/InputHaptics.h"

#import <CoreHaptics/CoreHaptics.h>
#import <UIKit/UIKit.h>

namespace GameEngine::Platform
{
namespace
{
CHHapticEngine* s_HapticEngine = nil;
id<CHHapticPatternPlayer> s_HapticPlayer = nil;
}

bool PlayAppleDeviceRumble(float intensity, std::uint32_t milliseconds)
{
    if (![CHHapticEngine capabilitiesForHardware].supportsHaptics)
    {
        if (UIDevice.currentDevice.userInterfaceIdiom != UIUserInterfaceIdiomPhone)
            return false;
        UIImpactFeedbackGenerator* feedback =
            [[UIImpactFeedbackGenerator alloc] initWithStyle:UIImpactFeedbackStyleMedium];
        [feedback impactOccurredWithIntensity:intensity];
        return true;
    }

    if (!s_HapticEngine)
    {
        s_HapticEngine = [[CHHapticEngine alloc] initAndReturnError:nullptr];
        s_HapticEngine.playsHapticsOnly = YES;
        s_HapticEngine.autoShutdownEnabled = YES;
    }
    if (![s_HapticEngine startAndReturnError:nullptr])
        return false;

    CHHapticEventParameter* strength =
        [[CHHapticEventParameter alloc] initWithParameterID:CHHapticEventParameterIDHapticIntensity value:intensity];
    CHHapticEvent* pulse = [[CHHapticEvent alloc] initWithEventType:CHHapticEventTypeHapticContinuous
                                                      parameters:@[strength]
                                                    relativeTime:0
                                                        duration:milliseconds / 1000.0];
    CHHapticPattern* pattern = [[CHHapticPattern alloc] initWithEvents:@[pulse] parameters:@[] error:nullptr];
    if (!pattern)
        return false;
    s_HapticPlayer = [s_HapticEngine createPlayerWithPattern:pattern error:nullptr];
    return s_HapticPlayer && [s_HapticPlayer startAtTime:0 error:nullptr];
}

void StopAppleDeviceRumble()
{
    [s_HapticPlayer stopAtTime:0 error:nullptr];
    s_HapticPlayer = nil;
}
}
