#pragma once

#include <functional>
#include <string_view>

namespace GameEngine::Platform {

enum class MicrophoneUse
{
    Dictation,
    Recording
};

// A nonempty message means this process cannot safely ask for audio permissions.
// This check never prompts for access or touches an input device.
#if defined(__APPLE__) && !defined(GE_PLATFORM_MOBILE)
std::string_view MicrophoneLaunchError(MicrophoneUse use);
// Request only the microphone. The callback may run on another thread.
void RequestRecordingAccess(std::function<void(bool)> complete);
#else
inline std::string_view MicrophoneLaunchError(MicrophoneUse) { return {}; }
#endif

} // namespace GameEngine::Platform
