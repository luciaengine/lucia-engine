#include "Platform/SpeechInput.h"
#include "Platform/SpeechOutput.h"

#include "Types/Utf8.h"

#include <emscripten/emscripten.h>

#include <utility>

namespace GameEngine::Platform
{
namespace
{
// Keep the recognizer in the page. Only the editor's frame loop calls back into
// a panel, so a late result cannot enter a suspended or destroyed UI.
EM_JS_DEPS(StudioSpeech, "$lengthBytesUTF8,$stringToUTF8,$UTF8ToString");

EM_JS(int, GeSpeechCanListen, (), {
    return globalThis.isSecureContext &&
        typeof (globalThis.SpeechRecognition || globalThis.webkitSpeechRecognition) === 'function' ? 1 : 0;
});

EM_JS(int, GeSpeechListen, (int capacity), {
    if (Module.geDictation) return -5;
    const Recognition = globalThis.SpeechRecognition || globalThis.webkitSpeechRecognition;
    if (!Recognition || document.hidden) return -1;
    if (!Module.geDictationConsent) {
        if (!globalThis.confirm('Your browser may send audio to its speech service for transcription. Allow dictation in this tab?')) return -2;
        Module.geDictationConsent = true;
    }
    const id = Module.geNextDictation = ((Module.geNextDictation || 0) + 1) & 0x7fffffff || 1;
    const session = { id, status: 2, text: "", timer: 0 };
    Module.geDictation = session;
    const active = () => Module.geDictation === session && session.status > 0;
    const close = (status, abort = false) => {
        if (!active()) return;
        session.status = status;
        clearTimeout(session.timer);
        document.removeEventListener('visibilitychange', hide);
        globalThis.removeEventListener('pagehide', cancel);
        if (abort && session.mic) {
            try { session.mic.abort(); } catch {}
        }
        session.mic = null;
        if (status < 0) session.text = "";
    };
    const cancel = () => close(-3, true);
    const hide = () => { if (document.hidden) cancel(); };
    session.cancel = cancel;
    session.finish = () => {
        if (!active() || session.finishing) return;
        session.finishing = true;
        clearTimeout(session.timer);
        session.timer = setTimeout(cancel, 4000);
        try { session.mic.stop(); } catch { cancel(); }
    };
    try {
        const mic = session.mic = new Recognition();
        mic.lang = navigator.language;
        mic.interimResults = true;
        mic.continuous = false;
        mic.onstart = () => { if (active()) session.status = 1; };
        mic.onresult = event => {
            if (!active()) return;
            const phrases = [];
            let size = 0;
            for (let i = 0; i < event.results.length; ++i) {
                const phrase = event.results[i][0].transcript.trim();
                size += phrase.length + (i ? 1 : 0);
                if (size >= capacity) return close(-4, true);
                phrases.push(phrase);
            }
            const text = phrases.join(" ");
            if (lengthBytesUTF8(text) >= capacity || text.includes('\0')) return close(-4, true);
            session.text = text.trim();
        };
        mic.onerror = event => close(event.error === 'not-allowed' ? -2 : -1);
        mic.onend = () => close(session.text ? 0 : -1);
        document.addEventListener('visibilitychange', hide);
        globalThis.addEventListener('pagehide', cancel);
        session.timer = setTimeout(session.finish, 60000);
        mic.start();
    } catch { close(-1, true); }
    return id;
});

EM_JS(int, GeSpeechPoll, (int id, char* destination, int capacity), {
    const session = Module.geDictation;
    if (!session || session.id !== id) return -3;
    if (session.status >= 0 && session.text !== session.delivered) {
        stringToUTF8(session.text, destination, capacity);
        session.delivered = session.text;
    }
    return session.status;
});

EM_JS(void, GeSpeechFinish, (int id), {
    if (Module.geDictation?.id === id) Module.geDictation.finish();
});

EM_JS(void, GeSpeechCancel, (int id), {
    if (Module.geDictation?.id !== id) return;
    Module.geDictation.cancel();
    Module.geDictation = null;
});

EM_JS(int, GeSpeechCanSpeak, (), {
    return globalThis.speechSynthesis && typeof globalThis.SpeechSynthesisUtterance === 'function' ? 1 : 0;
});

EM_JS(int, GeSpeechSpeak, (const char* text, int length), {
    const synth = globalThis.speechSynthesis;
    if (!synth || document.hidden) return 0;
    const local = synth.getVoices().filter(v => v.localService);
    const language = navigator.language.split('-')[0];
    const voice = local.find(v => v.lang === navigator.language) ||
        local.find(v => v.lang.split('-')[0] === language);
    if (!voice && !Module.geNarrationConsent) {
        if (!globalThis.confirm('No matching local voice is ready. Your browser may send the text to a speech service. Allow this in this tab?')) return 0;
        Module.geNarrationConsent = true;
    }
    Module.geSpeaker?.stop();
    const id = Module.geNextSpeech = ((Module.geNextSpeech || 0) + 1) & 0x7fffffff || 1;
    const done = () => {
        if (Module.geSpeaker?.id !== id) return;
        document.removeEventListener('visibilitychange', hide);
        globalThis.removeEventListener('pagehide', stop);
        Module.geSpeaker = null;
    };
    const stop = () => {
        if (Module.geSpeaker?.id !== id) return;
        done();
        synth.cancel();
    };
    const hide = () => { if (document.hidden) stop(); };
    try {
        const line = new globalThis.SpeechSynthesisUtterance(UTF8ToString(text, length));
        line.lang = navigator.language;
        if (voice) line.voice = voice;
        line.onend = line.onerror = done;
        Module.geSpeaker = { id, stop, line };
        document.addEventListener('visibilitychange', hide);
        globalThis.addEventListener('pagehide', stop);
        synth.speak(line);
        return id;
    } catch { done(); return 0; }
});

EM_JS(int, GeSpeechSpeaking, (int id), {
    return Module.geSpeaker?.id === id ? 1 : 0;
});

EM_JS(void, GeSpeechStop, (int id), {
    if (Module.geSpeaker?.id === id) Module.geSpeaker.stop();
});

std::string DictationStatus(int status)
{
    switch (status)
    {
        case 0: return {};
        case 1: return "Listening. Click the microphone to stop.";
        case 2: return "Waiting for microphone access…";
        case -2: return "Allow speech recognition and microphone access in your browser to dictate.";
        case -3: return "Dictation stopped. Review your draft before sending.";
        case -4: return "Try dictating a shorter change.";
        case -5: return "Finish dictation in the other panel first.";
        default: return "Could not transcribe speech. Try again or type your change.";
    }
}
} // namespace

struct SpeechInput::Impl
{
    static constexpr int kCapacity = 32 * 1024;
    int Session = 0;
    int Status = 0;
    Callbacks Handlers;
    std::array<char, kCapacity> Text{};
};

SpeechInput::SpeechInput() = default;
SpeechInput::~SpeechInput() { Cancel(); }
bool SpeechInput::IsAvailable() { return GeSpeechCanListen() != 0; }
bool SpeechInput::IsRunning() const { return m_Impl && m_Impl->Session > 0; }

void SpeechInput::Start(Callbacks callbacks)
{
    Cancel();
    const int id = IsAvailable() ? GeSpeechListen(Impl::kCapacity) : -1;
    if (id <= 0)
    {
        if (callbacks.State)
            callbacks.State(false, DictationStatus(id));
        return;
    }
    m_Impl = std::make_shared<Impl>();
    m_Impl->Session = id;
    m_Impl->Handlers = std::move(callbacks);
    Poll();
}

void SpeechInput::Poll()
{
    const auto session = m_Impl;
    if (!session || !session->Session)
        return;
    session->Text.front() = '\0';
    const int status = GeSpeechPoll(session->Session, session->Text.data(), Impl::kCapacity);
    if (session->Text.front() && session->Handlers.Transcript)
        session->Handlers.Transcript(session->Text.data());
    // A transcript callback can cancel or replace its own session.
    if (!session->Session)
        return;
    if (status <= 0)
        GeSpeechCancel(std::exchange(session->Session, 0));
    else if (status == session->Status)
        return;
    session->Status = status;
    if (session->Handlers.State)
        session->Handlers.State(status > 0, DictationStatus(status));
}

void SpeechInput::Finish()
{
    if (IsRunning())
        GeSpeechFinish(m_Impl->Session);
}

void SpeechInput::Cancel()
{
    if (IsRunning())
        GeSpeechCancel(std::exchange(m_Impl->Session, 0));
    m_Impl.reset();
}

struct SpeechOutput::Impl
{
    int Session = 0;
};

SpeechOutput::SpeechOutput() : m_Impl(std::make_unique<Impl>()) {}
SpeechOutput::~SpeechOutput() { Stop(); }
bool SpeechOutput::IsAvailable() { return GeSpeechCanSpeak() != 0; }

bool SpeechOutput::Speak(std::string_view text)
{
    if (text.empty() || text.size() > 32 * 1024 || text.find('\0') != std::string_view::npos ||
        !IsValidUtf8(text) || !IsAvailable())
        return false;
    Stop();
    m_Impl->Session = GeSpeechSpeak(text.data(), static_cast<int>(text.size()));
    return m_Impl->Session != 0;
}

void SpeechOutput::Stop()
{
    if (m_Impl->Session)
        GeSpeechStop(std::exchange(m_Impl->Session, 0));
}

bool SpeechOutput::IsSpeaking() const
{
    return m_Impl->Session != 0 && GeSpeechSpeaking(m_Impl->Session) != 0;
}
} // namespace GameEngine::Platform
