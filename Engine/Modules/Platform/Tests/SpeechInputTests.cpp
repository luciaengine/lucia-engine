#include "Platform/MicrophoneAccess.h"
#include "Platform/SpeechInput.h"
#include "Platform/SpeechOutput.h"

#include <gtest/gtest.h>

using GameEngine::Platform::SpeechInput;

// Browser availability depends on the active page and its runtime.
#if !defined(__EMSCRIPTEN__)
TEST(SpeechInput, NativeDictationAvailabilityMatchesTheSystemBackend)
{
#if defined(__APPLE__) && !defined(GE_PLATFORM_MOBILE)
    EXPECT_TRUE(SpeechInput::IsAvailable());
#else
    EXPECT_FALSE(SpeechInput::IsAvailable());
#endif
}
#endif

#if defined(__APPLE__) && !defined(GE_PLATFORM_MOBILE)
TEST(SpeechInput, CommandLineLaunchCannotPromptOnBehalfOfTheParentApplication)
{
    using namespace GameEngine::Platform;
    ASSERT_NE(MicrophoneLaunchError(MicrophoneUse::Dictation).find("Finder"), std::string_view::npos);
    EXPECT_NE(MicrophoneLaunchError(MicrophoneUse::Recording).find("Finder"), std::string_view::npos);
    SpeechInput input;
    SpeechInput::Callbacks callbacks;
    std::string error;
    callbacks.State = [&error](bool listening, const std::string& message) {
        EXPECT_FALSE(listening);
        error = message;
    };
    input.Start(std::move(callbacks));
    EXPECT_FALSE(input.IsRunning());
    EXPECT_NE(error.find("Finder"), std::string::npos);
}
#endif

// A session that never started is not running, and Finish and Cancel on it do nothing (they never
// ask for permission and never call back).
TEST(SpeechInput, AnUnstartedSessionIsIdleAndStopsSafely)
{
    SpeechInput input;
    EXPECT_FALSE(input.IsRunning());
    input.Poll();
    input.Finish();
    input.Cancel();
    input.Poll();
    EXPECT_FALSE(input.IsRunning());
}

TEST(SpeechOutput, StoppingBeforeAReplyAndRejectingBadTextNeverStartsTheSpeaker)
{
    using GameEngine::Platform::SpeechOutput;
    SpeechOutput voice;
    EXPECT_FALSE(voice.IsSpeaking());
    voice.Stop();
    EXPECT_FALSE(voice.Speak({}));
    EXPECT_FALSE(voice.Speak(std::string_view("title\0secret", 12)));
    EXPECT_FALSE(voice.Speak("\xff"));
    voice.Stop();
    EXPECT_FALSE(voice.IsSpeaking());
#if (!defined(__APPLE__) || defined(GE_PLATFORM_MOBILE)) && !defined(__EMSCRIPTEN__)
    EXPECT_FALSE(SpeechOutput::IsAvailable());
    EXPECT_FALSE(voice.Speak("not available"));
#endif
}
