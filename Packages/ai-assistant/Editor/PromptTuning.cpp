#include "PromptTuning.h"

#include "AgentConversationController.h"
#include "AgentSessionState.h"
#include "AiAssistantSettings.h"
#include "CreatorSession/CreatorSessionService.h"
#include "Types/FormatNumber.h"
#include "Types/StringUtils.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/Dropdown.h"
#include "UI/Controls/Label.h"
#include "UI/StyleUtil.h"

#include <algorithm>

namespace GameEngine
{
namespace
{
using CreatorSession::CreatorSessionService;
using State = CreatorSession::LiveDirection::State;
} // namespace

PromptTuning::PromptTuning(Notify notify) : m_Notify(std::move(notify)) {}
PromptTuning::~PromptTuning() = default;

void PromptTuning::Bind(UIElement& owner)
{
    m_Bar = owner.FindById("PromptTuneBar"_sid);
    m_Toggle = dynamic_cast<Button*>(owner.FindById("PromptTuneLocally"_sid));
    m_Ask = dynamic_cast<Button*>(owner.FindById("PromptTuneAsk"_sid));
    m_Apply = dynamic_cast<Button*>(owner.FindById("PromptTuneApply"_sid));
    m_Stop = dynamic_cast<Button*>(owner.FindById("PromptTuneStop"_sid));
    m_Choice = dynamic_cast<Dropdown*>(owner.FindById("PromptTuneChoice"_sid));
    m_Notice = dynamic_cast<Label*>(owner.FindById("PromptTuneNotice"_sid));
    if (!m_Toggle || !m_Bar || !m_Ask || !m_Apply || !m_Stop || !m_Choice || !m_Notice)
    {
        m_Bar = nullptr;
        m_Active = false;
        Clear();
        return;
    }
    m_Toggle->SetOnClick([this](const UIEvent&) { SetActive(!m_Active); });
    m_Ask->SetOnClick([this](const UIEvent&) { Ask(); });
    m_Apply->SetOnClick([this](const UIEvent&) { Apply(); });
    m_Stop->SetOnClick([this](const UIEvent&) { Stop(); });
    m_Choice->SetOnValueChanged([this](const std::string&) {
        if (!m_Changing)
        {
            Clear();
            Update();
        }
    });
    SetActive(m_Active);
}

void PromptTuning::SetActive(bool active)
{
    Clear();
    m_Active = active;
    m_Toggle->SetText(active ? "Chat" : "Tune");
    m_Toggle->SetTooltip(active ? "Back to chat" : "Preview one change from text, voice, or a reference while playing");
    UIUtil::SetClassPresent(*m_Bar, "hidden", !active);
    if (active)
        RefreshControls();
    Update();
}

void PromptTuning::RefreshControls()
{
    auto& service = CreatorSessionService::Get();
    m_Generation = service.Tuning().Generation();
    m_Epoch = service.Session().Epoch();
    std::vector<Dropdown::Option> choices;
    for (const auto& key : service.Live().Controls())
        choices.push_back({key.KeyId, key.Label, key.ComponentName});
    const bool ready = !choices.empty();
    if (!ready)
        choices.push_back({"", "Select an object in Play", ""});
    m_Changing = true;
    m_Choice->SetOptions(choices);
    m_Choice->SetEnabled(ready);
    m_Changing = false;
}

bool PromptTuning::UseControl(std::string_view key, std::string_view target)
{
    if (!m_Bar)
        return false;
    auto& service = CreatorSessionService::Get();
    if (!key.empty())
    {
        const auto* field = service.Tuning().FindKey(key);
        if (!field || (!target.empty() && field->TargetEntityId != target))
            return false;
    }
    if (!m_Active)
        SetActive(true);
    if (!key.empty())
        m_Choice->SetSelectedValue(std::string(key));
    return key.empty() || m_Choice->GetSelectedValue() == key;
}

void PromptTuning::RecordSuggestion()
{
    if (m_Request.empty())
        return;
    auto& session = CreatorSessionService::Get().Session();
    const bool ready = m_Direction.Status() == State::Preview;
    m_Proposal = session.Record("proposal", "Lucia", m_Provider.empty() ? "Local" : m_Provider,
        m_Direction.Message(), {{"outcome", ready ? "Preview" : "Refused"}, {"from", m_Direction.Start()},
                                {"to", ready ? m_Direction.Value() : m_Direction.Start()}}, m_Request);
}

void PromptTuning::Clear()
{
    if (!m_Proposal.empty() && m_Direction.Status() == State::Preview)
        CreatorSessionService::Get().Session().Record("review", "Editor", "Preview", "Preview closed",
                                                      {{"outcome", "Closed"}}, m_Proposal);
    m_Proposal.clear();
    m_Request.clear();
    m_Agent.reset();
    m_Direction = {};
    m_Images.clear();
    m_LastReply.clear();
    m_Provider.clear();
}

void PromptTuning::Stop()
{
    Clear();
    m_Direction.Stop();
    Show(m_Direction.Message());
}

void PromptTuning::Show(const std::string& message)
{
    m_Notice->SetText(message);
    m_LastReply = message;
    m_Notify(m_LastReply);
    Update();
}

bool PromptTuning::Submit(std::string_view text, std::vector<PromptFile> files, std::string source,
                          std::string parent, std::string author)
{
    if (!m_Active)
        return false;
    if (EqualsIgnoreCase(text, "apply") || EqualsIgnoreCase(text, "apply it") || EqualsIgnoreCase(text, "apply."))
    {
        if (!files.empty() || m_Direction.Status() != State::Preview)
        {
            m_Notice->SetText("Review a value before applying it.");
            return false;
        }
        Apply();
        return true;
    }
    if (std::ranges::any_of(files, [](const auto& file) { return file.Kind != PromptFileKind::Image; }))
    {
        m_Notice->SetText("Use only images or short videos for a tuning suggestion.");
        return false;
    }
    Clear();
    auto& service = CreatorSessionService::Get();
    const bool variation = !parent.empty();
    m_Direction.Prepare(service, m_Choice->GetSelectedValue(), text, !files.empty(), variation);
    if (m_Direction.Status() == State::Preview || m_Direction.Status() == State::NeedsAssistant)
    {
        const auto& key = m_Direction.Control();
        m_Request = service.RecordRequest(variation ? "variation" : "prompt", author.empty() ? "You" : author,
            std::move(source), std::string(text), files,
            {{"mode", "tune"}, {"key", key.KeyId}, {"target", key.TargetEntityId},
             {"control", key.Label}, {"start", m_Direction.Start()}, {"unit", key.Unit}}, std::move(parent));
        if (m_Direction.Status() == State::Preview)
            RecordSuggestion();
    }
    if (m_Direction.Status() == State::NeedsAssistant)
    {
        m_Provider = AiAssistantSettings::Provider();
        m_SetupGeneration = AiAssistantSettings::SetupGeneration();
        m_Images = std::move(files);
        std::string message = m_Direction.Message() + " “" + std::string(text) + "”";
        for (const auto& file : m_Images)
            message += " · " + file.Name;
        Show(message);
    }
    else
        Show(m_Direction.Message());
    return m_Direction.Status() != State::Refused;
}

void PromptTuning::Ask()
{
    if (!m_Active || m_Agent || m_Direction.Status() != State::NeedsAssistant ||
        m_SetupGeneration != AiAssistantSettings::SetupGeneration() || m_Provider != AiAssistantSettings::Provider())
        return;
    if (!m_Direction.Check(CreatorSessionService::Get()))
        return Show(m_Direction.Message());
    m_Agent = AgentConversationController::Preview(AgentSessionState::Get().Provider(m_Provider),
        std::string(CreatorSession::LiveDirection::Instructions()), m_Direction.Request(), std::move(m_Images),
        AiAssistantSettings::Model(m_Provider), AiAssistantSettings::Effort(m_Provider));
    if (!m_Agent)
    {
        Clear();
        Show("Check the selected connection and try again.");
        return;
    }
    m_Notice->SetText("Waiting for one suggestion. Keep playing or stop the request.");
    Update();
}

void PromptTuning::Apply()
{
    if (m_Active && m_Direction.Status() == State::Preview)
    {
        if (!m_Provider.empty() && m_SetupGeneration != AiAssistantSettings::SetupGeneration())
            return Stop();
        auto& service = CreatorSessionService::Get();
        auto& session = service.Session();
        CreatorSession::CreatorSession::Origin origin(session, m_Proposal);
        const bool applied = m_Direction.Apply(service);
        if (!m_Proposal.empty())
            session.Record("review", "You", "Preview", m_Direction.Message(),
                           {{"outcome", applied ? "Applied" : "Refused"}}, m_Proposal);
        Show(m_Direction.Message());
    }
}

void PromptTuning::Update()
{
    if (!m_Bar)
        return;
    auto& service = CreatorSessionService::Get();
    UIUtil::SetClassPresent(*m_Toggle, "hidden", !m_Active && !service.Live().Playing());
    if (!m_Active)
        return;
    if (m_Generation != service.Tuning().Generation() || m_Epoch != service.Session().Epoch())
    {
        const bool pending = m_Direction.Status() == State::NeedsAssistant || m_Direction.Status() == State::Preview;
        Clear();
        RefreshControls();
        if (pending)
            return Show("The selection changed. Try again on the current control.");
    }
    const auto state = m_Direction.Status();
    if (state == State::NeedsAssistant || state == State::Preview)
    {
        if ((!m_Provider.empty() && m_SetupGeneration != AiAssistantSettings::SetupGeneration()) ||
            !m_Direction.Check(service))
        {
            Clear();
            return Show("The game, control or connection changed. Your newer choice was kept.");
        }
    }
    if (m_Agent)
    {
        m_Agent->Update();
        if (!m_Agent->IsBusy())
        {
            const auto messages = m_Agent->GetConversation().Messages();
            if (messages.empty() || messages.back().Status != MessageStatus::Complete || messages.back().Truncated)
            {
                const auto message = messages.empty() ? std::string{} : messages.back().Text;
                Clear();
                return Show(message.empty() ? "No suggestion received. Try a value instead." : message);
            }
            m_Direction.ReadSuggestion(messages.back().Text);
            RecordSuggestion();
            m_Agent.reset();
            return Show(m_Direction.Message());
        }
    }
    UIUtil::SetClassPresent(*m_Ask, "hidden", state != State::NeedsAssistant || m_Agent);
    UIUtil::SetClassPresent(*m_Apply, "hidden", state != State::Preview);
    UIUtil::SetClassPresent(*m_Stop, "hidden", state != State::Preview && state != State::NeedsAssistant);
    if (m_LastReply.empty())
    {
        const auto key = m_Choice->GetSelectedValue();
        const auto* field = service.Tuning().FindKey(key);
        const auto value = service.Live().ValueFor(key);
        std::string hint = "Enter Play and select the object to change.";
        if (field && value)
            hint = "Now " + FormatFloat(*value, 6) + (field->Unit.empty() ? "" : " " + field->Unit) +
                ". Enter previews locally. Only Ask AI sends a request.";
        if (m_Notice->GetText() != hint)
            m_Notice->SetText(hint);
    }
}
} // namespace GameEngine
