#include "Audio2FacePanel.h"

#include "Audio2FaceDemoSpawner.h"
#include "Audio2FaceWavLoader.h"

#include "Animation/Facial/FacialChannel.h"
#include "Components/HierarchyQueries.h"
#include "Core/Engine.h"
#include "Editor/Registries/EditorSceneCommands.h"
#include "Types/FormatNumber.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/Slider.h"
#include "UI/Controls/TextField.h"
#include "UI/Controls/Toggle.h"
#include "UndoRedo/History/EditChangeKind.h"
#include "UndoRedo/IEditorCommand.h"

#include <algorithm>
#include <cstring>
#include <type_traits>
#include <vector>

namespace GameEngine::Audio2Face
{
namespace
{

static_assert(std::is_trivially_copyable_v<Audio2FacePanelState>,
              "Audio2FacePanelState must be trivially copyable for snapshot undo/redo.");

void CopyFixed(char* dst, size_t cap, std::string_view src)
{
    std::memset(dst, 0, cap);
    const size_t n = std::min(src.size(), cap - 1u);
    if (n > 0u)
        std::memcpy(dst, src.data(), n);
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
        if (!ptr) return false;
        outBytes.resize(sizeof(Audio2FacePanelState));
        std::memcpy(outBytes.data(), ptr.get(), sizeof(Audio2FacePanelState));
        return true;
    }

    static bool Apply(const StateSnapshotTarget& st,
                      const Editor::UndoRedoService::SnapshotTarget::Snapshot& bytes)
    {
        const auto ptr = st.Target.lock();
        if (!ptr || bytes.size() != sizeof(Audio2FacePanelState)) return false;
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
                panel->RefreshControlsFromState();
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
        if (!world) return;
        const Audio2FaceSpawnReport report = SpawnTalkingFaceDemo(*world, Mathematics::Vector3(0.0f, 0.0f, 0.0f));
        SpawnedRoot = report.RootEntity;
        if (Alive.lock() && Panel)
            Panel->SetStatus(report.Summary);
    }

    void Undo() override
    {
        ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
        DestroySubtree(world, SpawnedRoot);
        SpawnedRoot = {};
        if (Alive.lock() && Panel)
            Panel->SetStatus("Removed talking face demo.");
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
    if (auto* wav = FindById<TextField>("A2fWavPathField"_sid).Get())
    {
        wav->SetPlaceholder("Path to PCM/float WAV file (resampled to 16 kHz mono)");
        wav->SetOnValueChanged([this](const std::string& val) {
            Audio2FacePanelState next = *m_State;
            CopyFixed(next.WavPath, sizeof(next.WavPath), val);
            ApplyStateEdit("Change WAV Path", next);
            EvaluatePreviewFrame();
        });
    }

    if (auto* ep = FindById<TextField>("A2fEndpointField"_sid).Get())
    {
        ep->SetPlaceholder("Optional external microservice URL (empty = local formant solver)");
        ep->SetOnValueChanged([this](const std::string& val) {
            Audio2FacePanelState next = *m_State;
            CopyFixed(next.EndpointUrl, sizeof(next.EndpointUrl), val);
            ApplyStateEdit("Change Audio2Face Endpoint", next);
        });
    }

    if (auto* ts = FindById<Toggle>("A2fTestSpeechToggle"_sid).Get())
    {
        ts->SetOnValueChanged([this](bool v) {
            Audio2FacePanelState next = *m_State;
            next.UseSyntheticSpeech = v;
            ApplyStateEdit("Toggle Test Speech", next);
            EvaluatePreviewFrame();
        });
    }

    auto bindSlider = [this](StringId id, float minV, float maxV, const char* label, auto setter) {
        if (auto* slider = FindById<Slider>(id).Get())
        {
            slider->SetMin(minV);
            slider->SetMax(maxV);
            slider->SetOnValueChanged([this, label, setter](const float& v) {
                Audio2FacePanelState next = *m_State;
                setter(next, v);
                ApplyStateEdit(label, next);
                EvaluatePreviewFrame();
            });
        }
    };

    bindSlider("A2fEmoBlendSlider"_sid, 0.0f, 1.0f, "Change Emotion Blend",
               [](Audio2FacePanelState& s, float v) { s.EmotionBlend = v; });
    bindSlider("A2fEmoNeutralSlider"_sid, 0.0f, 1.0f, "Change Neutral Emotion",
               [](Audio2FacePanelState& s, float v) { s.EmotionNeutral = v; });
    bindSlider("A2fEmoJoySlider"_sid, 0.0f, 1.0f, "Change Joy Emotion",
               [](Audio2FacePanelState& s, float v) { s.EmotionJoy = v; });
    bindSlider("A2fEmoAngerSlider"_sid, 0.0f, 1.0f, "Change Anger Emotion",
               [](Audio2FacePanelState& s, float v) { s.EmotionAnger = v; });
    bindSlider("A2fEmoSadnessSlider"_sid, 0.0f, 1.0f, "Change Sadness Emotion",
               [](Audio2FacePanelState& s, float v) { s.EmotionSadness = v; });
    bindSlider("A2fEmoFearSlider"_sid, 0.0f, 1.0f, "Change Fear Emotion",
               [](Audio2FacePanelState& s, float v) { s.EmotionFear = v; });
    bindSlider("A2fEmoSurpriseSlider"_sid, 0.0f, 1.0f, "Change Surprise Emotion",
               [](Audio2FacePanelState& s, float v) { s.EmotionSurprise = v; });

    bindSlider("A2fGainSlider"_sid, 0.2f, 8.0f, "Change Audio Gain",
               [](Audio2FacePanelState& s, float v) { s.Gain = v; });
    bindSlider("A2fAttackSlider"_sid, 0.0f, 0.95f, "Change Attack Smoothing",
               [](Audio2FacePanelState& s, float v) { s.AttackSmoothing = v; });
    bindSlider("A2fReleaseSlider"_sid, 0.0f, 0.95f, "Change Release Smoothing",
               [](Audio2FacePanelState& s, float v) { s.ReleaseSmoothing = v; });
    bindSlider("A2fRegSlider"_sid, 0.0f, 0.8f, "Change L2 Regularization",
               [](Audio2FacePanelState& s, float v) { s.RegularizationL2 = v; });
    bindSlider("A2fSymSlider"_sid, 0.0f, 1.0f, "Change Symmetry Coupling",
               [](Audio2FacePanelState& s, float v) { s.SymmetryCoupling = v; });
    bindSlider("A2fBlinkSlider"_sid, 0.0f, 40.0f, "Change Blink Rate",
               [](Audio2FacePanelState& s, float v) { s.BlinkRatePerMin = v; });

    if (auto* sampleBtn = FindById<Button>("A2fSampleButton"_sid).Get())
    {
        sampleBtn->SetOnClick([this](UIEvent&) {
            m_State->PreviewTime += 0.35f;
            EvaluatePreviewFrame();
            SetStatus("Evaluated preview frame at t=" + FormatFixed(m_State->PreviewTime, 2) + " s.");
        });
    }

    if (auto* spawnBtn = FindById<Button>("A2fSpawnDemoButton"_sid).Get())
    {
        spawnBtn->SetOnClick([this](UIEvent&) {
            auto cmd = std::make_unique<SpawnFaceCommand>();
            cmd->Alive = m_Alive;
            cmd->Panel = this;
            if (m_Undo) m_Undo->Execute(std::move(cmd));
            else cmd->Do();
        });
    }

    RefreshControlsFromState();
    EvaluatePreviewFrame();
}

void Audio2FacePanel::OnLayoutReconciled()
{
    OnLayoutBound();
}

void Audio2FacePanel::ApplyStateEdit(const char* label, const Audio2FacePanelState& next)
{
    if (std::memcmp(m_State.get(), &next, sizeof(Audio2FacePanelState)) == 0)
        return;

    if (m_Undo)
    {
        StateSnapshotTarget target{m_State, m_Alive, this};
        auto edit = m_Undo->BeginInteractiveEdit(
            label,
            Editor::UndoRedoService::SnapshotTarget(
                target, &StateSnapshotTarget::Capture,
                &StateSnapshotTarget::Apply, &StateSnapshotTarget::Notify));
        edit.Preview([this, &next] { *m_State = next; });
        edit.Commit();
    }
    else
    {
        *m_State = next;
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

    if (auto* l = FindById<Label>("A2fOutJaw"_sid).Get())
        l->SetText(FormatFixed(pose.GetWeight(Animation::FacialChannel::JawOpen), 2));
    if (auto* l = FindById<Label>("A2fOutFunnel"_sid).Get())
        l->SetText(FormatFixed(pose.GetWeight(Animation::FacialChannel::MouthFunnel), 2));
    if (auto* l = FindById<Label>("A2fOutPucker"_sid).Get())
        l->SetText(FormatFixed(pose.GetWeight(Animation::FacialChannel::MouthPucker), 2));
    if (auto* l = FindById<Label>("A2fOutSmile"_sid).Get())
    {
        const float smile = 0.5f * (pose.GetWeight(Animation::FacialChannel::MouthSmileLeft) +
                                    pose.GetWeight(Animation::FacialChannel::MouthSmileRight));
        l->SetText(FormatFixed(smile, 2));
    }
    if (auto* l = FindById<Label>("A2fOutBrow"_sid).Get())
        l->SetText(FormatFixed(pose.GetWeight(Animation::FacialChannel::BrowInnerUp), 2));
    if (auto* l = FindById<Label>("A2fOutBlink"_sid).Get())
    {
        const float blink = 0.5f * (pose.GetWeight(Animation::FacialChannel::EyeBlinkLeft) +
                                    pose.GetWeight(Animation::FacialChannel::EyeBlinkRight));
        l->SetText(FormatFixed(blink, 2));
    }

    RefreshControlsFromState();
}

void Audio2FacePanel::RefreshControlsFromState()
{
    if (auto* f = FindById<TextField>("A2fWavPathField"_sid).Get())
        f->SetValueWithoutNotify(m_State->WavPath);
    if (auto* f = FindById<TextField>("A2fEndpointField"_sid).Get())
        f->SetValueWithoutNotify(m_State->EndpointUrl);
    if (auto* t = FindById<Toggle>("A2fTestSpeechToggle"_sid).Get())
        t->SetValueWithoutNotify(m_State->UseSyntheticSpeech);

    auto setSlider = [this](StringId sId, StringId lId, float val, int decimals) {
        if (auto* s = FindById<Slider>(sId).Get())
            s->SetValueWithoutNotify(val);
        if (auto* l = FindById<Label>(lId).Get())
            l->SetText(FormatFixed(val, decimals));
    };

    setSlider("A2fEmoBlendSlider"_sid, "A2fEmoBlendValue"_sid, m_State->EmotionBlend, 2);
    setSlider("A2fEmoNeutralSlider"_sid, "A2fEmoNeutralValue"_sid, m_State->EmotionNeutral, 2);
    setSlider("A2fEmoJoySlider"_sid, "A2fEmoJoyValue"_sid, m_State->EmotionJoy, 2);
    setSlider("A2fEmoAngerSlider"_sid, "A2fEmoAngerValue"_sid, m_State->EmotionAnger, 2);
    setSlider("A2fEmoSadnessSlider"_sid, "A2fEmoSadnessValue"_sid, m_State->EmotionSadness, 2);
    setSlider("A2fEmoFearSlider"_sid, "A2fEmoFearValue"_sid, m_State->EmotionFear, 2);
    setSlider("A2fEmoSurpriseSlider"_sid, "A2fEmoSurpriseValue"_sid, m_State->EmotionSurprise, 2);

    setSlider("A2fGainSlider"_sid, "A2fGainValue"_sid, m_State->Gain, 2);
    setSlider("A2fAttackSlider"_sid, "A2fAttackValue"_sid, m_State->AttackSmoothing, 2);
    setSlider("A2fReleaseSlider"_sid, "A2fReleaseValue"_sid, m_State->ReleaseSmoothing, 2);
    setSlider("A2fRegSlider"_sid, "A2fRegValue"_sid, m_State->RegularizationL2, 2);
    setSlider("A2fSymSlider"_sid, "A2fSymValue"_sid, m_State->SymmetryCoupling, 2);
    setSlider("A2fBlinkSlider"_sid, "A2fBlinkValue"_sid, m_State->BlinkRatePerMin, 1);
}

void Audio2FacePanel::SetStatus(const std::string& message)
{
    if (auto* l = FindById<Label>("A2fStatusLabel"_sid).Get())
        l->SetText(message);
}

} // namespace GameEngine::Audio2Face
