#include "Platform/SpeechOutput.h"

namespace GameEngine::Platform
{
struct SpeechOutput::Impl {};
SpeechOutput::SpeechOutput() = default;
SpeechOutput::~SpeechOutput() = default;
bool SpeechOutput::IsAvailable() { return false; }
bool SpeechOutput::Speak(std::string_view) { return false; }
void SpeechOutput::Stop() {}
bool SpeechOutput::IsSpeaking() const { return false; }
} // namespace GameEngine::Platform
