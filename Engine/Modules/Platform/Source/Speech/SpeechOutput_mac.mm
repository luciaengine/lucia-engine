#include "Platform/SpeechOutput.h"

#import <AVFoundation/AVFoundation.h>

namespace GameEngine::Platform
{
struct SpeechOutput::Impl
{
    AVSpeechSynthesizer* Synthesizer = nil;
};

SpeechOutput::SpeechOutput() : m_Impl(std::make_unique<Impl>()) {}

SpeechOutput::~SpeechOutput()
{
    Stop();
}

bool SpeechOutput::IsAvailable()
{
    return [AVSpeechSynthesisVoice speechVoices].count != 0;
}

bool SpeechOutput::Speak(std::string_view text)
{
    if (text.empty() || text.find('\0') != std::string_view::npos)
        return false;
    NSString* words = [[NSString alloc] initWithBytes:text.data() length:text.size() encoding:NSUTF8StringEncoding];
    if (!words || !IsAvailable())
        return false;
    if (!m_Impl->Synthesizer)
        m_Impl->Synthesizer = [[AVSpeechSynthesizer alloc] init];
    if (!m_Impl->Synthesizer)
        return false;
    [m_Impl->Synthesizer speakUtterance:[AVSpeechUtterance speechUtteranceWithString:words]];
    return true;
}

void SpeechOutput::Stop()
{
    [m_Impl->Synthesizer stopSpeakingAtBoundary:AVSpeechBoundaryImmediate];
}

bool SpeechOutput::IsSpeaking() const
{
    return [m_Impl->Synthesizer isSpeaking];
}
} // namespace GameEngine::Platform
