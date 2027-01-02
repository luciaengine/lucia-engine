#include "Audio2FacePanel.h"

#include "Audio2FaceComponent.h"
#include "Audio2FaceDemoSpawner.h"
#include "Audio2FaceWavLoader.h"

#include "Animation/Facial/FacialChannel.h"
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
#include "UI/Controls/Foldout.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/ScrollView.h"
#include "UI/Controls/TextField.h"
#include "UndoRedo/History/EditChangeKind.h"
#include "UndoRedo/IEditorCommand.h"

#include <algorithm>
#include <cstring>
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

void CopyFixed(char* dst, size_t cap, std::string_view src)
{
    std::memset(dst, 0, cap);
    const size_t n = std::min(src.size(), cap - 1u);
    if (n > 0u)
        std::memcpy(dst, src.data(), n);
}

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
            m_State->PreviewTime += 0.35f;
            EvaluatePreviewFrame();
            SetStatus("Evaluated preview frame at t=" + FormatFixed(m_State->PreviewTime, 2) + " s.");
        });
    }

    if (auto* resetBtn = FindById<Button>("A2fResetButton"_sid).Get())
    {
        resetBtn->SetOnClick([this](UIEvent&) {
            ApplyStateEdit("Reset Audio2Face Defaults", Audio2FacePanelState{}, true);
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
    next.Enabled = m_State->Enabled;
    next.UseSyntheticSpeech = m_State->UseSyntheticSpeech;
    next.DriveChildFaceRig = m_State->DriveChildFaceRig;
    next.EnableMicroSaccades = m_State->EnableMicroSaccades;
    next.Gain = m_State->Gain;
    next.AttackSmoothing = m_State->AttackSmoothing;
    next.ReleaseSmoothing = m_State->ReleaseSmoothing;
    next.RegularizationL2 = m_State->RegularizationL2;
    next.SymmetryCoupling = m_State->SymmetryCoupling;
    next.BlinkRatePerMin = m_State->BlinkRatePerMin;
    next.EmotionBlend = m_State->EmotionBlend;
    next.EmotionNeutral = m_State->EmotionNeutral;
    next.EmotionJoy = m_State->EmotionJoy;
    next.EmotionAnger = m_State->EmotionAnger;
    next.EmotionSadness = m_State->EmotionSadness;
    next.EmotionFear = m_State->EmotionFear;
    next.EmotionSurprise = m_State->EmotionSurprise;
    next.SetWavPath(m_State->WavPath);
    next.SetEndpoint(m_State->EndpointUrl);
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
    m_OutJaw = nullptr;
    m_OutFunnel = nullptr;
    m_OutPucker = nullptr;
    m_OutSmile = nullptr;
    m_OutBrow = nullptr;
    m_OutBlink = nullptr;
    m_OutEnergy = nullptr;
    host->RemoveAllChildren();

    auto makeFoldout = [&](const char* title) -> UIElement* {
        auto fold = std::make_unique<Foldout>();
        fold->SetTitle(title);
        fold->AddClass("rp-foldout");
        fold->AddClass("inspector-component-section");
        if (UIElement* titleEl = InspectorDrag::FindChildByClass(fold->GetHeader(), "foldout-title"))
            titleEl->AddClass("inspector-component-section-title");
        fold->SetExpanded(true);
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

    if (UIElement* body = makeFoldout("Audio Input & Bridge"))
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
                body, "WAV File Path", m_State->WavPath,
                "Path to a PCM/float WAV file (resampled to 16 kHz mono)."))
        {
            wav->SetPlaceholder("Path to PCM/float WAV file (16 kHz mono)");
            wav->SetOnValueChanged([this](const std::string& val) {
                Audio2FacePanelState next = *m_State;
                CopyFixed(next.WavPath, sizeof(next.WavPath), val);
                ApplyStateEdit("Change WAV Path", next, true);
                EvaluatePreviewFrame();
            });
        }

        if (TextField* ep = InspectorUI::AddTextRow(
                body, "External Endpoint", m_State->EndpointUrl,
                "Optional external microservice URL. Leave empty for local clean-room formant solving."))
        {
            ep->SetPlaceholder("Optional external URL (empty = local solver)");
            ep->SetOnValueChanged([this](const std::string& val) {
                Audio2FacePanelState next = *m_State;
                CopyFixed(next.EndpointUrl, sizeof(next.EndpointUrl), val);
                ApplyStateEdit("Change Audio2Face Endpoint", next, true);
            });
        }
    }

    if (UIElement* body = makeFoldout("6-Axis Emotion Modulator"))
    {
        addSlider(body, "Emotion Blend", m_State->EmotionBlend, 0.0f, 1.0f, 0.75f, "", "Overall emotion blend weight.",
                  [](Audio2FacePanelState& s, float v) { s.EmotionBlend = v; });
        addSlider(body, "Neutral", m_State->EmotionNeutral, 0.0f, 1.0f, 0.60f, "", "Neutral baseline weight.",
                  [](Audio2FacePanelState& s, float v) { s.EmotionNeutral = v; });
        addSlider(body, "Joy", m_State->EmotionJoy, 0.0f, 1.0f, 0.25f, "", "Joy emotion weight.",
                  [](Audio2FacePanelState& s, float v) { s.EmotionJoy = v; });
        addSlider(body, "Anger", m_State->EmotionAnger, 0.0f, 1.0f, 0.0f, "", "Anger emotion weight.",
                  [](Audio2FacePanelState& s, float v) { s.EmotionAnger = v; });
        addSlider(body, "Sadness", m_State->EmotionSadness, 0.0f, 1.0f, 0.0f, "", "Sadness emotion weight.",
                  [](Audio2FacePanelState& s, float v) { s.EmotionSadness = v; });
        addSlider(body, "Fear", m_State->EmotionFear, 0.0f, 1.0f, 0.0f, "", "Fear emotion weight.",
                  [](Audio2FacePanelState& s, float v) { s.EmotionFear = v; });
        addSlider(body, "Surprise", m_State->EmotionSurprise, 0.0f, 1.0f, 0.15f, "", "Surprise emotion weight.",
                  [](Audio2FacePanelState& s, float v) { s.EmotionSurprise = v; });
    }

    if (UIElement* body = makeFoldout("PGD Blendshape Solver"))
    {
        addSlider(body, "Gain", m_State->Gain, 0.2f, 8.0f, 3.2f, "", "Input audio gain multiplier.",
                  [](Audio2FacePanelState& s, float v) { s.Gain = v; });
        addSlider(body, "Attack Smooth", m_State->AttackSmoothing, 0.0f, 0.95f, 0.25f, "", "Temporal smoothing on channel rise.",
                  [](Audio2FacePanelState& s, float v) { s.AttackSmoothing = v; });
        addSlider(body, "Release Smooth", m_State->ReleaseSmoothing, 0.0f, 0.95f, 0.55f, "", "Temporal smoothing on channel decay.",
                  [](Audio2FacePanelState& s, float v) { s.ReleaseSmoothing = v; });
        addSlider(body, "L2 Regularization", m_State->RegularizationL2, 0.0f, 0.8f, 0.08f, "", "Ridge shrinkage preventing saturated weights.",
                  [](Audio2FacePanelState& s, float v) { s.RegularizationL2 = v; });
        addSlider(body, "Symmetry", m_State->SymmetryCoupling, 0.0f, 1.0f, 0.65f, "", "Left/right bilateral coupling.",
                  [](Audio2FacePanelState& s, float v) { s.SymmetryCoupling = v; });
        addSlider(body, "Blink Rate", m_State->BlinkRatePerMin, 0.0f, 40.0f, 16.0f, "/min", "Periodic natural blink rate.",
                  [](Audio2FacePanelState& s, float v) { s.BlinkRatePerMin = v; });
        InspectorDrag::AddToggleRow(
            body, "Micro-Saccades", m_State->EnableMicroSaccades,
            [this](bool v) {
                Audio2FacePanelState next = *m_State;
                next.EnableMicroSaccades = v;
                ApplyStateEdit("Toggle Micro-Saccades", next, true);
                EvaluatePreviewFrame();
            },
            "Add subtle involuntary eye gaze motion.");
    }

    if (UIElement* body = makeFoldout("Live Channel Readouts"))
    {
        m_OutJaw = InspectorUI::AddReadoutRow(body, "JawOpen", nullptr, "0.00", nullptr);
        m_OutFunnel = InspectorUI::AddReadoutRow(body, "MouthFunnel", nullptr, "0.00", nullptr);
        m_OutPucker = InspectorUI::AddReadoutRow(body, "MouthPucker", nullptr, "0.00", nullptr);
        m_OutSmile = InspectorUI::AddReadoutRow(body, "Smile (Avg)", nullptr, "0.00", nullptr);
        m_OutBrow = InspectorUI::AddReadoutRow(body, "BrowInnerUp", nullptr, "0.00", nullptr);
        m_OutBlink = InspectorUI::AddReadoutRow(body, "EyeBlink (Avg)", nullptr, "0.00", nullptr);
        m_OutEnergy = InspectorUI::AddReadoutRow(body, "RMS Energy", nullptr, "0.000", nullptr);
    }
}

void Audio2FacePanel::EvaluatePreviewFrame()
{
    std::vector<float> pcm;
    LoadedWavAudio loaded;
    if (!m_State->UseSyntheticSpeech && m_State->WavPath[0] != '\0' &&
        LoadWavMono16kHz(m_State->WavPath, loaded, nullptr) && !loaded.Samples.empty())
    {
        const size_t n = std::min<size_t>(loaded.Samples.size(), 512u);
        pcm.assign(loaded.Samples.begin(), loaded.Samples.begin() + static_cast<std::ptrdiff_t>(n));
    }
    else if (m_State->UseSyntheticSpeech)
    {
        GenerateSyntheticSpeechFrame(m_State->PreviewTime, 512u, kTargetSampleRateHz, pcm);
    }
    else
    {
        pcm.assign(512u, 0.0f);
    }

    Audio2FaceSolverConfig cfg;
    cfg.Gain = m_State->Gain;
    cfg.AttackSmoothing = m_State->AttackSmoothing;
    cfg.ReleaseSmoothing = m_State->ReleaseSmoothing;
    cfg.RegularizationL2 = m_State->RegularizationL2;
    cfg.SymmetryCoupling = m_State->SymmetryCoupling;
    cfg.BlinkRatePerMin = m_State->BlinkRatePerMin;
    cfg.EmotionBlend = m_State->EmotionBlend;
    cfg.EnableMicroSaccades = m_State->EnableMicroSaccades;
    m_PreviewSolver.SetConfig(cfg);

    Audio2EmotionWeights emo;
    emo.Neutral = m_State->EmotionNeutral;
    emo.Joy = m_State->EmotionJoy;
    emo.Anger = m_State->EmotionAnger;
    emo.Sadness = m_State->EmotionSadness;
    emo.Fear = m_State->EmotionFear;
    emo.Surprise = m_State->EmotionSurprise;
    m_PreviewSolver.SetEmotion(emo);
    m_PreviewSolver.SetTimeSeconds(m_State->PreviewTime);

    AudioPcmFrame frame;
    frame.Samples = pcm;
    frame.SampleRateHz = kTargetSampleRateHz;
    frame.ChannelCount = 1u;

    Animation::FacialPose pose;
    m_PreviewSolver.Evaluate(frame, pose);
    const auto& feat = m_PreviewSolver.GetLastFeatures();

    if (m_OutJaw)
        m_OutJaw->SetText(FormatFixed(pose.GetWeight(Animation::FacialChannel::JawOpen), 2));
    if (m_OutFunnel)
        m_OutFunnel->SetText(FormatFixed(pose.GetWeight(Animation::FacialChannel::MouthFunnel), 2));
    if (m_OutPucker)
        m_OutPucker->SetText(FormatFixed(pose.GetWeight(Animation::FacialChannel::MouthPucker), 2));
    if (m_OutSmile)
    {
        const float smile = 0.5f * (pose.GetWeight(Animation::FacialChannel::MouthSmileLeft) +
                                    pose.GetWeight(Animation::FacialChannel::MouthSmileRight));
        m_OutSmile->SetText(FormatFixed(smile, 2));
    }
    if (m_OutBrow)
        m_OutBrow->SetText(FormatFixed(pose.GetWeight(Animation::FacialChannel::BrowInnerUp), 2));
    if (m_OutBlink)
    {
        const float blink = 0.5f * (pose.GetWeight(Animation::FacialChannel::EyeBlinkLeft) +
                                    pose.GetWeight(Animation::FacialChannel::EyeBlinkRight));
        m_OutBlink->SetText(FormatFixed(blink, 2));
    }
    if (m_OutEnergy)
        m_OutEnergy->SetText(FormatFixed(feat.RmsEnergy, 3));
}

void Audio2FacePanel::SetStatus(const std::string& message)
{
    if (auto* l = FindById<Label>("A2fStatusLabel"_sid).Get())
        l->SetText(message);
}

} // namespace GameEngine::Audio2Face
