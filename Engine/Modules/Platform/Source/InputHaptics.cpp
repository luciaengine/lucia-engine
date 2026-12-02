#include "Platform/InputHaptics.h"

#include <algorithm>

#if defined(GE_PLATFORM_MOBILE)
#include <SDL3/SDL.h>
#elif !defined(__EMSCRIPTEN__)
#include "Platform/ControllerFeedback.h"
#endif

namespace GameEngine::Platform
{
#if defined(GE_PLATFORM_IOS)
bool PlayAppleDeviceRumble(float intensity, std::uint32_t milliseconds);
void StopAppleDeviceRumble();
#endif

namespace
{
#if defined(GE_PLATFORM_MOBILE)
SDL_Gamepad* s_RumblingGamepad = nullptr;
#if !defined(GE_PLATFORM_IOS)
SDL_Haptic* s_DeviceHaptics = nullptr;

bool PlayAndroidDeviceRumble(float intensity, std::uint32_t milliseconds)
{
    if (!(SDL_WasInit(SDL_INIT_HAPTIC) & SDL_INIT_HAPTIC) && !SDL_InitSubSystem(SDL_INIT_HAPTIC))
        return false;
    int count = 0;
    auto* ids = SDL_GetHaptics(&count);
    for (int i = 0; i < count && !s_DeviceHaptics; ++i)
    {
        SDL_Haptic* device = SDL_OpenHaptic(ids[i]);
        if (!device)
            continue;
        if (SDL_InitHapticRumble(device) && SDL_PlayHapticRumble(device, intensity, milliseconds))
            s_DeviceHaptics = device;
        else
            SDL_CloseHaptic(device);
    }
    SDL_free(ids);
    return s_DeviceHaptics != nullptr;
}
#endif

bool PlayMobileControllerRumble(float low, float high, std::uint32_t milliseconds)
{
    if (!(SDL_WasInit(SDL_INIT_GAMEPAD) & SDL_INIT_GAMEPAD))
        return false;

    const auto lowMotor = static_cast<Uint16>(low * SDL_MAX_UINT16);
    const auto highMotor = static_cast<Uint16>(high * SDL_MAX_UINT16);
    int count = 0;
    SDL_JoystickID* ids = SDL_GetGamepads(&count);
    for (int i = 0; i < count && !s_RumblingGamepad; ++i)
    {
        SDL_Gamepad* gamepad = SDL_OpenGamepad(ids[i]);
        if (!gamepad)
            continue;
        if (SDL_RumbleGamepad(gamepad, lowMotor, highMotor, milliseconds))
            s_RumblingGamepad = gamepad;
        else
            SDL_CloseGamepad(gamepad);
    }
    SDL_free(ids);
    return s_RumblingGamepad != nullptr;
}
#elif !defined(__EMSCRIPTEN__)
ControllerFeedback& GameFeedback()
{
    static ControllerFeedback feedback;
    return feedback;
}
#endif
}

bool PlayInputRumble(float low, float high, std::uint32_t milliseconds)
{
    StopInputRumble();
#if defined(GE_PLATFORM_MOBILE)
    if (PlayMobileControllerRumble(low, high, milliseconds))
        return true;
#if defined(GE_PLATFORM_IOS)
    return PlayAppleDeviceRumble(std::max(low, high), milliseconds);
#else
    return PlayAndroidDeviceRumble(std::max(low, high), milliseconds);
#endif
#elif defined(__EMSCRIPTEN__)
    (void)low;
    (void)high;
    (void)milliseconds;
    return false;
#else
    return GameFeedback().Pulse(low, high, milliseconds);
#endif
}

void StopInputRumble()
{
#if defined(GE_PLATFORM_MOBILE)
    if (s_RumblingGamepad && (SDL_WasInit(SDL_INIT_GAMEPAD) & SDL_INIT_GAMEPAD))
    {
        SDL_RumbleGamepad(s_RumblingGamepad, 0, 0, 0);
        SDL_CloseGamepad(s_RumblingGamepad);
    }
    s_RumblingGamepad = nullptr;
#if defined(GE_PLATFORM_IOS)
    StopAppleDeviceRumble();
#else
    if (s_DeviceHaptics && (SDL_WasInit(SDL_INIT_HAPTIC) & SDL_INIT_HAPTIC))
    {
        SDL_StopHapticRumble(s_DeviceHaptics);
        SDL_CloseHaptic(s_DeviceHaptics);
    }
    s_DeviceHaptics = nullptr;
#endif
#elif !defined(__EMSCRIPTEN__)
    GameFeedback().Stop();
#endif
}
}
