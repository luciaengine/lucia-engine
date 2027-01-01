#include "Audio/VoiceNote.h"

#include "Audio/AudioDiff.h"
#include "Platform/MicrophoneAccess.h"

#ifdef __EMSCRIPTEN__
#include "VoiceNote_Web.h"
#else
#include "Audio/AudioDecoderConfig.h"
#endif

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <utility>
#include <vector>

namespace GameEngine::Audio
{
struct VoiceNote::Impl
{
    Phase State = Phase::Idle;
    std::string Message;
    std::string Recording;
#ifdef __EMSCRIPTEN__
    int Session = 0;

    void Close()
    {
        if (Session)
            GeVoiceNoteCancel(std::exchange(Session, 0));
    }
#else
    std::shared_ptr<std::atomic<int>> Permission;
    std::shared_ptr<const std::string> Source;
    std::unique_ptr<ma_device> Device;
    std::unique_ptr<ma_decoder> Decoder;
    std::vector<float> Samples;
    std::atomic<unsigned> Frames{0};
    std::atomic<bool> Complete{false};
    std::chrono::steady_clock::time_point Deadline;

    static void Transfer(ma_device* device, void* output, const void* input, ma_uint32 frames)
    {
        auto& self = *static_cast<Impl*>(device->pUserData);
        if (device->type == ma_device_type_playback)
        {
            ma_uint64 read = 0;
            ma_decoder_read_pcm_frames(self.Decoder.get(), output, frames, &read);
            if (read < frames)
            {
                std::fill_n(static_cast<float*>(output) + 2 * read, 2 * (frames - read), 0.0f);
                self.Complete = true;
            }
            return;
        }

        // The input thread owns the buffer until Close joins it. Never allocate, encode
        // or dispatch UI callbacks here, even when the time limit is reached.
        const unsigned offset = self.Frames.load();
        const unsigned count = std::min<unsigned>(frames, kMaxFrames - offset);
        if (input && count)
        {
            std::copy_n(static_cast<const float*>(input), count, self.Samples.data() + offset);
            self.Frames = offset + count;
        }
        if (!input || offset + count == kMaxFrames)
            self.Complete = true;
    }

    bool Start(ma_device_type type)
    {
        auto config = ma_device_config_init(type);
        const bool capture = type == ma_device_type_capture;
        config.sampleRate = capture ? kSampleRate : Decoder->outputSampleRate;
        config.capture.format = config.playback.format = ma_format_f32;
        config.capture.channels = 1;
        config.playback.channels = 2;
        config.dataCallback = Transfer;
        config.pUserData = this;
        Complete = false;
        auto device = std::make_unique<ma_device>();
        if (ma_device_init(nullptr, &config, device.get()) != MA_SUCCESS)
            return false;
        Device = std::move(device);
        return ma_device_get_context(Device.get())->backend != ma_backend_null &&
               ma_device_start(Device.get()) == MA_SUCCESS;
    }

    void Close()
    {
        Permission.reset();
        if (Device)
        {
            ma_device_uninit(Device.get());
            Device.reset();
        }
        if (Decoder)
        {
            ma_decoder_uninit(Decoder.get());
            Decoder.reset();
        }
        Source.reset();
    }
#endif

    void Fail(std::string message)
    {
        Close();
        State = Phase::Error;
        Message = std::move(message);
    }

    void Store(std::span<const float> mono)
    {
        Recording = Encode(mono);
        if (Recording.empty())
            return Fail("No audio was recorded. Try recording again.");
        State = Phase::Ready;
    }
};

VoiceNote::VoiceNote() : m_Impl(std::make_unique<Impl>()) {}
VoiceNote::~VoiceNote() { m_Impl->Close(); }

void VoiceNote::Record()
{
    Cancel();
    auto& note = *m_Impl;
    note.State = Phase::Requesting;
#ifdef __EMSCRIPTEN__
    note.Session = GeVoiceNoteStart(nullptr, 0, kSampleRate, kMaxFrames);
#elif defined(GE_PLATFORM_MOBILE)
    note.Fail("Choose an existing recording on this device.");
#else
    if (const auto failure = Platform::MicrophoneLaunchError(Platform::MicrophoneUse::Recording); !failure.empty())
        return note.Fail(std::string(failure));
    note.Permission = std::make_shared<std::atomic<int>>(0);
#ifdef __APPLE__
    // A reply after Cancel must never open the microphone for a different note.
    Platform::RequestRecordingAccess([permission = note.Permission](bool allowed) {
        permission->store(allowed ? 1 : -1);
    });
#else
    *note.Permission = 1;
#endif
#endif
}

void VoiceNote::Finish()
{
    auto& note = *m_Impl;
    if (note.State != Phase::Recording)
        return;
    note.State = Phase::Encoding;
#ifdef __EMSCRIPTEN__
    GeVoiceNoteFinish(note.Session);
#else
    note.Close();
    note.Store(std::span(note.Samples).first(note.Frames.load()));
    note.Samples.clear();
#endif
}

void VoiceNote::Play(std::shared_ptr<const std::string> bytes)
{
    Cancel();
    auto& note = *m_Impl;
    if (!bytes || bytes->empty())
        return note.Fail("Choose an audio file to preview.");
#ifdef __EMSCRIPTEN__
    note.Session = GeVoiceNoteStart(bytes->data(), bytes->size(), kSampleRate, kMaxFrames);
#else
    auto decoder = std::make_unique<ma_decoder>();
    auto config = MakeDecoderConfig();
    config.channels = 2;
    config.sampleRate = 48000;
    if (ma_decoder_init_memory(bytes->data(), bytes->size(), &config, decoder.get()) != MA_SUCCESS)
        return note.Fail("Cannot decode this audio file. Try a WAV recording.");
    note.Source = std::move(bytes);
    note.Decoder = std::move(decoder);
    if (!note.Start(ma_device_type_playback))
        return note.Fail("Cannot open the audio output.");
#endif
    note.State = Phase::Playing;
}

void VoiceNote::Cancel()
{
    auto& note = *m_Impl;
    note.Close();
#ifndef __EMSCRIPTEN__
    note.Samples.clear();
    note.Frames = 0;
#endif
    note.Recording.clear();
    note.Message.clear();
    note.State = Phase::Idle;
}

VoiceNote::Phase VoiceNote::Poll()
{
    auto& note = *m_Impl;
#ifdef __EMSCRIPTEN__
    if (!note.Session)
        return note.State;
    note.State = static_cast<Phase>(GeVoiceNotePhase(note.Session));
    if (note.State == Phase::Ready)
    {
        std::vector<float> mono(kMaxFrames);
        const int frames = GeVoiceNoteCopy(note.Session, mono.data(), kMaxFrames);
        note.Close();
        note.Store(std::span(mono).first(static_cast<unsigned>(std::max(frames, 0))));
    }
    else if (note.State == Phase::Error)
    {
        const int reason = GeVoiceNoteError(note.Session);
        note.Fail(reason == 1 ? "Microphone unavailable. Check your browser permissions." :
                  reason == 2 ? "This browser cannot play the audio file." :
                                "This browser could not finish recording. Try attaching a WAV file.");
    }
    else if (note.State == Phase::Idle)
        Cancel();
#else
    if (note.State == Phase::Requesting)
    {
        const auto granted = note.Permission->load();
        if (granted < 0)
            note.Fail("Microphone access was declined. You can still attach an audio file.");
        else if (granted > 0)
        {
            note.Permission.reset();
            note.Samples.resize(kMaxFrames);
            if (!note.Start(ma_device_type_capture))
                note.Fail("Cannot open the microphone. Check the input device and its permissions.");
            else
            {
                note.State = Phase::Recording;
                note.Deadline = std::chrono::steady_clock::now() + std::chrono::seconds(kMaxFrames / kSampleRate);
            }
        }
    }
    else if (note.State == Phase::Recording &&
             (note.Complete || std::chrono::steady_clock::now() >= note.Deadline))
        Finish();
    else if (note.State == Phase::Playing && note.Complete)
        Cancel();
#endif
    return note.State;
}

const std::string& VoiceNote::Error() const { return m_Impl->Message; }

unsigned VoiceNote::Seconds() const
{
#ifdef __EMSCRIPTEN__
    return m_Impl->Session ? GeVoiceNoteSeconds(m_Impl->Session) : 0;
#else
    return m_Impl->Frames.load() / kSampleRate;
#endif
}

std::string VoiceNote::TakeRecording()
{
    if (m_Impl->State != Phase::Ready)
        return {};
    auto bytes = std::move(m_Impl->Recording);
    Cancel();
    return bytes;
}

std::string VoiceNote::Encode(std::span<const float> mono)
{
    if (mono.empty() || mono.size() > kMaxFrames ||
        !std::all_of(mono.begin(), mono.end(), [](float sample) { return std::isfinite(sample); }))
        return {};
    const auto wav = EncodeWavPcm16(mono, kSampleRate);
    return {reinterpret_cast<const char*>(wav.data()), wav.size()};
}
} // namespace GameEngine::Audio
