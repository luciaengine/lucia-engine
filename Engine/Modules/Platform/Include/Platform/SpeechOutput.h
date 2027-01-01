#pragma once

#include <memory>
#include <string_view>

namespace GameEngine::Platform
{
/// Reads plain text with the system voice. Use on the main thread. Stop discards
/// the current utterance and every waiting one. Construction never plays audio.
class SpeechOutput
{
public:
    SpeechOutput();
    ~SpeechOutput();
    SpeechOutput(const SpeechOutput&) = delete;
    SpeechOutput& operator=(const SpeechOutput&) = delete;

    static bool IsAvailable();
    bool Speak(std::string_view text);
    void Stop();
    bool IsSpeaking() const;

private:
    struct Impl;
    std::unique_ptr<Impl> m_Impl;
};
} // namespace GameEngine::Platform
