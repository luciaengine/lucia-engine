#include "LiveTuningPanel.h"

#include "CreatorPlaytests.h"
#include "CreatorSessionService.h"
#include "DebugServer/DebugServerReply.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/Dropdown.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/TextField.h"
#include "UI/StyleUtil.h"

#include <algorithm>

namespace GameEngine::CreatorSession
{
namespace
{
std::string KindLabel(const IntentRecord& intent)
{
    if (intent.Kind == "editor_ui")
        return "Editor UI";
    if (intent.Kind == "engine_feature")
        return "Engine feature";
    if (intent.Kind == "art_direction")
        return "Art direction";
    if (intent.Kind == "constraint")
        return "Constraint";
    if (intent.Kind == "rule")
        return "Game rule";
    return "Goal";
}

std::string ResultLabel(const nlohmann::json& result)
{
    if (result.is_null())
        return {};
    if (Editor::IsRefusal(result))
        return Editor::RefusalReason(result);
    const auto name = result.value("planId", "Playtest");
    if (result.value("passed", false))
    {
        const auto count = result.at("checksPassed").get<size_t>();
        return name + " passed. " + std::to_string(count) + (count == 1 ? " check." : " checks.");
    }

    auto text = name + " stopped at step " + std::to_string(result.value("stepsCompleted", 0) + 1) + ". ";
    const auto step = result.find("failedStep");
    if (step != result.end() && step->contains("id") && step->contains("value") &&
        result.contains("observed") && result.at("observed").is_string())
        return text + step->at("id").get<std::string>() + " showed “" + result.at("observed").get<std::string>()
             + "”. Expected “" + step->at("value").get<std::string>() + "”.";
    if (step != result.end() && step->contains("name"))
        text += "Check " + step->at("name").get<std::string>() + ". ";
    return text + result.value("reason", "Check the game state.");
}
} // namespace

void LiveTuningPanel::BindWorkflow()
{
    m_PlanChoice = dynamic_cast<Dropdown*>(FindById("PlaytestChoice"_sid));
    m_IntentChoice = dynamic_cast<Dropdown*>(FindById("IntentChoice"_sid));
    m_PlanDetail = dynamic_cast<Label*>(FindById("PlaytestPlan"_sid));
    m_TestResult = dynamic_cast<Label*>(FindById("PlaytestResult"_sid));
    m_RunButton = dynamic_cast<Button*>(FindById("RunPlaytest"_sid));
    m_StopButton = dynamic_cast<Button*>(FindById("StopPlaytest"_sid));
    m_PinRun = dynamic_cast<Button*>(FindById("PinRunFeedback"_sid));
    m_IntentSummary = dynamic_cast<Label*>(FindById("IntentSummary"_sid));
    m_IntentChecks = dynamic_cast<Label*>(FindById("IntentChecks"_sid));
    m_IntentCount = dynamic_cast<Label*>(FindById("IntentCount"_sid));
    m_IntentReview = FindById("IntentReview"_sid);
    if (m_PlanChoice)
        m_PlanChoice->SetOnValueChanged([this](const std::string&) { ShowPlan(); });
    if (m_IntentChoice)
        m_IntentChoice->SetOnValueChanged([this](const std::string&) { ShowIntent(); });
    if (auto* refresh = dynamic_cast<Button*>(FindById("RefreshPlaytests"_sid)))
        refresh->SetOnClick([this](const UIEvent&) { ReloadPlaytests(); });
    if (auto* keep = dynamic_cast<Button*>(FindById("IntentKeep"_sid)))
        keep->SetOnClick([this](const UIEvent&) { ReviewProposal(true); });
    if (auto* reject = dynamic_cast<Button*>(FindById("IntentReject"_sid)))
        reject->SetOnClick([this](const UIEvent&) { ReviewProposal(false); });
    if (m_PinRun)
        m_PinRun->SetOnClick([this](const UIEvent&) {
            if (m_FeedbackInput && !m_DisplayedReport.empty())
                SubmitFeedbackNote(m_FeedbackInput->GetValue(), "feel", true);
        });
    if (m_StopButton)
        m_StopButton->SetOnClick([](const UIEvent&) { CreatorSessionService::Get().StopPlaytest(); });
    if (m_RunButton)
        m_RunButton->SetOnClick([this](const UIEvent&) {
            if (!m_PlanChoice || !m_TestResult)
                return;
            const auto selected = std::ranges::find(m_Encounters, m_PlanChoice->GetSelectedValue(), &Encounter::Id);
            if (selected == m_Encounters.end() || selected->Digest.empty())
                return;
            if (!CreatorSessionService::Get().RunInPanel(selected->Id, selected->Digest))
                m_TestResult->SetText("Another test is running or playtests are unavailable.");
        });
    if (m_ProjectEpoch == CreatorSessionService::Get().Session().Epoch())
    {
        // Stylesheet and layout reloads keep the current project's unfinished note.
        ReloadPlaytests();
        ReloadIntents();
        ShowResult();
    }
    RefreshWorkflow();
}

void LiveTuningPanel::RefreshWorkflow()
{
    auto& service = CreatorSessionService::Get();
    const auto& session = service.Session();
    const bool projectChanged = m_ProjectEpoch != session.Epoch();
    if (projectChanged)
    {
        m_ProjectEpoch = session.Epoch();
        if (m_FeedbackInput)
            m_FeedbackInput->SetValueWithoutNotify("");
        if (m_FeedbackStatusLabel)
            m_FeedbackStatusLabel->SetText("");
    }
    if (projectChanged || m_PlaytestVersion != service.PlaytestVersion())
        ReloadPlaytests();
    if (projectChanged || m_TestVersion != service.TestVersion() || m_Playing != service.Live().Playing())
    {
        m_Playing = service.Live().Playing();
        ShowPlan();
        ShowResult();
    }
    if (projectChanged || m_ProposalCount != session.Intents().size())
        ReloadIntents();
}

void LiveTuningPanel::ReloadPlaytests()
{
    if (!m_PlanChoice)
        return;
    auto& service = CreatorSessionService::Get();
    m_PlaytestVersion = service.PlaytestVersion();
    const auto plans = CreatorPlaytests::List(service.BoundProjectRoot(), {});
    const auto previous = m_PlanChoice->GetSelectedValue();
    m_Encounters.clear();
    std::vector<Dropdown::Option> choices;
    int selected = 0;
    size_t longest = 0;
    if (plans.contains("plans"))
    {
        for (const auto& entry : plans.at("plans"))
        {
            Encounter plan;
            plan.Id = entry.at("planId").get<std::string>();
            plan.Digest = entry.value("planSha256", "");
            plan.Steps = entry.value("stepCount", 0u);
            plan.Detail = entry.value("error", "");
            if (plan.Steps > longest)
            {
                longest = plan.Steps;
                selected = static_cast<int>(choices.size());
            }
            choices.push_back({plan.Id, plan.Id, ""});
            m_Encounters.push_back(std::move(plan));
        }
    }
    if (choices.empty())
        choices.push_back({"", "No saved tests", ""});
    const auto current = std::ranges::find(choices, previous, &Dropdown::Option::value);
    if (current != choices.end())
        selected = static_cast<int>(current - choices.begin());
    m_PlanChoice->SetOptions(choices, selected);
    ShowPlan();
    if (m_PlanDetail && Editor::IsRefusal(plans))
        m_PlanDetail->SetText(Editor::RefusalReason(plans));
}

void LiveTuningPanel::ShowPlan()
{
    if (!m_PlanDetail || !m_RunButton || !m_StopButton || !m_PlanChoice)
        return;
    const auto& service = CreatorSessionService::Get();
    const auto selected = std::ranges::find(m_Encounters, m_PlanChoice->GetSelectedValue(), &Encounter::Id);
    const bool runnable = selected != m_Encounters.end() && !selected->Digest.empty();
    m_PlanChoice->SetEnabled(!service.Running() && !m_Encounters.empty());
    m_RunButton->SetEnabled(runnable && m_Playing);
    UIUtil::SetClassPresent(*m_RunButton, "hidden", service.Running());
    UIUtil::SetClassPresent(*m_StopButton, "hidden", !service.Running());
    if (selected == m_Encounters.end())
        m_PlanDetail->SetText("Ask the assistant to save a playtest for this project.");
    else if (!runnable)
        m_PlanDetail->SetText(selected->Detail);
    else
        m_PlanDetail->SetText(std::to_string(selected->Steps) + (selected->Steps == 1 ? " step" : " steps") +
            (m_Playing ? " from the current game state." : ". Enter Play to run this test."));
}

void LiveTuningPanel::ShowResult()
{
    const auto& service = CreatorSessionService::Get();
    m_TestVersion = service.TestVersion();
    const auto& result = service.LastTest();
    m_DisplayedReport = result.is_object() ? result.value("reportId", "") : "";
    if (m_PinRun)
        m_PinRun->SetEnabled(!m_DisplayedReport.empty());
    if (m_TestResult)
    {
        auto label = service.Running() ? "Running " + service.TestName() + "..." : ResultLabel(result);
        if (result.contains("reportError"))
            label += " The report could not be saved.";
        m_TestResult->SetText(label);
        UIUtil::SetClassPresent(*m_TestResult, "hidden", label.empty());
    }
}

void LiveTuningPanel::ReloadIntents()
{
    if (!m_IntentChoice || !m_IntentCount)
        return;
    const auto& intents = CreatorSessionService::Get().Session().Intents();
    m_ProposalCount = intents.size();
    size_t pending = 0;
    int selected = 0;
    std::vector<Dropdown::Option> choices;
    for (const auto& intent : intents)
    {
        if (intent.Decision == IntentDecision::Proposed && ++pending == 1)
            selected = static_cast<int>(choices.size());
        const auto label = KindLabel(intent) + " · " + std::string(ToString(intent.Decision)) +
                           " · " + std::to_string(choices.size() + 1);
        choices.push_back({intent.IntentId, label, ""});
    }
    m_IntentCount->SetText(pending ? std::to_string(pending) + " to review" : "");
    UIUtil::SetClassPresent(*m_IntentChoice, "hidden", choices.empty());
    m_IntentChoice->SetOptions(choices, selected);
    ShowIntent();
}

void LiveTuningPanel::ShowIntent()
{
    if (!m_IntentChoice || !m_IntentSummary || !m_IntentChecks || !m_IntentReview)
        return;
    const auto& intents = CreatorSessionService::Get().Session().Intents();
    m_DisplayedIntent = m_IntentChoice->GetSelectedValue();
    const auto it = std::ranges::find(intents, m_DisplayedIntent, &IntentRecord::IntentId);
    UIUtil::SetClassPresent(*m_IntentReview, "hidden", it == intents.end() || it->Decision != IntentDecision::Proposed);
    std::string checks;
    if (it != intents.end())
    {
        m_IntentSummary->SetText(it->Summary);
        if (it->Kind == "editor_ui" || it->Kind == "engine_feature")
        {
            if (it->Decision == IntentDecision::Proposed)
                checks = "Accept saves this request for development. Your running editor stays unchanged.";
            else if (it->Decision == IntentDecision::Accepted)
                checks = "Request saved. Native engine changes need a separate build.";
        }
        for (const auto& criterion : it->AcceptanceCriteria)
            checks += (checks.empty() ? "• " : "\n• ") + criterion;
    }
    else
        m_IntentSummary->SetText("Ask for a game decision, an editor UI change or a new engine feature.");
    m_IntentChecks->SetText(checks);
    UIUtil::SetClassPresent(*m_IntentChecks, "hidden", checks.empty());
}

void LiveTuningPanel::ReviewProposal(bool accept)
{
    if (CreatorSessionService::Get().ReviewIntent(m_DisplayedIntent, accept))
        ReloadIntents();
    else if (m_IntentChecks)
        m_IntentChecks->SetText("This proposal changed or could not be saved.");
}
} // namespace GameEngine::CreatorSession
