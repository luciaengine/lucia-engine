#pragma once

#include <memory>
#include <span>
#include <string>

namespace GameEngine::Audio
{
/// A temporary microphone recording or preview. Creating this object never opens a device.
class VoiceNote
{
public:
    static constexpr unsigned kSampleRate = 24000;
    static constexpr unsigned kMaxFrames = 60 * kSampleRate;
    enum class Phase { Idle, Requesting, Recording, Encoding, Playing, Ready, Error };

    VoiceNote();
    ~VoiceNote();
    VoiceNote(const VoiceNote&) = delete;
    VoiceNote& operator=(const VoiceNote&) = delete;

    void Record();
    void Finish();
    void Play(std::shared_ptr<const std::string> bytes);
    void Cancel();
    Phase Poll();
    const std::string& Error() const;
    unsigned Seconds() const;
    std::string TakeRecording();

    static std::string Encode(std::span<const float> mono);

private:
    struct Impl;
    std::unique_ptr<Impl> m_Impl;
};
} // namespace GameEngine::Audio
