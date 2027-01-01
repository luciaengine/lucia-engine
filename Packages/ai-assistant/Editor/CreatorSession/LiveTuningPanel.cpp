#include "LiveTuningPanel.h"

#include "CreatorProjectPages.h"
#include "CreatorSessionService.h"

#include "DebugServer/DebugServerReply.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/Slider.h"
#include "UI/Controls/TextField.h"

#include <cstdio>

namespace GameEngine::CreatorSession
{
namespace
{
std::string FormatValue(double value, const std::string& unit)
{
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%.4g", value);
    return unit.empty() ? std::string(buf) : (std::string(buf) + " " + unit);
}
} // namespace

LiveTuningPanel::LiveTuningPanel()
    : AssetBoundDockPanel("Live Tuning", "ai-assistant", "Editor/UI/panels/LiveTuningPanel.uxml",
                          "Editor/UI/panels/LiveTuningPanel.css")
{
    RegisterEventHandler(kEventKeyDown, [this](UIEvent& event) {
        if (m_Projects)
            m_Projects->HandleKey(event);
    });
}

LiveTuningPanel::~LiveTuningPanel()
{
    if (m_Projects)
        m_Projects->ReleaseControllers();
    CancelGesture();
}

void LiveTuningPanel::OnMountVisibilityChanged(bool isVisible)
{
    Editor::AssetBoundDockPanel::OnMountVisibilityChanged(isVisible);
    if (!isVisible && m_Projects)
        m_Projects->ReleaseControllers();
}

void LiveTuningPanel::OnLayoutBound()
{
    OnLayoutReconciled();
    // Selection and command results change after layout, even when the size is stable.
    m_Update = CreatorSessionService::Get().PanelUpdate().Subscribe([this] {
        if (m_Projects)
            m_Projects->Update();
        if (GetOwnerManager() && GetLayoutWidth() > 0 && GetLayoutHeight() > 0)
            RefreshStatus();
    });
}

void LiveTuningPanel::OnLayoutReconciled()
{
    m_StatusLabel = dynamic_cast<Label*>(FindById("TuningStatus"_sid));
    m_KeysContainer = FindById("TuningKeys"_sid);
    m_FeedbackInput = dynamic_cast<TextField*>(FindById("TuningFeedback"_sid));
    m_FeedbackStatusLabel = dynamic_cast<Label*>(FindById("FeedbackStatus"_sid));
    if (auto* button = dynamic_cast<Button*>(FindById("PinFeedback"_sid)))
    {
        button->SetOnClick([this](const UIEvent&) {
            if (m_FeedbackInput)
                SubmitFeedbackNote(m_FeedbackInput->GetValue());
        });
    }
    if (auto* open = dynamic_cast<Button*>(FindById("OpenStudio"_sid)))
        open->SetOnClick([](const UIEvent&) { CreatorSessionService::Get().ShowStudio(); });
    if (!m_Projects)
        m_Projects = std::make_unique<CreatorProjectPages>(*this);
    m_Projects->Bind();
    BindWorkflow();
    RefreshKeys();
    RefreshStatus();
}

void LiveTuningPanel::CancelGesture()
{
    if (!m_Gesture.empty())
        CreatorSessionService::Get().Live().Cancel(m_Gesture);
    m_Gesture.clear();
    m_DragKey.clear();
    m_DragBinding.clear();
}

void LiveTuningPanel::RefreshKeys()
{
    CancelGesture();
    m_Rows.clear();
    if (!m_KeysContainer)
        return;

    auto& service = CreatorSessionService::Get();
    m_KeysContainer->RemoveAllChildren();
    m_Generation = service.Tuning().Generation();
    m_Binding = service.Live().Binding();
    const auto controls = service.Live().Playing() ? service.Live().Controls() : service.Tuning().ListKeys();
    for (const auto& descriptor : controls)
    {
        auto row = std::make_unique<UIElement>();
        row->AddClass("live-tuning-row");
        auto heading = std::make_unique<UIElement>();
        heading->AddClass("live-tuning-row-heading");
        auto title = std::make_unique<Label>();
        title->AddClass("live-tuning-title");
        title->SetText(descriptor.Label.empty() ? descriptor.KeyId : descriptor.Label);
        heading->AddChild(std::move(title));

        auto label = std::make_unique<Label>();
        label->SetText(FormatValue(descriptor.DefaultValue, descriptor.Unit));
        auto slider = std::make_unique<Slider>();
        const std::string key = descriptor.KeyId;
        slider->SetId("Tune-" + key);
        label->SetId("Value-" + key);
        m_Rows.push_back({key, descriptor.Unit, label.get(), slider.get()});
        heading->AddChild(std::move(label));

        auto reset = std::make_unique<Button>();
        reset->SetId("Reset-" + key);
        reset->AddClass("secondary");
        reset->AddClass("small");
        reset->SetText("Reset");
        reset->SetOnClick([this, key, initial = descriptor.DefaultValue](const UIEvent&) {
            ApplyTuningSample(key, initial, true, true);
        });
        heading->AddChild(std::move(reset));
        row->AddChild(std::move(heading));

        slider->AddClass("live-tuning-slider");
        slider->SetMin(static_cast<float>(descriptor.MinValue));
        slider->SetMax(static_cast<float>(descriptor.MaxValue));
        slider->SetStep(static_cast<float>(descriptor.Step));
        slider->SetValueWithoutNotify(static_cast<float>(descriptor.DefaultValue));
        slider->SetOnValueChanging([this, key](float value) { ApplyTuningSample(key, value, false); });
        slider->SetOnValueChanged([this, key](float value) { ApplyTuningSample(key, value, true); });
        slider->SetOnCancel([this] { CancelGesture(); });
        row->AddChild(std::move(slider));
        m_KeysContainer->AddChild(std::move(row));
    }
}

void LiveTuningPanel::RefreshStatus()
{
    if (!m_StatusLabel)
        return;
    auto& service = CreatorSessionService::Get();
    RefreshWorkflow();
    const auto& live = service.Live();
    if (m_Generation != service.Tuning().Generation() || m_Binding != live.Binding())
        RefreshKeys();
    if (m_StatusLabel->GetText() != live.Status())
        m_StatusLabel->SetText(live.Status());
    for (const Row& row : m_Rows)
    {
        if (row.Key == m_DragKey && m_DragBinding != live.BindingFor(row.Key))
            CancelGesture();
        const auto value = live.ValueFor(row.Key);
        if (value && row.Key != m_DragKey && row.Control->GetValue() != *value)
        {
            row.Control->SetValueWithoutNotify(*value);
            row.Value->SetText(FormatValue(*value, row.Unit));
        }
    }
}

void LiveTuningPanel::ApplyTuningSample(std::string_view key, double value, bool finish, bool reset)
{
    if (m_DragKey != key)
    {
        CancelGesture();
        m_Gesture = GUID::Generate().ToCompactString();
        m_DragKey = key;
        m_DragBinding = CreatorSessionService::Get().Live().BindingFor(key);
    }
    auto& live = CreatorSessionService::Get().Live();
    if (!live.Sample(key, m_DragBinding, m_Gesture, value, finish, reset))
    {
        CancelGesture();
        return;
    }
    for (const Row& row : m_Rows)
    {
        if (row.Key == key)
        {
            row.Value->SetText(FormatValue(value, row.Unit));
            if (reset)
                row.Control->SetValueWithoutNotify(static_cast<float>(value));
        }
    }
    if (finish)
        CancelGesture();
}

bool LiveTuningPanel::TriggerSliderDrag(std::string_view key, const std::vector<double>& samples)
{
    if (samples.empty())
        return false;
    auto& live = CreatorSessionService::Get().Live();
    const std::string binding = live.BindingFor(key);
    const std::string gesture = GUID::Generate().ToCompactString();
    for (size_t i = 0; i < samples.size(); ++i)
    {
        if (!live.Sample(key, binding, gesture, samples[i], i + 1 == samples.size()))
        {
            live.Cancel(gesture);
            return false;
        }
    }
    return true;
}

bool LiveTuningPanel::SubmitFeedbackNote(std::string_view note, std::string_view severity, bool forTest)
{
    if (note.empty())
        return false;

    auto& service = CreatorSessionService::Get();
    nlohmann::json reply;
    nlohmann::json request{{"note", note}, {"severity", severity.empty() ? "feel" : severity}, {"tags", {"live-tuning"}}};
    if (forTest)
        request["reportId"] = m_DisplayedReport;
    const bool ok = service.HandleCommand("creator_submit_playtest_feedback", request, reply) && !Editor::IsRefusal(reply);
    if (m_FeedbackStatusLabel)
    {
        const auto text = forTest ? "Pinned to the test report." :
            "Pinned to revision " + std::to_string(service.Session().Pointers().DocumentRevision) + ".";
        m_FeedbackStatusLabel->SetText(ok ? text : Editor::RefusalReason(reply));
    }
    if (ok && m_FeedbackInput)
        m_FeedbackInput->SetValueWithoutNotify("");
    RefreshStatus();
    return ok;
}

} // namespace GameEngine::CreatorSession
