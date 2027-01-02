#include "Audio2FacePanel.h"

#include "Audio2FaceBridge.h"
#include "Audio2FaceDemoSpawner.h"
#include "Audio2FaceWavLoader.h"

#include "Assets/AssetManager.h"
#include "Components/HierarchyQueries.h"
#include "Core/Engine.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "Editor/Registries/EditorSceneCommands.h"
#include "Inspectors/InspectorDragHelpers.h"
#include "Inspectors/InspectorUIHelpers.h"
#include "Types/FormatNumber.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/Dropdown.h"
#include "UI/Controls/Foldout.h"
#include "UI/Controls/IntField.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/ScrollView.h"
#include "UI/Controls/Slider.h"
#include "UI/Controls/TextField.h"
#include "UndoRedo/History/EditChangeKind.h"
#include "UndoRedo/IEditorCommand.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <functional>
#include <memory>
#include <type_traits>
#include <vector>

namespace GameEngine::Audio2Face
{
namespace
{

using Comp = Components::Audio2Face;

static_assert(std::is_trivially_copyable_v<Audio2FacePanelState>,
              "Audio2FacePanelState must be trivially copyable for snapshot undo/redo.");

void MountScrollContent(ScrollView* scroll, UIElement* content)
{
    if (!scroll)
        return;
    scroll->AddClass("inspector-scrollview");
    if (content && content->GetParent() == scroll)
    {
        if (auto owned = scroll->TakeChild(content))
            scroll->AddContent(std::move(owned));
    }
}

void DestroySubtree(ECS::World* world, ECS::EntityHandle root)
{
    if (!world || !root.IsValid() || !world->IsValid(root))
        return;
    Components::DestroySubtree(*world, root);
    Editor::EditorSceneCommands::Get().NotifyWorldStructureChanged(world);
}

struct PanelEmotionPreset
{
    const char* Id;
    const char* Label;
    std::array<float, kEmotionChannelCount> Weights;
};

constexpr std::array<PanelEmotionPreset, 11> kPanelEmotionPresets = {{
    {"neutral",       "Neutral",       {0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f}},
    {"joy",           "Joyful",        {0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.85f, 0.0f, 0.0f, 0.0f}},
    {"amazement",     "Amazed",        {0.85f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f}},
    {"anger",         "Angry",         {0.0f, 0.85f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f}},
    {"cheekiness",    "Cheeky",        {0.0f, 0.0f, 0.85f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f}},
    {"disgust",       "Disgusted",     {0.0f, 0.0f, 0.0f, 0.85f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f}},
    {"fear",          "Fearful",       {0.0f, 0.0f, 0.0f, 0.0f, 0.85f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f}},
    {"grief",         "Grief",         {0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.85f, 0.0f, 0.0f, 0.0f, 0.0f}},
    {"outOfBreath",   "Out of Breath", {0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.85f, 0.0f, 0.0f}},
    {"pain",          "Pain",          {0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.85f, 0.0f}},
    {"sadness",       "Sad",           {0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.85f}},
}};

std::vector<Dropdown::Option> BuildPanelEmotionPresetOptions()
{
    std::vector<Dropdown::Option> options;
    options.reserve(kPanelEmotionPresets.size() + 1u);
    for (const PanelEmotionPreset& p : kPanelEmotionPresets)
    {
        Dropdown::Option opt{};
        opt.value = p.Id;
        opt.label = p.Label;
        options.push_back(std::move(opt));
    }
    Dropdown::Option custom{};
    custom.value = "custom";
    custom.label = "Custom";
    options.push_back(std::move(custom));
    return options;
}

int DetectPanelEmotionPresetIndex(const Audio2FacePanelState& state)
{
    const std::array<float, kEmotionChannelCount> cur = BuildEmotionWeightsFromComponent(state).ToArray();
    for (size_t i = 0u; i < kPanelEmotionPresets.size(); ++i)
    {
        bool match = true;
        for (size_t ch = 0u; ch < kEmotionChannelCount; ++ch)
        {
            if (std::fabs(cur[ch] - kPanelEmotionPresets[i].Weights[ch]) > 0.02f)
            {
                match = false;
                break;
            }
        }
        if (match)
            return static_cast<int>(i);
    }
    return static_cast<int>(kPanelEmotionPresets.size());
}

void ApplyPanelEmotionPreset(Audio2FacePanelState& state, size_t presetIdx)
{
    if (presetIdx >= kPanelEmotionPresets.size())
        return;
    const auto& w = kPanelEmotionPresets[presetIdx].Weights;
    state.EmotionAmazement = w[0];
    state.EmotionAnger = w[1];
    state.EmotionCheekiness = w[2];
    state.EmotionDisgust = w[3];
    state.EmotionFear = w[4];
    state.EmotionGrief = w[5];
    state.EmotionJoy = w[6];
    state.EmotionOutOfBreath = w[7];
    state.EmotionPain = w[8];
    state.EmotionSadness = w[9];
}

void CopyAuthoredFieldsPreserveReadouts(const Audio2FacePanelState& src, Comp& dst)
{
    const float outJaw = dst.OutJawOpen;
    const float outFunnel = dst.OutMouthFunnel;
    const float outPucker = dst.OutMouthPucker;
    const float outSmile = dst.OutSmileAvg;
    const float outFrown = dst.OutFrownAvg;
    const float outClose = dst.OutMouthClose;
    const float outBlink = dst.OutBlinkAvg;
    const float outWide = dst.OutEyeWideAvg;
    const float outSquint = dst.OutEyeSquintAvg;
    const float outLYaw = dst.OutLeftEyeYaw;
    const float outLPitch = dst.OutLeftEyePitch;
    const float outRYaw = dst.OutRightEyeYaw;
    const float outRPitch = dst.OutRightEyePitch;
    const float outBrowIn = dst.OutBrowInnerUp;
    const float outBrowOut = dst.OutBrowOuterUpAvg;
    const float outBrowDn = dst.OutBrowDownAvg;
    const float outPuff = dst.OutCheekPuff;
    const float outCSquint = dst.OutCheekSquintAvg;
    const float outSneer = dst.OutNoseSneerAvg;
    const float outTongue = dst.OutTongueOut;
    const float outRms = dst.OutEnergyRms;
    const float outTeethY = dst.OutLowerTeethOffsetY;
    const float outTeethZ = dst.OutLowerTeethOffsetZ;
    const float wavDur = dst.WavDurationSeconds;
    const uint32 wavSamples = dst.WavLoadedSamples;

    dst = src;
    dst.OutJawOpen = outJaw;
    dst.OutMouthFunnel = outFunnel;
    dst.OutMouthPucker = outPucker;
    dst.OutSmileAvg = outSmile;
    dst.OutFrownAvg = outFrown;
    dst.OutMouthClose = outClose;
    dst.OutBlinkAvg = outBlink;
    dst.OutEyeWideAvg = outWide;
    dst.OutEyeSquintAvg = outSquint;
    dst.OutLeftEyeYaw = outLYaw;
    dst.OutLeftEyePitch = outLPitch;
    dst.OutRightEyeYaw = outRYaw;
    dst.OutRightEyePitch = outRPitch;
    dst.OutBrowInnerUp = outBrowIn;
    dst.OutBrowOuterUpAvg = outBrowOut;
    dst.OutBrowDownAvg = outBrowDn;
    dst.OutCheekPuff = outPuff;
    dst.OutCheekSquintAvg = outCSquint;
    dst.OutNoseSneerAvg = outSneer;
    dst.OutTongueOut = outTongue;
    dst.OutEnergyRms = outRms;
    dst.OutLowerTeethOffsetY = outTeethY;
    dst.OutLowerTeethOffsetZ = outTeethZ;
    dst.WavDurationSeconds = wavDur;
    dst.WavLoadedSamples = wavSamples;
}

} // namespace

struct Audio2FacePanel::StateSnapshotTarget
{
    std::weak_ptr<Audio2FacePanelState> Target;
    std::weak_ptr<bool> Alive;
    Audio2FacePanel* Panel = nullptr;

    static bool Capture(const StateSnapshotTarget& st,
                        Editor::UndoRedoService::SnapshotTarget::Snapshot& outBytes)
    {
        const auto ptr = st.Target.lock();
        if (!ptr)
            return false;
        outBytes.resize(sizeof(Audio2FacePanelState));
        std::memcpy(outBytes.data(), ptr.get(), sizeof(Audio2FacePanelState));
        return true;
    }

    static bool Apply(const StateSnapshotTarget& st,
                      const Editor::UndoRedoService::SnapshotTarget::Snapshot& bytes)
    {
        const auto ptr = st.Target.lock();
        if (!ptr || bytes.size() != sizeof(Audio2FacePanelState))
            return false;
        std::memcpy(ptr.get(), bytes.data(), sizeof(Audio2FacePanelState));
        return true;
    }

    static void Notify(const StateSnapshotTarget& st, Editor::EditChangeKind kind)
    {
        if (kind != Editor::EditChangeKind::UndoRedo || !st.Alive.lock() || !st.Panel)
            return;
        st.Panel->PostSafeAction([alive = st.Alive, panel = st.Panel] {
            if (alive.lock())
            {
                panel->SyncToTargetEntity();
                panel->RebuildControls();
                panel->EvaluatePreviewFrame();
            }
        });
    }
};

struct Audio2FacePanel::SpawnFaceCommand final : public Editor::IEditorCommand
{
    std::weak_ptr<bool> Alive;
    Audio2FacePanel* Panel = nullptr;
    ECS::EntityHandle SpawnedRoot{};

    const char* GetName() const override { return "Spawn Talking Face Demo"; }
    std::string GetDescription() const override { return "Spawn Talking Face Demo"; }

    void Do() override
    {
        ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
        if (!world)
            return;
        const Audio2FaceSpawnReport report = SpawnTalkingFaceDemo(*world, Mathematics::Vector3(0.0f, 0.0f, 0.0f));
        SpawnedRoot = report.RootEntity;
        if (Alive.lock() && Panel)
        {
            Panel->m_SpawnedRoot = SpawnedRoot;
            Panel->SyncToTargetEntity();
            Panel->SetStatus(report.Summary);
        }
    }

    void Undo() override
    {
        ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
        DestroySubtree(world, SpawnedRoot);
        SpawnedRoot = {};
        if (Alive.lock() && Panel)
        {
            Panel->m_SpawnedRoot = {};
            Panel->SetStatus("Removed talking face demo.");
        }
    }
};

Audio2FacePanel::Audio2FacePanel()
    : AssetBoundDockPanel("Audio2Face", kAssetSourceAlias, kLayoutAssetPath, kStyleAssetPath),
      m_State(std::make_shared<Audio2FacePanelState>()),
      m_Alive(std::make_shared<bool>(true))
{
    m_State->PlaybackTime = 0.25f;
}

Audio2FacePanel::~Audio2FacePanel()
{
    if (m_Alive)
        *m_Alive = false;
}

void Audio2FacePanel::OnLayoutBound()
{
    MountScrollContent(FindById<ScrollView>("A2fScroll"_sid).Get(),
                       FindById<UIElement>("A2fControlsHost"_sid).Get());

    if (auto* sampleBtn = FindById<Button>("A2fSampleButton"_sid).Get())
    {
        sampleBtn->SetOnClick([this](UIEvent&) {
            Audio2FacePanelState next = *m_State;
            next.PlaybackTime += 0.35f;
            if (next.Looping && next.PlaybackTime >= 4.0f)
                next.PlaybackTime = std::fmod(next.PlaybackTime, 4.0f);
            *m_State = next;
            SyncToTargetEntity();
            EvaluatePreviewFrame();
            SetStatus("Evaluated preview frame at t=" + FormatFixedPlaces(m_State->PlaybackTime, 2) + " s.");
        });
    }

    if (auto* exportJsonBtn = FindById<Button>("A2fExportJsonButton"_sid).Get())
    {
        exportJsonBtn->SetOnClick([this](UIEvent&) { ExportCurveToProject(false); });
    }

    if (auto* exportCsvBtn = FindById<Button>("A2fExportCsvButton"_sid).Get())
    {
        exportCsvBtn->SetOnClick([this](UIEvent&) { ExportCurveToProject(true); });
    }

    if (auto* resetBtn = FindById<Button>("A2fResetButton"_sid).Get())
    {
        resetBtn->SetOnClick([this](UIEvent&) {
            Audio2FacePanelState defaults{};
            defaults.PlaybackTime = 0.25f;
            ApplyStateEdit("Reset Audio2Face Defaults", defaults, true);
            RebuildControls();
            EvaluatePreviewFrame();
            SetStatus("Restored default Audio2Face parameters.");
        });
    }

    if (auto* spawnBtn = FindById<Button>("A2fSpawnDemoButton"_sid).Get())
    {
        spawnBtn->SetOnClick([this](UIEvent&) {
            auto cmd = std::make_unique<SpawnFaceCommand>();
            cmd->Alive = m_Alive;
            cmd->Panel = this;
            if (m_Undo)
                m_Undo->Execute(std::move(cmd));
            else
                cmd->Do();
        });
    }

    RebuildControls();
    EvaluatePreviewFrame();
}

void Audio2FacePanel::OnLayoutReconciled()
{
    OnLayoutBound();
}

ECS::EntityHandle Audio2FacePanel::ResolveTargetEntity(ECS::World* world) const
{
    if (!world)
        return {};
    if (m_SpawnedRoot.IsValid() && world->IsValid(m_SpawnedRoot) && world->HasComponent<Comp>(m_SpawnedRoot))
        return m_SpawnedRoot;
    ECS::EntityHandle found{};
    world->Query<ECS::Read<Comp>>().Each([&](ECS::EntityHandle e, const Comp&) {
        if (!found.IsValid())
            found = e;
    });
    return found;
}

void Audio2FacePanel::SyncToTargetEntity()
{
    ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
    const ECS::EntityHandle entity = ResolveTargetEntity(world);
    if (!world || !entity.IsValid())
        return;
    const Comp* existing = world->GetComponent<Comp>(entity);
    if (!existing)
        return;

    Comp next = *existing;
    CopyAuthoredFieldsPreserveReadouts(*m_State, next);
    world->AddComponentImmediate(entity, next);
}

void Audio2FacePanel::ApplyStateEdit(const char* label, const Audio2FacePanelState& next, bool commit)
{
    if (!m_ActiveEdit && std::memcmp(m_State.get(), &next, sizeof(Audio2FacePanelState)) == 0)
        return;

    auto write = [this, next]() {
        *m_State = next;
        SyncToTargetEntity();
    };

    if (!m_Undo)
    {
        write();
        return;
    }

    StateSnapshotTarget target{m_State, m_Alive, this};
    if (!m_ActiveEdit)
    {
        m_ActiveEdit = m_Undo->BeginInteractiveEdit(
            label,
            Editor::UndoRedoService::SnapshotTarget(
                target, &StateSnapshotTarget::Capture,
                &StateSnapshotTarget::Apply, &StateSnapshotTarget::Notify));
    }
    if (!m_ActiveEdit)
    {
        write();
        return;
    }
    if (commit)
    {
        write();
        m_ActiveEdit.Commit();
        m_ActiveEdit = Editor::UndoRedoService::InteractiveEdit{};
    }
    else
    {
        m_ActiveEdit.Preview(write);
    }
}

void Audio2FacePanel::RebuildControls()
{
    auto* host = FindById<UIElement>("A2fControlsHost"_sid).Get();
    if (!host)
        return;
    InspectorDrag::FinalizeAndClearLabelDragState();
    m_OutMouthJaw = nullptr;
    m_OutEyesBlink = nullptr;
    m_OutBrows = nullptr;
    m_OutCheeksTongue = nullptr;
    m_OutEnergy = nullptr;
    m_OutExportStatus = nullptr;
    host->RemoveAllChildren();

    const Audio2FacePanelState defaults{};

    auto makeFoldout = [&](const char* key, const char* title, bool defaultExpanded) -> UIElement* {
        const std::string k(key);
        bool expanded = defaultExpanded;
        if (bool* found = m_SectionExpanded.Find(k))
            expanded = *found;
        else
            m_SectionExpanded.InsertOrAssign(k, defaultExpanded);

        auto fold = std::make_unique<Foldout>();
        fold->SetTitle(title);
        fold->AddClass("rp-foldout");
        fold->AddClass("inspector-component-section");
        if (k == "input_bridge") fold->SetIconClass("a2f-sec-icon-input");
        else if (k == "emotions") fold->SetIconClass("a2f-sec-icon-emotions");
        else if (k == "skin") fold->SetIconClass("a2f-sec-icon-skin");
        else if (k == "eyes_tongue_teeth") fold->SetIconClass("a2f-sec-icon-eyes");
        else if (k == "solver") fold->SetIconClass("a2f-sec-icon-solver");
        else if (k == "readout_export") fold->SetIconClass("a2f-sec-icon-readout");
        if (UIElement* titleEl = InspectorDrag::FindChildByClass(fold->GetHeader(), "foldout-title"))
            titleEl->AddClass("inspector-component-section-title");
        fold->SetExpanded(expanded);
        fold->SetOnExpandedChanged([this, k](Foldout&, bool nowExpanded) {
            m_SectionExpanded.InsertOrAssign(k, nowExpanded);
        });
        UIElement* body = fold->GetContentContainer();
        host->AddChild(std::move(fold));
        return body;
    };

    auto addSlider = [&](UIElement* parent, const char* label, float initial, float minV, float maxV, float defV,
                         const char* unit, const char* tip,
                         std::function<void(Audio2FacePanelState&, float)> setter) {
        const auto row = InspectorDrag::AddFloatSliderRow(
            parent, label, initial, minV, maxV,
            [this, label, setter](float v) {
                Audio2FacePanelState next = *m_State;
                setter(next, v);
                ApplyStateEdit(label, next, false);
                EvaluatePreviewFrame();
            },
            [this, label, setter](float v) {
                Audio2FacePanelState next = *m_State;
                setter(next, v);
                ApplyStateEdit(label, next, true);
                EvaluatePreviewFrame();
            },
            tip, unit);
        InspectorDrag::SetupLabelDragSlider(row.Label, row.Slider, nullptr, nullptr, defV);
    };

    auto addIntSlider = [&](UIElement* parent, const char* label, int32 initial, int32 minV, int32 maxV, int32 defV,
                            const char* tip,
                            std::function<void(Audio2FacePanelState&, int32)> setter) {
        const auto row = InspectorDrag::AddSliderWithIntValueRow(
            parent, label, static_cast<int>(initial), static_cast<int>(minV), static_cast<int>(maxV),
            tip, /*showValueBubble=*/true);
        Slider* slider = row.Slider;
        IntField* field = row.ValueField;
        field->SetRange(static_cast<int>(minV), static_cast<int>(maxV));

        auto applyInt = [this, label, minV, maxV, setter](int iv, bool commit) {
            const int32 clamped = static_cast<int32>(std::clamp(iv, static_cast<int>(minV), static_cast<int>(maxV)));
            Audio2FacePanelState next = *m_State;
            setter(next, clamped);
            ApplyStateEdit(label, next, commit);
            EvaluatePreviewFrame();
        };
        slider->SetOnValueChanging([field, applyInt](const float& v) {
            const int iv = static_cast<int>(std::lround(v));
            field->SetValueWithoutNotify(iv);
            applyInt(iv, false);
        });
        slider->SetOnValueChanged([field, applyInt](const float& v) {
            const int iv = static_cast<int>(std::lround(v));
            field->SetValueWithoutNotify(iv);
            applyInt(iv, true);
        });
        field->SetOnValueChanged([slider, field, minV, maxV, applyInt](const int& typed) {
            const int iv = std::clamp(typed, static_cast<int>(minV), static_cast<int>(maxV));
            slider->SetValueWithoutNotify(static_cast<float>(iv));
            field->SetValueWithoutNotify(iv);
            applyInt(iv, true);
        });
        InspectorDrag::SetupLabelDragSlider(row.Label, row.Slider, nullptr, nullptr, static_cast<float>(defV));
    };

    // 1. Audio Input & Bridge
    if (UIElement* body = makeFoldout("input_bridge", "Audio Input & Bridge", true))
    {
        InspectorDrag::AddToggleRow(
            body, "Enabled", m_State->Enabled,
            [this](bool v) {
                Audio2FacePanelState next = *m_State;
                next.Enabled = v;
                ApplyStateEdit("Toggle Audio2Face", next, true);
            },
            "Enable or disable live Audio2Face solving on the active entity.");
        InspectorDrag::AddToggleRow(
            body, "Playing", m_State->Playing,
            [this](bool v) {
                Audio2FacePanelState next = *m_State;
                next.Playing = v;
                ApplyStateEdit("Toggle Playing", next, true);
            },
            "Advance playback time automatically each frame.");
        InspectorDrag::AddToggleRow(
            body, "Looping", m_State->Looping,
            [this](bool v) {
                Audio2FacePanelState next = *m_State;
                next.Looping = v;
                ApplyStateEdit("Toggle Looping", next, true);
            },
            "Loop WAV or synthetic speech playback continuously.");
        InspectorDrag::AddToggleRow(
            body, "Test Speech", m_State->UseSyntheticSpeech,
            [this](bool v) {
                Audio2FacePanelState next = *m_State;
                next.UseSyntheticSpeech = v;
                ApplyStateEdit("Toggle Test Speech", next, true);
                EvaluatePreviewFrame();
            },
            "Use the built-in synthetic speech cadence generator for live preview without a WAV file.");
        InspectorDrag::AddToggleRow(
            body, "Drive Face Rig", m_State->DriveChildFaceRig,
            [this](bool v) {
                Audio2FacePanelState next = *m_State;
                next.DriveChildFaceRig = v;
                ApplyStateEdit("Toggle Child Face Rig", next, true);
            },
            "Animate procedural child jaw/eye/brow entities in addition to MorphTargetWeights.");

        if (TextField* wav = InspectorUI::AddTextRow(
                body, "WAV File Path", std::string(m_State->GetWavPathView()),
                "Path to a PCM/float WAV file (resampled to 16 kHz mono)."))
        {
            wav->SetPlaceholder("Path to PCM/float WAV file (16 kHz mono)");
            wav->SetOnValueChanged([this](const std::string& val) {
                Audio2FacePanelState next = *m_State;
                next.SetWavPath(val);
                ApplyStateEdit("Change WAV Path", next, true);
                EvaluatePreviewFrame();
            });
        }

        const float maxTime = std::max(4.0f, m_State->WavDurationSeconds > 0.1f ? m_State->WavDurationSeconds : 4.0f);
        addSlider(body, "Playback Time", m_State->PlaybackTime, 0.0f, maxTime, 0.25f, "s",
                  "Scrub playback position along the active audio clip.",
                  [](Audio2FacePanelState& s, float v) { s.PlaybackTime = v; });

        if (TextField* ep = InspectorUI::AddTextRow(
                body, "External Endpoint", std::string(m_State->GetEndpointView()),
                "Optional external NVIDIA Audio2Face-3D microservice URL. Leave empty for local solving."))
        {
            ep->SetPlaceholder("Optional external URL (empty = local solver)");
            ep->SetOnValueChanged([this](const std::string& val) {
                Audio2FacePanelState next = *m_State;
                next.SetEndpoint(val);
                ApplyStateEdit("Change Audio2Face Endpoint", next, true);
            });
        }
    }

    // 2. Audio2Emotion (10-Axis & Post-Process)
    if (UIElement* body = makeFoldout("emotions", "Audio2Emotion (10-Axis & Post-Process)", true))
    {
        const auto presetOptions = BuildPanelEmotionPresetOptions();
        if (Dropdown* dd = InspectorUI::AddDropdownRow(
                body, "Emotion Preset", presetOptions, DetectPanelEmotionPresetIndex(*m_State),
                "Quickly populate the 10 upstream Audio2Emotion weights."))
        {
            dd->SetOnValueChanged([this](const std::string& val) {
                for (size_t i = 0u; i < kPanelEmotionPresets.size(); ++i)
                {
                    if (val == kPanelEmotionPresets[i].Id)
                    {
                        Audio2FacePanelState next = *m_State;
                        ApplyPanelEmotionPreset(next, i);
                        ApplyStateEdit("Apply Emotion Preset", next, true);
                        RebuildControls();
                        EvaluatePreviewFrame();
                        SetStatus(std::string("Applied emotion preset: ") + kPanelEmotionPresets[i].Label + ".");
                        break;
                    }
                }
            });
        }

        addSlider(body, "Emotion Strength", m_State->EmotionStrength, 0.0f, 1.0f, defaults.EmotionStrength, "",
                  "Overall strength multiplier applied to post-processed emotions.",
                  [](Audio2FacePanelState& s, float v) { s.EmotionStrength = v; });
        addSlider(body, "Emotion Contrast", m_State->EmotionContrast, 0.1f, 3.0f, defaults.EmotionContrast, "",
                  "Power-curve contrast separating dominant emotions from minor ones.",
                  [](Audio2FacePanelState& s, float v) { s.EmotionContrast = v; });
        addIntSlider(body, "Max Emotions", m_State->MaxEmotions, 1, 10, defaults.MaxEmotions,
                     "Maximum number of top emotions kept simultaneously after pruning.",
                     [](Audio2FacePanelState& s, int32 v) { s.MaxEmotions = v; });
        addSlider(body, "Live Blend Coef", m_State->LiveBlendCoef, 0.0f, 1.0f, defaults.LiveBlendCoef, "",
                  "Temporal blend inertia against the previous live emotion frame.",
                  [](Audio2FacePanelState& s, float v) { s.LiveBlendCoef = v; });
        addSlider(body, "Transition Time", m_State->LiveTransitionTime, 0.001f, 3.0f, defaults.LiveTransitionTime, "s",
                  "Transition smoothing duration between live emotion states.",
                  [](Audio2FacePanelState& s, float v) { s.LiveTransitionTime = v; });
        InspectorDrag::AddToggleRow(
            body, "Preferred Emotion", m_State->EnablePreferredEmotion,
            [this](bool v) {
                Audio2FacePanelState next = *m_State;
                next.EnablePreferredEmotion = v;
                ApplyStateEdit("Toggle Preferred Emotion", next, true);
                EvaluatePreviewFrame();
            },
            "Blend acoustic-inferred emotions toward the user's preferred 10-axis weights.");
        addSlider(body, "Preferred Strength", m_State->PreferredEmotionStrength, 0.0f, 1.0f,
                  defaults.PreferredEmotionStrength, "",
                  "Blend factor toward preferred emotion when Preferred Emotion is enabled.",
                  [](Audio2FacePanelState& s, float v) { s.PreferredEmotionStrength = v; });

        addSlider(body, "Amazement", m_State->EmotionAmazement, 0.0f, 1.0f, defaults.EmotionAmazement, "",
                  "Amazement emotion weight.", [](Audio2FacePanelState& s, float v) { s.EmotionAmazement = v; });
        addSlider(body, "Anger", m_State->EmotionAnger, 0.0f, 1.0f, defaults.EmotionAnger, "",
                  "Anger emotion weight.", [](Audio2FacePanelState& s, float v) { s.EmotionAnger = v; });
        addSlider(body, "Cheekiness", m_State->EmotionCheekiness, 0.0f, 1.0f, defaults.EmotionCheekiness, "",
                  "Cheekiness emotion weight.", [](Audio2FacePanelState& s, float v) { s.EmotionCheekiness = v; });
        addSlider(body, "Disgust", m_State->EmotionDisgust, 0.0f, 1.0f, defaults.EmotionDisgust, "",
                  "Disgust emotion weight.", [](Audio2FacePanelState& s, float v) { s.EmotionDisgust = v; });
        addSlider(body, "Fear", m_State->EmotionFear, 0.0f, 1.0f, defaults.EmotionFear, "",
                  "Fear emotion weight.", [](Audio2FacePanelState& s, float v) { s.EmotionFear = v; });
        addSlider(body, "Grief", m_State->EmotionGrief, 0.0f, 1.0f, defaults.EmotionGrief, "",
                  "Grief emotion weight.", [](Audio2FacePanelState& s, float v) { s.EmotionGrief = v; });
        addSlider(body, "Joy", m_State->EmotionJoy, 0.0f, 1.0f, defaults.EmotionJoy, "",
                  "Joy emotion weight.", [](Audio2FacePanelState& s, float v) { s.EmotionJoy = v; });
        addSlider(body, "Out of Breath", m_State->EmotionOutOfBreath, 0.0f, 1.0f, defaults.EmotionOutOfBreath, "",
                  "Out-of-breath emotion weight.", [](Audio2FacePanelState& s, float v) { s.EmotionOutOfBreath = v; });
        addSlider(body, "Pain", m_State->EmotionPain, 0.0f, 1.0f, defaults.EmotionPain, "",
                  "Pain emotion weight.", [](Audio2FacePanelState& s, float v) { s.EmotionPain = v; });
        addSlider(body, "Sadness", m_State->EmotionSadness, 0.0f, 1.0f, defaults.EmotionSadness, "",
                  "Sadness emotion weight.", [](Audio2FacePanelState& s, float v) { s.EmotionSadness = v; });
    }

    // 3. Skin & Face Post-Processing
    if (UIElement* body = makeFoldout("skin", "Skin & Face Post-Processing", true))
    {
        addSlider(body, "Skin Strength", m_State->SkinStrength, 0.0f, 2.0f, defaults.SkinStrength, "",
                  "Global skin blendshape animation multiplier.",
                  [](Audio2FacePanelState& s, float v) { s.SkinStrength = v; });
        addSlider(body, "Upper Face Strength", m_State->UpperFaceStrength, 0.0f, 2.0f, defaults.UpperFaceStrength, "",
                  "Strength multiplier for brow and eye region channels.",
                  [](Audio2FacePanelState& s, float v) { s.UpperFaceStrength = v; });
        addSlider(body, "Lower Face Strength", m_State->LowerFaceStrength, 0.0f, 2.0f, defaults.LowerFaceStrength, "",
                  "Strength multiplier for jaw, lip, and mouth channels.",
                  [](Audio2FacePanelState& s, float v) { s.LowerFaceStrength = v; });
        addSlider(body, "Upper Face Smoothing", m_State->UpperFaceSmoothing, 0.001f, 0.1f,
                  defaults.UpperFaceSmoothing, "s",
                  "Temporal smoothing time constant for upper face channels.",
                  [](Audio2FacePanelState& s, float v) { s.UpperFaceSmoothing = v; });
        addSlider(body, "Lower Face Smoothing", m_State->LowerFaceSmoothing, 0.001f, 0.1f,
                  defaults.LowerFaceSmoothing, "s",
                  "Temporal smoothing time constant for lower face channels.",
                  [](Audio2FacePanelState& s, float v) { s.LowerFaceSmoothing = v; });
        addSlider(body, "Face Mask Level", m_State->FaceMaskLevel, 0.0f, 1.0f, defaults.FaceMaskLevel, "",
                  "Vertical split height separating upper and lower face masks.",
                  [](Audio2FacePanelState& s, float v) { s.FaceMaskLevel = v; });
        addSlider(body, "Face Mask Softness", m_State->FaceMaskSoftness, 0.001f, 0.5f, defaults.FaceMaskSoftness, "",
                  "Transition width across the upper/lower face mask boundary.",
                  [](Audio2FacePanelState& s, float v) { s.FaceMaskSoftness = v; });
        addSlider(body, "Blink Strength", m_State->BlinkStrength, 0.0f, 2.0f, defaults.BlinkStrength, "",
                  "Multiplier applied to periodic and expressive eye blinks.",
                  [](Audio2FacePanelState& s, float v) { s.BlinkStrength = v; });
        addSlider(body, "Blink Offset", m_State->BlinkOffset, 0.0f, 1.0f, defaults.BlinkOffset, "",
                  "Additive rest closure offset for upper/lower eyelids.",
                  [](Audio2FacePanelState& s, float v) { s.BlinkOffset = v; });
        addSlider(body, "Eyelid Open Offset", m_State->EyelidOpenOffset, -1.0f, 1.0f, defaults.EyelidOpenOffset, "",
                  "Positive widens eyelids; negative closes eyelids toward squint/blink.",
                  [](Audio2FacePanelState& s, float v) { s.EyelidOpenOffset = v; });
        addSlider(body, "Lip Open Offset", m_State->LipOpenOffset, -0.2f, 0.2f, defaults.LipOpenOffset, "",
                  "Positive parts lips at rest; negative seals lips closed.",
                  [](Audio2FacePanelState& s, float v) { s.LipOpenOffset = v; });
    }

    // 4. Eyes, Tongue & Teeth
    if (UIElement* body = makeFoldout("eyes_tongue_teeth", "Eyes, Tongue & Teeth", true))
    {
        addSlider(body, "Eyeballs Strength", m_State->EyeballsStrength, 0.0f, 2.0f, defaults.EyeballsStrength, "",
                  "Overall eyeball rotation scale.",
                  [](Audio2FacePanelState& s, float v) { s.EyeballsStrength = v; });
        addSlider(body, "Saccade Strength", m_State->SaccadeStrength, 0.0f, 2.0f, defaults.SaccadeStrength, "",
                  "Amplitude of involuntary micro-saccade eye darts.",
                  [](Audio2FacePanelState& s, float v) { s.SaccadeStrength = v; });
        addSlider(body, "Left Eye Offset X", m_State->LeftEyeRotOffsetX, -10.0f, 10.0f,
                  defaults.LeftEyeRotOffsetX, "deg", "Left eyeball horizontal yaw offset.",
                  [](Audio2FacePanelState& s, float v) { s.LeftEyeRotOffsetX = v; });
        addSlider(body, "Left Eye Offset Y", m_State->LeftEyeRotOffsetY, -10.0f, 10.0f,
                  defaults.LeftEyeRotOffsetY, "deg", "Left eyeball vertical pitch offset.",
                  [](Audio2FacePanelState& s, float v) { s.LeftEyeRotOffsetY = v; });
        addSlider(body, "Right Eye Offset X", m_State->RightEyeRotOffsetX, -10.0f, 10.0f,
                  defaults.RightEyeRotOffsetX, "deg", "Right eyeball horizontal yaw offset.",
                  [](Audio2FacePanelState& s, float v) { s.RightEyeRotOffsetX = v; });
        addSlider(body, "Right Eye Offset Y", m_State->RightEyeRotOffsetY, -10.0f, 10.0f,
                  defaults.RightEyeRotOffsetY, "deg", "Right eyeball vertical pitch offset.",
                  [](Audio2FacePanelState& s, float v) { s.RightEyeRotOffsetY = v; });
        addIntSlider(body, "Saccade Seed", m_State->SaccadeSeed, 0, 4999, defaults.SaccadeSeed,
                     "Deterministic seed selecting the eye saccade sequence.",
                     [](Audio2FacePanelState& s, int32 v) { s.SaccadeSeed = v; });
        addSlider(body, "Blink Rate", m_State->BlinkRatePerMin, 0.0f, 40.0f, defaults.BlinkRatePerMin, "/min",
                  "Periodic natural blink rate.",
                  [](Audio2FacePanelState& s, float v) { s.BlinkRatePerMin = v; });
        InspectorDrag::AddToggleRow(
            body, "Micro-Saccades", m_State->EnableMicroSaccades,
            [this](bool v) {
                Audio2FacePanelState next = *m_State;
                next.EnableMicroSaccades = v;
                ApplyStateEdit("Toggle Micro-Saccades", next, true);
                EvaluatePreviewFrame();
            },
            "Enable subtle involuntary eye fixation and saccade motion.");

        addSlider(body, "Tongue Strength", m_State->TongueStrength, 0.0f, 3.0f, defaults.TongueStrength, "",
                  "Multiplier for tongue articulation.",
                  [](Audio2FacePanelState& s, float v) { s.TongueStrength = v; });
        addSlider(body, "Tongue Height Offset", m_State->TongueHeightOffset, -3.0f, 3.0f,
                  defaults.TongueHeightOffset, "", "Vertical tongue offset.",
                  [](Audio2FacePanelState& s, float v) { s.TongueHeightOffset = v; });
        addSlider(body, "Tongue Depth Offset", m_State->TongueDepthOffset, -3.0f, 3.0f,
                  defaults.TongueDepthOffset, "", "Forward/back tongue depth offset.",
                  [](Audio2FacePanelState& s, float v) { s.TongueDepthOffset = v; });

        addSlider(body, "Lower Teeth Strength", m_State->LowerTeethStrength, 0.0f, 2.0f,
                  defaults.LowerTeethStrength, "", "Lower teeth jaw motion strength multiplier.",
                  [](Audio2FacePanelState& s, float v) { s.LowerTeethStrength = v; });
        addSlider(body, "Lower Teeth Height", m_State->LowerTeethHeightOffset, -3.0f, 3.0f,
                  defaults.LowerTeethHeightOffset, "", "Vertical offset for lower teeth rig.",
                  [](Audio2FacePanelState& s, float v) { s.LowerTeethHeightOffset = v; });
        addSlider(body, "Lower Teeth Depth", m_State->LowerTeethDepthOffset, -3.0f, 3.0f,
                  defaults.LowerTeethDepthOffset, "", "Forward/back offset for lower teeth rig.",
                  [](Audio2FacePanelState& s, float v) { s.LowerTeethDepthOffset = v; });
    }

    // 5. Blendshape Solver (PGD)
    if (UIElement* body = makeFoldout("solver", "Blendshape Solver (PGD)", true))
    {
        addSlider(body, "Audio Gain", m_State->Gain, 0.2f, 8.0f, defaults.Gain, "",
                  "Input audio gain driving formant viseme openness.",
                  [](Audio2FacePanelState& s, float v) { s.Gain = v; });
        addSlider(body, "L1 Regularization", m_State->RegularizationL1, 0.0f, 1.0f, defaults.RegularizationL1, "",
                  "L1 sparsity soft-thresholding suppressing noisy minor channels.",
                  [](Audio2FacePanelState& s, float v) { s.RegularizationL1 = v; });
        addSlider(body, "L2 Regularization", m_State->RegularizationL2, 0.0f, 1.0f, defaults.RegularizationL2, "",
                  "L2 ridge shrinkage preventing saturated weights.",
                  [](Audio2FacePanelState& s, float v) { s.RegularizationL2 = v; });
        addSlider(body, "Symmetry Coupling", m_State->SymmetryCoupling, 0.0f, 1.0f, defaults.SymmetryCoupling, "",
                  "Left/right bilateral blendshape coupling.",
                  [](Audio2FacePanelState& s, float v) { s.SymmetryCoupling = v; });
        addSlider(body, "Temporal Smoothing", m_State->TemporalSmoothing, 0.0f, 1.0f, defaults.TemporalSmoothing, "",
                  "PGD temporal regularization pulling weights toward the previous frame.",
                  [](Audio2FacePanelState& s, float v) { s.TemporalSmoothing = v; });
        addSlider(body, "Template BB Size", m_State->TemplateBBSize, 1.0f, 200.0f, defaults.TemplateBBSize, "",
                  "Reference head bounding-box scale normalizing L1/L2/Temporal regularization.",
                  [](Audio2FacePanelState& s, float v) { s.TemplateBBSize = v; });
        addSlider(body, "Strength Liveliness", m_State->StrengthLiveliness, 0.0f, 2.0f,
                  defaults.StrengthLiveliness, "",
                  "Dynamic expressiveness scale applied to solved blendshape targets.",
                  [](Audio2FacePanelState& s, float v) { s.StrengthLiveliness = v; });
        addSlider(body, "Attack Smoothing", m_State->AttackSmoothing, 0.0f, 0.95f, defaults.AttackSmoothing, "",
                  "Temporal smoothing on channel rise.",
                  [](Audio2FacePanelState& s, float v) { s.AttackSmoothing = v; });
        addSlider(body, "Release Smoothing", m_State->ReleaseSmoothing, 0.0f, 0.95f, defaults.ReleaseSmoothing, "",
                  "Temporal smoothing on channel decay.",
                  [](Audio2FacePanelState& s, float v) { s.ReleaseSmoothing = v; });
    }

    // 6. Live 52-Channel Readout & Export
    if (UIElement* body = makeFoldout("readout_export", "Live 52-Channel Readout & Export", true))
    {
        m_OutMouthJaw = InspectorUI::AddReadoutRow(body, "Mouth / Jaw", nullptr, "Jaw 0.00", nullptr);
        m_OutEyesBlink = InspectorUI::AddReadoutRow(body, "Eyes / Blink", nullptr, "Blink 0.00", nullptr);
        m_OutBrows = InspectorUI::AddReadoutRow(body, "Brows", nullptr, "InnerUp 0.00", nullptr);
        m_OutCheeksTongue = InspectorUI::AddReadoutRow(body, "Cheeks / Tongue", nullptr, "Tongue 0.00", nullptr);
        m_OutEnergy = InspectorUI::AddReadoutRow(body, "RMS Energy", nullptr, "0.000", nullptr);
        m_OutExportStatus = InspectorUI::AddReadoutRow(body, "Export Status", nullptr, "Ready", nullptr);

        addSlider(body, "Export FPS", m_State->ExportFps, 12.0f, 120.0f, defaults.ExportFps, "fps",
                  "Frame rate used when sampling 52-channel JSON or CSV animation curves.",
                  [](Audio2FacePanelState& s, float v) { s.ExportFps = v; });

        InspectorUI::AddActionRowButtons(
            body, "a2f-export-row",
            {
                {"Export JSON", "Write 52-channel facial animation curve JSON to Assets/Exports/Audio2Face/.",
                 [this] { ExportCurveToProject(false); }},
                {"Export CSV", "Write 52-channel facial animation curve CSV to Assets/Exports/Audio2Face/.",
                 [this] { ExportCurveToProject(true); }},
            });
    }
}

void Audio2FacePanel::EvaluatePreviewFrame()
{
    std::vector<float> pcm;
    LoadedWavAudio loaded;
    if (!m_State->UseSyntheticSpeech && m_State->WavPath[0] != '\0' &&
        LoadWavMono16kHz(m_State->WavPath, loaded, nullptr) && !loaded.Samples.empty())
    {
        m_State->WavDurationSeconds = loaded.DurationSeconds;
        m_State->WavLoadedSamples = static_cast<uint32>(loaded.Samples.size());
        const size_t total = loaded.Samples.size();
        const size_t start = static_cast<size_t>(std::max(0.0f, m_State->PlaybackTime) * static_cast<float>(kTargetSampleRateHz));
        pcm.resize(512u, 0.0f);
        if (m_State->Looping)
        {
            for (size_t i = 0u; i < 512u; ++i)
                pcm[i] = loaded.Samples[(start + i) % total];
        }
        else if (start < total)
        {
            for (size_t i = 0u; i < 512u; ++i)
                pcm[i] = (start + i < total) ? loaded.Samples[start + i] : 0.0f;
        }
    }
    else if (m_State->UseSyntheticSpeech)
    {
        GenerateSyntheticSpeechFrame(m_State->PlaybackTime, 512u, kTargetSampleRateHz, pcm);
    }
    else
    {
        pcm.assign(512u, 0.0f);
    }

    m_PreviewSolver.SetConfig(BuildSolverConfigFromComponent(*m_State));
    m_PreviewSolver.SetEmotion(BuildEmotionWeightsFromComponent(*m_State));
    m_PreviewSolver.SetTimeSeconds(m_State->PlaybackTime);
    m_PreviewSolver.SetDeltaTimeSeconds(1.0f / 30.0f);

    AudioPcmFrame frame;
    frame.Samples = pcm;
    frame.SampleRateHz = kTargetSampleRateHz;
    frame.ChannelCount = 1u;

    Animation::FacialPose pose;
    m_PreviewSolver.Evaluate(frame, pose);
    FillComponentReadouts(pose, m_PreviewSolver.GetLastFeatures(), m_PreviewSolver.GetLastAuxOutputs(), *m_State);

    if (m_OutMouthJaw)
    {
        m_OutMouthJaw->SetText("Jaw " + FormatFixedPlaces(m_State->OutJawOpen, 2) +
                               " | Funnel " + FormatFixedPlaces(m_State->OutMouthFunnel, 2) +
                               " | Pucker " + FormatFixedPlaces(m_State->OutMouthPucker, 2) +
                               " | Smile " + FormatFixedPlaces(m_State->OutSmileAvg, 2));
    }
    if (m_OutEyesBlink)
    {
        m_OutEyesBlink->SetText("Blink " + FormatFixedPlaces(m_State->OutBlinkAvg, 2) +
                                " | Wide " + FormatFixedPlaces(m_State->OutEyeWideAvg, 2) +
                                " | Gaze L(" + FormatFixedPlaces(m_State->OutLeftEyeYaw, 1) + "," +
                                FormatFixedPlaces(m_State->OutLeftEyePitch, 1) + ")");
    }
    if (m_OutBrows)
    {
        m_OutBrows->SetText("InnerUp " + FormatFixedPlaces(m_State->OutBrowInnerUp, 2) +
                            " | OuterUp " + FormatFixedPlaces(m_State->OutBrowOuterUpAvg, 2) +
                            " | Down " + FormatFixedPlaces(m_State->OutBrowDownAvg, 2));
    }
    if (m_OutCheeksTongue)
    {
        m_OutCheeksTongue->SetText("Puff " + FormatFixedPlaces(m_State->OutCheekPuff, 2) +
                                   " | Squint " + FormatFixedPlaces(m_State->OutCheekSquintAvg, 2) +
                                   " | Sneer " + FormatFixedPlaces(m_State->OutNoseSneerAvg, 2) +
                                   " | Tongue " + FormatFixedPlaces(m_State->OutTongueOut, 2));
    }
    if (m_OutEnergy)
        m_OutEnergy->SetText(FormatFixedPlaces(m_State->OutEnergyRms, 3));
}

void Audio2FacePanel::ExportCurveToProject(bool asCsv)
{
    LoadedWavAudio loadedWav;
    const LoadedWavAudio* wavPtr = nullptr;
    float duration = 4.0f;
    if (!m_State->UseSyntheticSpeech && m_State->WavPath[0] != '\0' &&
        LoadWavMono16kHz(m_State->WavPath, loadedWav, nullptr) && !loadedWav.Samples.empty())
    {
        wavPtr = &loadedWav;
        duration = std::max(0.25f, loadedWav.DurationSeconds);
    }

    const float fps = std::clamp(m_State->ExportFps, 12.0f, 120.0f);
    const std::vector<Animation::FacialPose> frames =
        SampleFacialAnimationCurve(*m_State, duration, fps, wavPtr);

    const std::filesystem::path dir =
        EngineCore::GetInstance().GetAssetManager().GetAssetRoot() / "Exports" / "Audio2Face";
    const std::filesystem::path outPath = dir / (asCsv ? "audio2face_curve.csv" : "audio2face_curve.json");
    std::string err;
    if (!ExportFacialPoseStreamFile(outPath, frames, fps, asCsv, &err))
    {
        const std::string msg = "Export failed: " + err;
        if (m_OutExportStatus)
            m_OutExportStatus->SetText(msg);
        SetStatus(msg);
        return;
    }

    const std::string msg = "Exported " + outPath.filename().string() + " (" + std::to_string(frames.size()) +
                            " frames @ " + FormatFixed(fps, 0) + " fps)";
    if (m_OutExportStatus)
        m_OutExportStatus->SetText(msg);
    SetStatus(msg);
}

void Audio2FacePanel::SetStatus(const std::string& message)
{
    if (auto* l = FindById<Label>("A2fStatusLabel"_sid).Get())
        l->SetText(message);
}

} // namespace GameEngine::Audio2Face
