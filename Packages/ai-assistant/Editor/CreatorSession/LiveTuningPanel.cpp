#include "LiveTuningPanel.h"

#include "CreatorSessionService.h"

#include "Editor/Registries/EditorSceneCommands.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/Slider.h"
#include "UI/Controls/TextField.h"

#include <cstdio>
#include <memory>

namespace GameEngine::CreatorSession
{
namespace
{

std::string FormatValue(double value, const std::string& unit)
{
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%.3g", value);
    return unit.empty() ? std::string(buf) : (std::string(buf) + " " + unit);
}

} // namespace

LiveTuningPanel::LiveTuningPanel()
    : DockPanel("Live Tuning")
{
    AddClass("live-tuning-panel");

    auto status = std::make_unique<Label>();
    status->AddClass("live-tuning-status");
    m_StatusLabel = status.get();
    AddChild(std::move(status));

    auto keysContainer = std::make_unique<UIElement>();
    keysContainer->AddClass("live-tuning-keys");
    m_KeysContainer = keysContainer.get();
    AddChild(std::move(keysContainer));

    auto feedbackRow = std::make_unique<UIElement>();
    feedbackRow->AddClass("live-tuning-feedback");

    auto input = std::make_unique<TextInput>();
    input->AddClass("live-tuning-feedback-input");
    m_FeedbackInput = input.get();
    feedbackRow->AddChild(std::move(input));

    auto button = std::make_unique<Button>();
    button->SetText("Pin Feedback");
    button->SetOnClick([this](const UIEvent&) {
        if (m_FeedbackInput)
            SubmitFeedbackNote(m_FeedbackInput->GetValue(), "feel");
    });
    m_FeedbackButton = button.get();
    feedbackRow->AddChild(std::move(button));

    auto fbStatus = std::make_unique<Label>();
    fbStatus->AddClass("live-tuning-feedback-status");
    m_FeedbackStatusLabel = fbStatus.get();
    feedbackRow->AddChild(std::move(fbStatus));

    AddChild(std::move(feedbackRow));

    RefreshKeys();
    RefreshStatus();
}

void LiveTuningPanel::RefreshKeys()
{
    if (!m_KeysContainer)
        return;

    m_KeysContainer->RemoveAllChildren();
    m_ValueLabels.clear();
    m_Sliders.clear();

    const auto keys = CreatorSessionService::Get().Tuning().ListKeys();
    for (const TuningKeyDescriptor& desc : keys)
    {
        auto row = std::make_unique<UIElement>();
        row->AddClass("live-tuning-row");

        auto title = std::make_unique<Label>();
        title->SetText(desc.Label.empty() ? desc.KeyId : desc.Label);
        row->AddChild(std::move(title));

        auto valueLabel = std::make_unique<Label>();
        valueLabel->SetText(FormatValue(desc.DefaultValue, desc.Unit));
        m_ValueLabels[desc.KeyId] = valueLabel.get();
        row->AddChild(std::move(valueLabel));

        auto slider = std::make_unique<Slider>();
        slider->SetMin(static_cast<float>(desc.MinValue));
        slider->SetMax(static_cast<float>(desc.MaxValue));
        slider->SetStep(static_cast<float>(desc.Step));
        slider->SetValueWithoutNotify(static_cast<float>(desc.DefaultValue));

        const std::string keyId = desc.KeyId;
        slider->SetOnValueChanging([this, keyId](float value) {
            ApplyTuningSample(keyId, static_cast<double>(value), /*endGesture=*/false);
        });
        slider->SetOnValueChanged([this, keyId](float value) {
            ApplyTuningSample(keyId, static_cast<double>(value), /*endGesture=*/true);
        });
        m_Sliders[desc.KeyId] = slider.get();
        row->AddChild(std::move(slider));

        m_KeysContainer->AddChild(std::move(row));
    }
}

void LiveTuningPanel::RefreshStatus()
{
    if (!m_StatusLabel)
        return;
    const auto& ptrs = CreatorSessionService::Get().Session().Pointers();
    const std::string cp = ptrs.ActiveCheckpointId.empty() ? "none" : ptrs.ActiveCheckpointId;
    m_StatusLabel->SetText("rev " + std::to_string(ptrs.DocumentRevision)
                           + " | runtime " + std::to_string(ptrs.ActiveRuntimeRevision)
                           + " | cp " + cp);
}

std::string LiveTuningPanel::EnsureActiveGestureId(std::string_view keyId)
{
    const std::string key(keyId);
    auto it = m_ActiveGestureIds.find(key);
    if (it != m_ActiveGestureIds.end() && !it->second.empty())
        return it->second;
    std::string id = "live-tuning-" + key + "-" + std::to_string(m_GestureSeq++);
    m_ActiveGestureIds[key] = id;
    return id;
}

void LiveTuningPanel::ApplyTuningSample(std::string_view keyId, double rawValue, bool endGesture)
{
    auto& service = CreatorSessionService::Get();
    auto& session = service.Session();
    const std::string gestureId = EnsureActiveGestureId(keyId);
    const std::string opId = "lt-" + std::to_string(m_OpSeq++);

    EditCommand cmd;
    std::string err;
    if (!service.Tuning().BuildSliderEditCommand(
            keyId, rawValue, opId, gestureId,
            session.Epoch(), session.Pointers().DocumentRevision,
            cmd, err))
    {
        return;
    }

    const std::string entityId = cmd.TargetEntityId;
    const std::string componentName = cmd.ComponentName;
    const std::string patchJson = cmd.TypedPatch.dump();
    const ApplyPolicy policy = cmd.Policy;

    const auto* keyDesc = service.Tuning().FindKey(keyId);
    const double appliedVal = keyDesc && cmd.TypedPatch.contains(keyDesc->PropertyPath)
                            ? cmd.TypedPatch[keyDesc->PropertyPath].get<double>()
                            : rawValue;

    const ApplyResult result = session.ApplyEdit(std::move(cmd));
    const bool committed = result.Outcome == ApplyOutcome::Applied
                        || result.Outcome == ApplyOutcome::Coalesced
                        || result.Outcome == ApplyOutcome::RebasedAndApplied;
    if (committed && policy == ApplyPolicy::ImmediateLive)
    {
        std::string bridgeErr;
        Editor::EditorSceneCommands::Get().ApplyComponentPatch(entityId, componentName, patchJson, bridgeErr);
    }

    if (auto labelIt = m_ValueLabels.find(std::string(keyId)); labelIt != m_ValueLabels.end() && labelIt->second)
        labelIt->second->SetText(FormatValue(appliedVal, keyDesc ? keyDesc->Unit : std::string{}));
    if (auto sliderIt = m_Sliders.find(std::string(keyId)); sliderIt != m_Sliders.end() && sliderIt->second)
        sliderIt->second->SetValueWithoutNotify(static_cast<float>(appliedVal));

    if (endGesture)
        m_ActiveGestureIds.erase(std::string(keyId));

    RefreshStatus();
}

bool LiveTuningPanel::TriggerSliderDrag(std::string_view keyId, const std::vector<double>& samples)
{
    if (samples.empty() || !CreatorSessionService::Get().Tuning().FindKey(keyId))
        return false;
    for (size_t i = 0; i < samples.size(); ++i)
        ApplyTuningSample(keyId, samples[i], /*endGesture=*/(i + 1 == samples.size()));
    return true;
}

bool LiveTuningPanel::SubmitFeedbackNote(std::string_view note, std::string_view severity)
{
    if (note.empty())
        return false;

    auto& service = CreatorSessionService::Get();
    auto& session = service.Session();
    auto ptrs = session.Pointers();

    std::string checkpointId = ptrs.ActiveCheckpointId;
    std::string artifactDigest = ptrs.ActiveArtifactDigest;
    if (artifactDigest.empty())
        artifactDigest = "live-editor-rev-" + std::to_string(ptrs.DocumentRevision);
    if (checkpointId.empty())
    {
        const CheckpointRecord cp = session.CreateCheckpoint("feedback-auto-cp", artifactDigest, false);
        checkpointId = cp.CheckpointId;
    }

    PlaytestFeedbackEnvelope env;
    env.Note = std::string(note);
    env.Severity = std::string(severity.empty() ? "feel" : severity);
    env.CheckpointId = checkpointId;
    env.ArtifactDigest = artifactDigest;
    env.DocumentRevision = session.Pointers().DocumentRevision;
    env.EntityStateSnapshot = session.Document();
    env.Tags = {"live-tuning"};

    std::string err;
    const bool ok = service.Feedback().SubmitFeedback(std::move(env), err);
    if (m_FeedbackStatusLabel)
        m_FeedbackStatusLabel->SetText(ok ? ("Pinned to " + checkpointId) : err);
    if (ok && m_FeedbackInput)
        m_FeedbackInput->SetValueWithoutNotify("");
    RefreshStatus();
    return ok;
}

} // namespace GameEngine::CreatorSession
