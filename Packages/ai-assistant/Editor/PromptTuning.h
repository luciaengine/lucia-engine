#pragma once

#include "CreatorSession/LiveDirection.h"
#include "PromptFiles/PromptFile.h"

#include <functional>
#include <memory>

namespace GameEngine
{
class AgentConversationController;
class Button;
class Dropdown;
class Label;
class UIElement;

/// Runs the prompt's optional live control mode. Enter tries local commands first.
/// Only the Ask AI button can send a description and references to a provider.
class PromptTuning
{
public:
    using Notify = std::function<void(const std::string&)>;
    explicit PromptTuning(Notify notify);
    ~PromptTuning();

    void Bind(UIElement& owner);
    void Update();
    bool Active() const { return m_Active; }
    bool Submit(std::string_view text, std::vector<PromptFile> files, std::string source = "Keyboard",
                std::string parent = {}, std::string author = {});
    const CreatorSession::LiveDirection& Direction() const { return m_Direction; }
    const std::string& RequestId() const { return m_Request; }
    bool UseControl(std::string_view key = {}, std::string_view target = {});
    void SetActive(bool active);
    void Ask();
    void Apply();
    void Stop();
    const std::string& LastReply() const { return m_LastReply; }

private:
    void RecordSuggestion();
    void RefreshControls();
    void Clear();
    void Show(const std::string& message);

    Notify m_Notify;
    UIElement* m_Bar = nullptr;
    Button* m_Toggle = nullptr;
    Button* m_Ask = nullptr;
    Button* m_Apply = nullptr;
    Button* m_Stop = nullptr;
    Dropdown* m_Choice = nullptr;
    Label* m_Notice = nullptr;
    bool m_Active = false;
    bool m_Changing = false;
    uint64_t m_Generation = 0;
    uint64_t m_Epoch = 0;
    std::string m_LastReply;
    std::string m_Provider;
    std::string m_Request;
    std::string m_Proposal;
    uint64_t m_SetupGeneration = 0;
    std::vector<PromptFile> m_Images;
    CreatorSession::LiveDirection m_Direction;
    std::unique_ptr<AgentConversationController> m_Agent;
};
} // namespace GameEngine
