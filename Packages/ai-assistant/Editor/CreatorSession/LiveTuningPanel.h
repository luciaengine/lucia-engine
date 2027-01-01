#pragma once

#include "Events/Event.h"
#include "UI/AssetBoundDockPanel.h"

#include <memory>
#include <string_view>
#include <vector>

namespace GameEngine
{
class Button;
class Dropdown;
class Label;
class Slider;
class TextField;
}

namespace GameEngine::CreatorSession
{
class CreatorProjectPages;

/// Displays bound controls and pins notes to a playable revision.
class LiveTuningPanel final : public Editor::AssetBoundDockPanel
{
public:
    LiveTuningPanel();
    ~LiveTuningPanel() override;
    CreatorProjectPages* Pages() { return m_Projects.get(); }
    void RefreshKeys();
    void RefreshStatus();
    bool TriggerSliderDrag(std::string_view keyId, const std::vector<double>& samples);
    bool SubmitFeedbackNote(std::string_view note, std::string_view severity = "feel", bool forTest = false);

private:
    struct Row
    {
        std::string Key;
        std::string Unit;
        Label* Value = nullptr;
        Slider* Control = nullptr;
    };

    struct Encounter
    {
        std::string Id;
        std::string Digest;
        std::string Detail;
        size_t Steps = 0;
    };

    void BindWorkflow();
    void RefreshWorkflow();
    void ReloadPlaytests();
    void ShowPlan();
    void ShowResult();
    void ReviewProposal(bool accept);
    void ReloadIntents();
    void ShowIntent();
    void OnMountVisibilityChanged(bool isVisible) override;
    void OnLayoutBound() override;
    void OnLayoutReconciled() override;
    void CancelGesture();
    void ApplyTuningSample(std::string_view keyId, double rawValue, bool endGesture, bool reset = false);

    std::unique_ptr<CreatorProjectPages> m_Projects;
    Dropdown* m_PlanChoice = nullptr;
    Dropdown* m_IntentChoice = nullptr;
    Button* m_RunButton = nullptr;
    Button* m_StopButton = nullptr;
    Button* m_PinRun = nullptr;
    Label* m_PlanDetail = nullptr;
    Label* m_TestResult = nullptr;
    Label* m_IntentSummary = nullptr;
    Label* m_IntentChecks = nullptr;
    Label* m_IntentCount = nullptr;
    UIElement* m_IntentReview = nullptr;

    std::vector<Encounter> m_Encounters;
    std::string m_DisplayedIntent;
    std::string m_DisplayedReport;
    size_t m_ProposalCount = 0;
    uint64_t m_ProjectEpoch = 0;
    uint64_t m_PlaytestVersion = 0;
    uint64_t m_TestVersion = 0;
    bool m_Playing = false;
    Label* m_StatusLabel = nullptr;
    UIElement* m_KeysContainer = nullptr;
    TextField* m_FeedbackInput = nullptr;
    Label* m_FeedbackStatusLabel = nullptr;
    std::vector<Row> m_Rows;
    std::string m_Gesture;
    std::string m_DragBinding;
    std::string m_DragKey;
    std::string m_Binding;
    EventSubscription m_Update;
    uint64_t m_Generation = 0;
};
} // namespace GameEngine::CreatorSession
