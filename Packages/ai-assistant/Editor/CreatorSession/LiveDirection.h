#pragma once

#include "LiveTuningSchema.h"

namespace GameEngine::CreatorSession
{
class CreatorSessionService;

/// A single value proposal tied to the exact field and starting value the creator saw.
/// Only Apply writes to the game. The model never supplies a target or an operation.
class LiveDirection
{
public:
    enum class State { Idle, NeedsAssistant, Preview, Refused, Applied, Stopped };

    void Prepare(CreatorSessionService& service, std::string_view key, std::string_view words, bool hasReference,
                 bool alternative = false);
    void ReadSuggestion(std::string_view reply);
    void Stop();
    bool Check(CreatorSessionService& service);
    bool Apply(CreatorSessionService& service);

    State Status() const { return m_State; }
    const std::string& Message() const { return m_Message; }
    const std::string& Request() const { return m_Request; }
    const std::string& Key() const { return m_Key.KeyId; }
    double Value() const { return m_Value; }
    double Start() const { return m_Start; }
    const TuningKeyDescriptor& Control() const { return m_Key; }
    static std::string_view Instructions();

private:
    void Preview(double value, std::string reason = {});
    void Refuse(std::string reason);

    State m_State = State::Idle;
    TuningKeyDescriptor m_Key;
    std::string m_Message;
    std::string m_Binding;
    std::string m_Request;
    uint64_t m_Epoch = 0;
    uint64_t m_Revision = 0;
    float m_Start = 0;
    double m_Value = 0;
    bool m_Reset = false;
};
} // namespace GameEngine::CreatorSession
