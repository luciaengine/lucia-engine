#pragma once

#include "UI/Controls/DockPanel.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace GameEngine
{
class Button;
class Label;
class Slider;
class TextInput;
}

namespace GameEngine::CreatorSession
{

/// Thin dockable panel surfacing LiveTuningRegistry sliders alongside Play Mode.
/// Slider drags emit coalesced EditCommands under a shared GestureId and forward
/// ImmediateLive patches through EditorSceneCommands. Includes a one-click
/// state-bound playtest feedback strip bound to checkpoint + artifact digest.
class LiveTuningPanel final : public DockPanel
{
public:
    LiveTuningPanel();

    /// Rebuilds the slider rows from CreatorSessionService::Get().Tuning().
    void RefreshKeys();

    /// Updates the header label displaying the four-pointer summary.
    void RefreshStatus();

    /// Programmatically drives a continuous slider drag for a key, coalescing all
    /// samples into one undo step and committing through the live ECS bridge.
    /// Returns false if the key is unknown.
    bool TriggerSliderDrag(std::string_view keyId, const std::vector<double>& samples);

    /// Submits a state-bound playtest feedback note bound to the active checkpoint
    /// and artifact digest (auto-creating a checkpoint if none is active yet).
    bool SubmitFeedbackNote(std::string_view note, std::string_view severity = "feel");

private:
    void ApplyTuningSample(std::string_view keyId, double rawValue, bool endGesture);
    std::string EnsureActiveGestureId(std::string_view keyId);

    Label* m_StatusLabel = nullptr;
    UIElement* m_KeysContainer = nullptr;
    TextInput* m_FeedbackInput = nullptr;
    Button* m_FeedbackButton = nullptr;
    Label* m_FeedbackStatusLabel = nullptr;

    std::unordered_map<std::string, Label*> m_ValueLabels;
    std::unordered_map<std::string, Slider*> m_Sliders;
    std::unordered_map<std::string, std::string> m_ActiveGestureIds;
    uint64_t m_GestureSeq = 1;
    uint64_t m_OpSeq = 1;
};

} // namespace GameEngine::CreatorSession
