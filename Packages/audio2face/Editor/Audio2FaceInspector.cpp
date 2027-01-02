#include "Audio2FaceInspector.h"

#include "Audio2FaceBridge.h"
#include "Audio2FaceComponent.h"
#include "Audio2FaceFormantSolver.h"
#include "Audio2FaceWavLoader.h"

#include "Assets/AssetManager.h"
#include "Core/Engine.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "EditorChangeNotifications.h"
#include "InspectorRegistry.h"
#include "Inspectors/InspectorDragHelpers.h"
#include "Inspectors/InspectorUIHelpers.h"
#include "Types/FlatMap.h"
#include "Types/FormatNumber.h"
#include "UI/Controls/Dropdown.h"
#include "UI/Controls/Foldout.h"
#include "UI/Controls/IntField.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/Slider.h"
#include "UI/Controls/TextField.h"
#include "UI/UIManager.h"
#include "UI/UIManagerRef.h"
#include "UndoRedo/UndoRedoService.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::Audio2Face
{
namespace
{

using Comp = Components::Audio2Face;
using History = Editor::UndoRedoService;
using Snapshot = History::SnapshotTarget::Snapshot;

constexpr const char* kInfoCardText =
    "Runs a clean-room local formant analyzer, 10-emotion post-processor, and PGD 52-channel blendshape solver "
    "with no bundled neural weights. Configure External Endpoint to route frames to an external NVIDIA "
    "Audio2Face-3D CUDA microservice bridge.";

FlatMap<std::string, bool>& SectionExpandedMap()
{
    static FlatMap<std::string, bool> s_Flags;
    return s_Flags;
}

bool GetSectionExpanded(const std::string& key, bool expandedByDefault)
{
    auto& flags = SectionExpandedMap();
    if (const bool* found = flags.Find(key))
        return *found;
    flags.InsertOrAssign(key, expandedByDefault);
    return expandedByDefault;
}

void SetSectionExpanded(const std::string& key, bool expanded)
{
    SectionExpandedMap().InsertOrAssign(key, expanded);
}

Foldout* AddSection(UIElement* parent, std::string_view key, std::string_view title, bool expandedByDefault)
{
    if (!parent)
        return nullptr;
    const std::string fullKey = "Audio2Face/" + std::string(key);
    const bool expanded = GetSectionExpanded(fullKey, expandedByDefault);
    auto section = std::make_unique<Foldout>();
    Foldout* raw = section.get();
    raw->SetTitle(std::string(title));
    raw->AddClass("rp-foldout");
    raw->AddClass("inspector-component-section");
    if (key == "input_bridge") raw->SetIconClass("a2f-sec-icon-input");
    else if (key == "emotions") raw->SetIconClass("a2f-sec-icon-emotions");
    else if (key == "skin") raw->SetIconClass("a2f-sec-icon-skin");
    else if (key == "eyes_tongue_teeth") raw->SetIconClass("a2f-sec-icon-eyes");
    else if (key == "solver") raw->SetIconClass("a2f-sec-icon-solver");
    else if (key == "readout_export") raw->SetIconClass("a2f-sec-icon-readout");
    if (UIElement* titleEl = InspectorDrag::FindChildByClass(raw->GetHeader(), "foldout-title"))
        titleEl->AddClass("inspector-component-section-title");
    raw->SetExpanded(expanded);
    raw->SetOnExpandedChanged([fullKey](Foldout&, bool nowExpanded) { SetSectionExpanded(fullKey, nowExpanded); });
    parent->AddChild(std::move(section));
    return raw;
}

ECS::World* ResolveWorld(const InspectorContext& ctx)
{
    return ctx.GetWorld ? ctx.GetWorld() : ctx.World;
}

struct EditTarget
{
    ECS::World* World = nullptr;
    ECS::EntityHandle Entity{};
    Editor::EditorChangeNotifications* Notifications = nullptr;
    std::function<void()> OnAfter;

    bool IsValid() const
    {
        return World && Entity.IsValid() && World->IsValid(Entity) && World->HasComponent<Comp>(Entity);
    }

    static bool Capture(const EditTarget& target, Snapshot& bytes)
    {
        if (!target.IsValid())
            return false;
        const Comp* comp = target.World->GetComponent<Comp>(target.Entity);
        if (!comp)
            return false;
        bytes.resize(sizeof(Comp));
        std::memcpy(bytes.data(), comp, sizeof(Comp));
        return true;
    }

    static bool Restore(const EditTarget& target, const Snapshot& bytes)
    {
        if (!target.IsValid() || bytes.size() != sizeof(Comp))
            return false;
        Comp restored{};
        std::memcpy(&restored, bytes.data(), sizeof(Comp));
        target.World->AddComponentImmediate(target.Entity, restored);
        return true;
    }

    static void Notify(const EditTarget& target, Editor::EditChangeKind kind)
    {
        if (target.Notifications)
            target.Notifications->NotifyComponentChange<Comp>(target.World, target.Entity, kind);
        if (target.OnAfter)
            target.OnAfter();
    }
};

void ApplyEdit(const InspectorContext& ctx,
               const std::string& label,
               const std::function<void(Comp&)>& mutate,
               const std::function<void()>& refresh)
{
    ECS::World* world = ResolveWorld(ctx);
    if (!world || !ctx.Entity.IsValid() || !world->IsValid(ctx.Entity))
        return;
    const Comp* existing = world->GetComponent<Comp>(ctx.Entity);
    if (!existing)
        return;

    auto write = [&]() {
        Comp next = *existing;
        mutate(next);
        world->AddComponentImmediate(ctx.Entity, next);
    };

    if (!ctx.Undo)
    {
        write();
        if (ctx.ChangeNotifications)
            ctx.ChangeNotifications->NotifyComponentCommit<Comp>(world, ctx.Entity);
        if (refresh)
            refresh();
        return;
    }

    EditTarget target{world, ctx.Entity, ctx.ChangeNotifications, refresh};
    auto edit = ctx.Undo->BeginInteractiveEdit(
        label,
        History::SnapshotTarget(target, EditTarget::Capture, EditTarget::Restore, EditTarget::Notify));
    if (!edit)
    {
        write();
        EditTarget::Notify(target, Editor::EditChangeKind::Commit);
        return;
    }
    write();
    edit.Commit();
}

void ApplyPreviewOrCommit(const InspectorContext& ctx,
                          const std::shared_ptr<History::InteractiveEdit>& edit,
                          const std::string& label,
                          bool commit,
                          const std::function<void(Comp&)>& mutate,
                          const std::function<void()>& refresh)
{
    ECS::World* world = ResolveWorld(ctx);
    if (!world || !ctx.Entity.IsValid() || !world->IsValid(ctx.Entity))
        return;

    auto writeVal = [world, entity = ctx.Entity, mutate]() {
        if (const Comp* cur = world->GetComponent<Comp>(entity))
        {
            Comp next = *cur;
            mutate(next);
            world->AddComponentImmediate(entity, next);
        }
    };

    if (!ctx.Undo)
    {
        writeVal();
        if (ctx.ChangeNotifications)
            ctx.ChangeNotifications->NotifyComponentChange<Comp>(
                world, ctx.Entity, commit ? Editor::EditChangeKind::Commit : Editor::EditChangeKind::Preview);
        if (refresh)
            refresh();
        return;
    }

    EditTarget target{world, ctx.Entity, ctx.ChangeNotifications, refresh};
    if (!*edit)
    {
        *edit = ctx.Undo->BeginInteractiveEdit(
            label,
            History::SnapshotTarget(target, EditTarget::Capture, EditTarget::Restore, EditTarget::Notify));
    }
    if (!*edit)
    {
        writeVal();
        EditTarget::Notify(target, commit ? Editor::EditChangeKind::Commit : Editor::EditChangeKind::Preview);
        return;
    }
    if (commit)
    {
        writeVal();
        edit->Commit();
        *edit = History::InteractiveEdit{};
    }
    else
    {
        edit->Preview([writeVal] { writeVal(); });
    }
}

void AddFloatSlider(UIElement* parent,
                    const InspectorContext& ctx,
                    const std::string& label,
                    float initial,
                    float minVal,
                    float maxVal,
                    float defaultVal,
                    const char* tooltip,
                    const char* unit,
                    std::function<void(Comp&, float)> setter,
                    std::function<void()> refresh)
{
    auto edit = std::make_shared<History::InteractiveEdit>();
    auto apply = [ctx, edit, label, setter, refresh](float value, bool commit) {
        ApplyPreviewOrCommit(ctx, edit, "Change " + label, commit,
                             [setter, value](Comp& c) { setter(c, value); }, refresh);
    };

    const auto row = InspectorDrag::AddFloatSliderRow(
        parent, label, initial, minVal, maxVal,
        [apply](float v) { apply(v, false); },
        [apply](float v) { apply(v, true); },
        tooltip, unit);
    InspectorDrag::SetupLabelDragSlider(row.Label, row.Slider, nullptr, nullptr, defaultVal);
}

void AddIntSlider(UIElement* parent,
                  const InspectorContext& ctx,
                  const std::string& label,
                  int32 initial,
                  int32 minVal,
                  int32 maxVal,
                  int32 defaultVal,
                  const char* tooltip,
                  std::function<void(Comp&, int32)> setter,
                  std::function<void()> refresh)
{
    auto edit = std::make_shared<History::InteractiveEdit>();
    auto apply = [ctx, edit, label, minVal, maxVal, setter, refresh](int value, bool commit) {
        const int32 clamped = static_cast<int32>(std::clamp(value, static_cast<int>(minVal), static_cast<int>(maxVal)));
        ApplyPreviewOrCommit(ctx, edit, "Change " + label, commit,
                             [setter, clamped](Comp& c) { setter(c, clamped); }, refresh);
    };

    const auto row = InspectorDrag::AddSliderWithIntValueRow(
        parent, label, static_cast<int>(initial), static_cast<int>(minVal), static_cast<int>(maxVal),
        tooltip, /*showValueBubble=*/true);
    Slider* slider = row.Slider;
    IntField* field = row.ValueField;
    field->SetRange(static_cast<int>(minVal), static_cast<int>(maxVal));

    slider->SetOnValueChanging([field, apply](const float& value) {
        const int iv = static_cast<int>(std::lround(value));
        field->SetValueWithoutNotify(iv);
        apply(iv, false);
    });
    slider->SetOnValueChanged([field, apply](const float& value) {
        const int iv = static_cast<int>(std::lround(value));
        field->SetValueWithoutNotify(iv);
        apply(iv, true);
    });
    field->SetOnValueChanged([slider, field, minVal, maxVal, apply](const int& typed) {
        const int iv = std::clamp(typed, static_cast<int>(minVal), static_cast<int>(maxVal));
        slider->SetValueWithoutNotify(static_cast<float>(iv));
        field->SetValueWithoutNotify(iv);
        apply(iv, true);
    });
    InspectorDrag::SetupLabelDragSlider(row.Label, row.Slider, nullptr, nullptr, static_cast<float>(defaultVal));
}

struct EmotionPresetSpec
{
    const char* Id;
    const char* Label;
    std::array<float, kEmotionChannelCount> Weights;
};

constexpr std::array<EmotionPresetSpec, 11> kEmotionPresets = {{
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

std::vector<Dropdown::Option> BuildEmotionPresetOptions()
{
    std::vector<Dropdown::Option> options;
    options.reserve(kEmotionPresets.size() + 1u);
    for (const EmotionPresetSpec& p : kEmotionPresets)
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

int DetectEmotionPresetIndex(const Comp& c)
{
    const std::array<float, kEmotionChannelCount> cur = BuildEmotionWeightsFromComponent(c).ToArray();
    for (size_t i = 0u; i < kEmotionPresets.size(); ++i)
    {
        bool match = true;
        for (size_t ch = 0u; ch < kEmotionChannelCount; ++ch)
        {
            if (std::fabs(cur[ch] - kEmotionPresets[i].Weights[ch]) > 0.02f)
            {
                match = false;
                break;
            }
        }
        if (match)
            return static_cast<int>(i);
    }
    return static_cast<int>(kEmotionPresets.size());
}

void ApplyEmotionPresetToComponent(Comp& c, size_t presetIdx)
{
    if (presetIdx >= kEmotionPresets.size())
        return;
    const auto& w = kEmotionPresets[presetIdx].Weights;
    c.EmotionAmazement = w[0];
    c.EmotionAnger = w[1];
    c.EmotionCheekiness = w[2];
    c.EmotionDisgust = w[3];
    c.EmotionFear = w[4];
    c.EmotionGrief = w[5];
    c.EmotionJoy = w[6];
    c.EmotionOutOfBreath = w[7];
    c.EmotionPain = w[8];
    c.EmotionSadness = w[9];
}

std::string WriteCurveExportFile(const Comp& comp, bool asCsv)
{
    LoadedWavAudio loadedWav;
    const LoadedWavAudio* wavPtr = nullptr;
    float duration = 4.0f;
    if (!comp.UseSyntheticSpeech && comp.WavPath[0] != '\0' &&
        LoadWavMono16kHz(comp.WavPath, loadedWav, nullptr) && !loadedWav.Samples.empty())
    {
        wavPtr = &loadedWav;
        duration = std::max(0.25f, loadedWav.DurationSeconds);
    }

    const float fps = std::clamp(comp.ExportFps, 12.0f, 120.0f);
    const std::vector<Animation::FacialPose> frames =
        SampleFacialAnimationCurve(comp, duration, fps, wavPtr);

    const std::filesystem::path dir =
        EngineCore::GetInstance().GetAssetManager().GetAssetRoot() / "Exports" / "Audio2Face";
    const std::filesystem::path outPath = dir / (asCsv ? "audio2face_curve.csv" : "audio2face_curve.json");
    std::string err;
    if (!ExportFacialPoseStreamFile(outPath, frames, fps, asCsv, &err))
        return "Export failed: " + err;

    return "Exported " + outPath.filename().string() + " (" + std::to_string(frames.size()) +
           " frames @ " + FormatFixed(fps, 0) + " fps)";
}

struct LiveReadouts
{
    Label* MouthJaw = nullptr;
    Label* EyesBlink = nullptr;
    Label* Brows = nullptr;
    Label* CheeksTongue = nullptr;
    Label* Energy = nullptr;
    Label* ExportStatus = nullptr;
};

void UpdateReadoutLabels(const Comp& cur, const LiveReadouts& r)
{
    if (r.MouthJaw)
    {
        r.MouthJaw->SetText("Jaw " + FormatFixedPlaces(cur.OutJawOpen, 2) +
                            " | Funnel " + FormatFixedPlaces(cur.OutMouthFunnel, 2) +
                            " | Pucker " + FormatFixedPlaces(cur.OutMouthPucker, 2) +
                            " | Smile " + FormatFixedPlaces(cur.OutSmileAvg, 2));
    }
    if (r.EyesBlink)
    {
        r.EyesBlink->SetText("Blink " + FormatFixedPlaces(cur.OutBlinkAvg, 2) +
                             " | Wide " + FormatFixedPlaces(cur.OutEyeWideAvg, 2) +
                             " | Gaze L(" + FormatFixedPlaces(cur.OutLeftEyeYaw, 1) + "," +
                             FormatFixedPlaces(cur.OutLeftEyePitch, 1) + ")");
    }
    if (r.Brows)
    {
        r.Brows->SetText("InnerUp " + FormatFixedPlaces(cur.OutBrowInnerUp, 2) +
                         " | OuterUp " + FormatFixedPlaces(cur.OutBrowOuterUpAvg, 2) +
                         " | Down " + FormatFixedPlaces(cur.OutBrowDownAvg, 2));
    }
    if (r.CheeksTongue)
    {
        r.CheeksTongue->SetText("Puff " + FormatFixedPlaces(cur.OutCheekPuff, 2) +
                                " | Squint " + FormatFixedPlaces(cur.OutCheekSquintAvg, 2) +
                                " | Sneer " + FormatFixedPlaces(cur.OutNoseSneerAvg, 2) +
                                " | Tongue " + FormatFixedPlaces(cur.OutTongueOut, 2));
    }
    if (r.Energy)
        r.Energy->SetText(FormatFixedPlaces(cur.OutEnergyRms, 3));
}

class PeriodicReadoutPoller final : public Label
{
  public:
    PeriodicReadoutPoller(InspectorContext ctx, std::shared_ptr<LiveReadouts> readouts)
        : m_Ctx(std::move(ctx))
        , m_Readouts(std::move(readouts))
    {
        AddClass("inspector-text");
        if (UIManager* mgr = m_Ctx.Parent ? m_Ctx.Parent->GetOwnerManager() : nullptr)
        {
            m_Manager = UIManagerRef(mgr);
            m_Token = mgr->RegisterPeriodicRefresh([this]() { Poll(); });
        }
    }

    ~PeriodicReadoutPoller() override
    {
        if (UIManager* mgr = m_Manager.Get(); mgr && m_Token != 0u)
            mgr->UnregisterPeriodicRefresh(m_Token);
    }

    void Poll()
    {
        ECS::World* w = ResolveWorld(m_Ctx);
        if (!w || !m_Ctx.Entity.IsValid() || !w->IsValid(m_Ctx.Entity) || !m_Readouts)
            return;
        if (const Comp* cur = w->GetComponent<Comp>(m_Ctx.Entity))
            UpdateReadoutLabels(*cur, *m_Readouts);
    }

  private:
    InspectorContext m_Ctx;
    std::shared_ptr<LiveReadouts> m_Readouts;
    UIManagerRef m_Manager;
    std::uint64_t m_Token = 0u;
};

} // namespace

void BuildAudio2FaceInspector(const InspectorContext& ctx)
{
    ECS::World* world = ResolveWorld(ctx);
    if (!ctx.Parent || !world || !ctx.Entity.IsValid() || !world->IsValid(ctx.Entity))
        return;
    const Comp* compPtr = world->GetComponent<Comp>(ctx.Entity);
    if (!compPtr)
        return;
    const Comp comp = *compPtr;
    const Comp defaults{};

    auto readouts = std::make_shared<LiveReadouts>();
    auto refresh = [ctx, readouts]() {
        ECS::World* w = ResolveWorld(ctx);
        if (!w || !ctx.Entity.IsValid() || !w->IsValid(ctx.Entity))
            return;
        if (const Comp* cur = w->GetComponent<Comp>(ctx.Entity))
            UpdateReadoutLabels(*cur, *readouts);
    };

    InspectorUI::AddInfoCard(ctx.Parent, kInfoCardText);

    // 1. Audio Input & Bridge
    if (Foldout* sec = AddSection(ctx.Parent, "input_bridge", "Audio Input & Bridge", true))
    {
        UIElement* body = sec->GetContentContainer();
        InspectorDrag::AddToggleRow(
            body, "Enabled", comp.Enabled,
            [ctx, refresh](bool v) { ApplyEdit(ctx, "Toggle Audio2Face", [v](Comp& c) { c.Enabled = v; }, refresh); },
            "Enable or disable Audio2Face facial solving on this entity.");
        InspectorDrag::AddToggleRow(
            body, "Playing", comp.Playing,
            [ctx, refresh](bool v) { ApplyEdit(ctx, "Toggle Playing", [v](Comp& c) { c.Playing = v; }, refresh); },
            "Advance playback time automatically each frame.");
        InspectorDrag::AddToggleRow(
            body, "Looping", comp.Looping,
            [ctx, refresh](bool v) { ApplyEdit(ctx, "Toggle Looping", [v](Comp& c) { c.Looping = v; }, refresh); },
            "Loop WAV or synthetic speech playback continuously.");
        InspectorDrag::AddToggleRow(
            body, "Test Speech", comp.UseSyntheticSpeech,
            [ctx, refresh](bool v) { ApplyEdit(ctx, "Toggle Test Speech", [v](Comp& c) { c.UseSyntheticSpeech = v; }, refresh); },
            "Use the built-in synthetic speech cadence generator for live preview without a WAV file.");
        InspectorDrag::AddToggleRow(
            body, "Drive Face Rig", comp.DriveChildFaceRig,
            [ctx, refresh](bool v) { ApplyEdit(ctx, "Toggle Child Face Rig", [v](Comp& c) { c.DriveChildFaceRig = v; }, refresh); },
            "Animate procedural child jaw/eye/brow entities in addition to MorphTargetWeights.");

        if (TextField* wavField = InspectorUI::AddTextRow(
                body, "WAV File Path", std::string(comp.GetWavPathView()),
                "Path to a PCM/float WAV file (resampled to 16 kHz mono)."))
        {
            wavField->SetOnValueChanged([ctx, refresh](const std::string& val) {
                ApplyEdit(ctx, "Change WAV Path", [val](Comp& c) { c.SetWavPath(val); }, refresh);
            });
        }

        const float maxTime = std::max(4.0f, comp.WavDurationSeconds > 0.1f ? comp.WavDurationSeconds : 4.0f);
        AddFloatSlider(body, ctx, "Playback Time", comp.PlaybackTime, 0.0f, maxTime, defaults.PlaybackTime,
                       "Scrub playback position along the active audio clip.", "s",
                       [](Comp& c, float v) { c.PlaybackTime = v; }, refresh);

        if (TextField* endpointField = InspectorUI::AddTextRow(
                body, "External Endpoint", std::string(comp.GetEndpointView()),
                "Optional external NVIDIA Audio2Face-3D microservice URL. Leave empty for local solving."))
        {
            endpointField->SetOnValueChanged([ctx, refresh](const std::string& val) {
                ApplyEdit(ctx, "Change External Endpoint", [val](Comp& c) { c.SetEndpoint(val); }, refresh);
            });
        }
    }

    // 2. Audio2Emotion (10-Axis & Post-Process)
    if (Foldout* sec = AddSection(ctx.Parent, "emotions", "Audio2Emotion (10-Axis & Post-Process)", true))
    {
        UIElement* body = sec->GetContentContainer();
        const auto presetOptions = BuildEmotionPresetOptions();
        if (Dropdown* presetDropdown = InspectorUI::AddDropdownRow(
                body, "Emotion Preset", presetOptions, DetectEmotionPresetIndex(comp),
                "Quickly populate the 10 upstream Audio2Emotion weights."))
        {
            presetDropdown->SetOnValueChanged([ctx, refresh](const std::string& val) {
                for (size_t i = 0u; i < kEmotionPresets.size(); ++i)
                {
                    if (val == kEmotionPresets[i].Id)
                    {
                        ApplyEdit(ctx, std::string("Apply Emotion Preset: ") + kEmotionPresets[i].Label,
                                  [i](Comp& c) { ApplyEmotionPresetToComponent(c, i); }, refresh);
                        if (ctx.RequestInspectorRefresh)
                            ctx.RequestInspectorRefresh();
                        break;
                    }
                }
            });
        }

        AddFloatSlider(body, ctx, "Emotion Strength", comp.EmotionStrength, 0.0f, 1.0f, defaults.EmotionStrength,
                       "Overall strength multiplier applied to post-processed emotions.", nullptr,
                       [](Comp& c, float v) { c.EmotionStrength = v; }, refresh);
        AddFloatSlider(body, ctx, "Emotion Contrast", comp.EmotionContrast, 0.1f, 3.0f, defaults.EmotionContrast,
                       "Power-curve contrast separating dominant emotions from minor ones.", nullptr,
                       [](Comp& c, float v) { c.EmotionContrast = v; }, refresh);
        AddIntSlider(body, ctx, "Max Emotions", comp.MaxEmotions, 1, 10, defaults.MaxEmotions,
                     "Maximum number of top emotions kept simultaneously after pruning.",
                     [](Comp& c, int32 v) { c.MaxEmotions = v; }, refresh);
        AddFloatSlider(body, ctx, "Live Blend Coef", comp.LiveBlendCoef, 0.0f, 1.0f, defaults.LiveBlendCoef,
                       "Temporal blend inertia against the previous live emotion frame.", nullptr,
                       [](Comp& c, float v) { c.LiveBlendCoef = v; }, refresh);
        AddFloatSlider(body, ctx, "Transition Time", comp.LiveTransitionTime, 0.001f, 3.0f, defaults.LiveTransitionTime,
                       "Transition smoothing duration between live emotion states.", "s",
                       [](Comp& c, float v) { c.LiveTransitionTime = v; }, refresh);
        InspectorDrag::AddToggleRow(
            body, "Preferred Emotion", comp.EnablePreferredEmotion,
            [ctx, refresh](bool v) {
                ApplyEdit(ctx, "Toggle Preferred Emotion", [v](Comp& c) { c.EnablePreferredEmotion = v; }, refresh);
            },
            "Blend acoustic-inferred emotions toward the user's preferred 10-axis weights.");
        AddFloatSlider(body, ctx, "Preferred Strength", comp.PreferredEmotionStrength, 0.0f, 1.0f,
                       defaults.PreferredEmotionStrength,
                       "Blend factor toward preferred emotion when Preferred Emotion is enabled.", nullptr,
                       [](Comp& c, float v) { c.PreferredEmotionStrength = v; }, refresh);

        AddFloatSlider(body, ctx, "Amazement", comp.EmotionAmazement, 0.0f, 1.0f, defaults.EmotionAmazement,
                       "Amazement emotion weight.", nullptr,
                       [](Comp& c, float v) { c.EmotionAmazement = v; }, refresh);
        AddFloatSlider(body, ctx, "Anger", comp.EmotionAnger, 0.0f, 1.0f, defaults.EmotionAnger,
                       "Anger emotion weight.", nullptr,
                       [](Comp& c, float v) { c.EmotionAnger = v; }, refresh);
        AddFloatSlider(body, ctx, "Cheekiness", comp.EmotionCheekiness, 0.0f, 1.0f, defaults.EmotionCheekiness,
                       "Cheekiness emotion weight.", nullptr,
                       [](Comp& c, float v) { c.EmotionCheekiness = v; }, refresh);
        AddFloatSlider(body, ctx, "Disgust", comp.EmotionDisgust, 0.0f, 1.0f, defaults.EmotionDisgust,
                       "Disgust emotion weight.", nullptr,
                       [](Comp& c, float v) { c.EmotionDisgust = v; }, refresh);
        AddFloatSlider(body, ctx, "Fear", comp.EmotionFear, 0.0f, 1.0f, defaults.EmotionFear,
                       "Fear emotion weight.", nullptr,
                       [](Comp& c, float v) { c.EmotionFear = v; }, refresh);
        AddFloatSlider(body, ctx, "Grief", comp.EmotionGrief, 0.0f, 1.0f, defaults.EmotionGrief,
                       "Grief emotion weight.", nullptr,
                       [](Comp& c, float v) { c.EmotionGrief = v; }, refresh);
        AddFloatSlider(body, ctx, "Joy", comp.EmotionJoy, 0.0f, 1.0f, defaults.EmotionJoy,
                       "Joy emotion weight.", nullptr,
                       [](Comp& c, float v) { c.EmotionJoy = v; }, refresh);
        AddFloatSlider(body, ctx, "Out of Breath", comp.EmotionOutOfBreath, 0.0f, 1.0f, defaults.EmotionOutOfBreath,
                       "Out-of-breath emotion weight.", nullptr,
                       [](Comp& c, float v) { c.EmotionOutOfBreath = v; }, refresh);
        AddFloatSlider(body, ctx, "Pain", comp.EmotionPain, 0.0f, 1.0f, defaults.EmotionPain,
                       "Pain emotion weight.", nullptr,
                       [](Comp& c, float v) { c.EmotionPain = v; }, refresh);
        AddFloatSlider(body, ctx, "Sadness", comp.EmotionSadness, 0.0f, 1.0f, defaults.EmotionSadness,
                       "Sadness emotion weight.", nullptr,
                       [](Comp& c, float v) { c.EmotionSadness = v; }, refresh);
    }

    // 3. Skin & Face Post-Processing
    if (Foldout* sec = AddSection(ctx.Parent, "skin", "Skin & Face Post-Processing", true))
    {
        UIElement* body = sec->GetContentContainer();
        AddFloatSlider(body, ctx, "Skin Strength", comp.SkinStrength, 0.0f, 2.0f, defaults.SkinStrength,
                       "Global skin blendshape animation multiplier.", nullptr,
                       [](Comp& c, float v) { c.SkinStrength = v; }, refresh);
        AddFloatSlider(body, ctx, "Upper Face Strength", comp.UpperFaceStrength, 0.0f, 2.0f, defaults.UpperFaceStrength,
                       "Strength multiplier for brow and eye region channels.", nullptr,
                       [](Comp& c, float v) { c.UpperFaceStrength = v; }, refresh);
        AddFloatSlider(body, ctx, "Lower Face Strength", comp.LowerFaceStrength, 0.0f, 2.0f, defaults.LowerFaceStrength,
                       "Strength multiplier for jaw, lip, and mouth channels.", nullptr,
                       [](Comp& c, float v) { c.LowerFaceStrength = v; }, refresh);
        AddFloatSlider(body, ctx, "Upper Face Smoothing", comp.UpperFaceSmoothing, 0.001f, 0.1f,
                       defaults.UpperFaceSmoothing,
                       "Temporal smoothing time constant for upper face channels.", "s",
                       [](Comp& c, float v) { c.UpperFaceSmoothing = v; }, refresh);
        AddFloatSlider(body, ctx, "Lower Face Smoothing", comp.LowerFaceSmoothing, 0.001f, 0.1f,
                       defaults.LowerFaceSmoothing,
                       "Temporal smoothing time constant for lower face channels.", "s",
                       [](Comp& c, float v) { c.LowerFaceSmoothing = v; }, refresh);
        AddFloatSlider(body, ctx, "Face Mask Level", comp.FaceMaskLevel, 0.0f, 1.0f, defaults.FaceMaskLevel,
                       "Vertical split height separating upper and lower face masks.", nullptr,
                       [](Comp& c, float v) { c.FaceMaskLevel = v; }, refresh);
        AddFloatSlider(body, ctx, "Face Mask Softness", comp.FaceMaskSoftness, 0.001f, 0.5f, defaults.FaceMaskSoftness,
                       "Transition width across the upper/lower face mask boundary.", nullptr,
                       [](Comp& c, float v) { c.FaceMaskSoftness = v; }, refresh);
        AddFloatSlider(body, ctx, "Blink Strength", comp.BlinkStrength, 0.0f, 2.0f, defaults.BlinkStrength,
                       "Multiplier applied to periodic and expressive eye blinks.", nullptr,
                       [](Comp& c, float v) { c.BlinkStrength = v; }, refresh);
        AddFloatSlider(body, ctx, "Blink Offset", comp.BlinkOffset, 0.0f, 1.0f, defaults.BlinkOffset,
                       "Additive rest closure offset for upper/lower eyelids.", nullptr,
                       [](Comp& c, float v) { c.BlinkOffset = v; }, refresh);
        AddFloatSlider(body, ctx, "Eyelid Open Offset", comp.EyelidOpenOffset, -1.0f, 1.0f, defaults.EyelidOpenOffset,
                       "Positive widens eyelids; negative closes eyelids toward squint/blink.", nullptr,
                       [](Comp& c, float v) { c.EyelidOpenOffset = v; }, refresh);
        AddFloatSlider(body, ctx, "Lip Open Offset", comp.LipOpenOffset, -0.2f, 0.2f, defaults.LipOpenOffset,
                       "Positive parts lips at rest; negative seals lips closed.", nullptr,
                       [](Comp& c, float v) { c.LipOpenOffset = v; }, refresh);
    }

    // 4. Eyes, Tongue & Teeth
    if (Foldout* sec = AddSection(ctx.Parent, "eyes_tongue_teeth", "Eyes, Tongue & Teeth", true))
    {
        UIElement* body = sec->GetContentContainer();
        AddFloatSlider(body, ctx, "Eyeballs Strength", comp.EyeballsStrength, 0.0f, 2.0f, defaults.EyeballsStrength,
                       "Overall eyeball rotation scale.", nullptr,
                       [](Comp& c, float v) { c.EyeballsStrength = v; }, refresh);
        AddFloatSlider(body, ctx, "Saccade Strength", comp.SaccadeStrength, 0.0f, 2.0f, defaults.SaccadeStrength,
                       "Amplitude of involuntary micro-saccade eye darts.", nullptr,
                       [](Comp& c, float v) { c.SaccadeStrength = v; }, refresh);
        AddFloatSlider(body, ctx, "Left Eye Offset X", comp.LeftEyeRotOffsetX, -10.0f, 10.0f,
                       defaults.LeftEyeRotOffsetX, "Left eyeball horizontal yaw offset.", "deg",
                       [](Comp& c, float v) { c.LeftEyeRotOffsetX = v; }, refresh);
        AddFloatSlider(body, ctx, "Left Eye Offset Y", comp.LeftEyeRotOffsetY, -10.0f, 10.0f,
                       defaults.LeftEyeRotOffsetY, "Left eyeball vertical pitch offset.", "deg",
                       [](Comp& c, float v) { c.LeftEyeRotOffsetY = v; }, refresh);
        AddFloatSlider(body, ctx, "Right Eye Offset X", comp.RightEyeRotOffsetX, -10.0f, 10.0f,
                       defaults.RightEyeRotOffsetX, "Right eyeball horizontal yaw offset.", "deg",
                       [](Comp& c, float v) { c.RightEyeRotOffsetX = v; }, refresh);
        AddFloatSlider(body, ctx, "Right Eye Offset Y", comp.RightEyeRotOffsetY, -10.0f, 10.0f,
                       defaults.RightEyeRotOffsetY, "Right eyeball vertical pitch offset.", "deg",
                       [](Comp& c, float v) { c.RightEyeRotOffsetY = v; }, refresh);
        AddIntSlider(body, ctx, "Saccade Seed", comp.SaccadeSeed, 0, 4999, defaults.SaccadeSeed,
                     "Deterministic seed selecting the eye saccade sequence.",
                     [](Comp& c, int32 v) { c.SaccadeSeed = v; }, refresh);
        AddFloatSlider(body, ctx, "Blink Rate", comp.BlinkRatePerMin, 0.0f, 40.0f, defaults.BlinkRatePerMin,
                       "Periodic natural blink rate.", "/min",
                       [](Comp& c, float v) { c.BlinkRatePerMin = v; }, refresh);
        InspectorDrag::AddToggleRow(
            body, "Micro-Saccades", comp.EnableMicroSaccades,
            [ctx, refresh](bool v) {
                ApplyEdit(ctx, "Toggle Micro-Saccades", [v](Comp& c) { c.EnableMicroSaccades = v; }, refresh);
            },
            "Enable subtle involuntary eye fixation and saccade motion.");

        AddFloatSlider(body, ctx, "Tongue Strength", comp.TongueStrength, 0.0f, 3.0f, defaults.TongueStrength,
                       "Multiplier for tongue articulation.", nullptr,
                       [](Comp& c, float v) { c.TongueStrength = v; }, refresh);
        AddFloatSlider(body, ctx, "Tongue Height Offset", comp.TongueHeightOffset, -3.0f, 3.0f,
                       defaults.TongueHeightOffset, "Vertical tongue offset.", nullptr,
                       [](Comp& c, float v) { c.TongueHeightOffset = v; }, refresh);
        AddFloatSlider(body, ctx, "Tongue Depth Offset", comp.TongueDepthOffset, -3.0f, 3.0f,
                       defaults.TongueDepthOffset, "Forward/back tongue depth offset.", nullptr,
                       [](Comp& c, float v) { c.TongueDepthOffset = v; }, refresh);

        AddFloatSlider(body, ctx, "Lower Teeth Strength", comp.LowerTeethStrength, 0.0f, 2.0f,
                       defaults.LowerTeethStrength, "Lower teeth jaw motion strength multiplier.", nullptr,
                       [](Comp& c, float v) { c.LowerTeethStrength = v; }, refresh);
        AddFloatSlider(body, ctx, "Lower Teeth Height", comp.LowerTeethHeightOffset, -3.0f, 3.0f,
                       defaults.LowerTeethHeightOffset, "Vertical offset for lower teeth rig.", nullptr,
                       [](Comp& c, float v) { c.LowerTeethHeightOffset = v; }, refresh);
        AddFloatSlider(body, ctx, "Lower Teeth Depth", comp.LowerTeethDepthOffset, -3.0f, 3.0f,
                       defaults.LowerTeethDepthOffset, "Forward/back offset for lower teeth rig.", nullptr,
                       [](Comp& c, float v) { c.LowerTeethDepthOffset = v; }, refresh);
    }

    // 5. Blendshape Solver (PGD)
    if (Foldout* sec = AddSection(ctx.Parent, "solver", "Blendshape Solver (PGD)", true))
    {
        UIElement* body = sec->GetContentContainer();
        AddFloatSlider(body, ctx, "Audio Gain", comp.Gain, 0.2f, 8.0f, defaults.Gain,
                       "Input audio gain driving formant viseme openness.", nullptr,
                       [](Comp& c, float v) { c.Gain = v; }, refresh);
        AddFloatSlider(body, ctx, "L1 Regularization", comp.RegularizationL1, 0.0f, 1.0f, defaults.RegularizationL1,
                       "L1 sparsity soft-thresholding suppressing noisy minor channels.", nullptr,
                       [](Comp& c, float v) { c.RegularizationL1 = v; }, refresh);
        AddFloatSlider(body, ctx, "L2 Regularization", comp.RegularizationL2, 0.0f, 1.0f, defaults.RegularizationL2,
                       "L2 ridge shrinkage preventing saturated weights.", nullptr,
                       [](Comp& c, float v) { c.RegularizationL2 = v; }, refresh);
        AddFloatSlider(body, ctx, "Symmetry Coupling", comp.SymmetryCoupling, 0.0f, 1.0f, defaults.SymmetryCoupling,
                       "Left/right bilateral blendshape coupling.", nullptr,
                       [](Comp& c, float v) { c.SymmetryCoupling = v; }, refresh);
        AddFloatSlider(body, ctx, "Temporal Smoothing", comp.TemporalSmoothing, 0.0f, 1.0f, defaults.TemporalSmoothing,
                       "PGD temporal regularization pulling weights toward the previous frame.", nullptr,
                       [](Comp& c, float v) { c.TemporalSmoothing = v; }, refresh);
        AddFloatSlider(body, ctx, "Template BB Size", comp.TemplateBBSize, 1.0f, 200.0f, defaults.TemplateBBSize,
                       "Reference head bounding-box scale normalizing L1/L2/Temporal regularization.", nullptr,
                       [](Comp& c, float v) { c.TemplateBBSize = v; }, refresh);
        AddFloatSlider(body, ctx, "Strength Liveliness", comp.StrengthLiveliness, 0.0f, 2.0f,
                       defaults.StrengthLiveliness,
                       "Dynamic expressiveness scale applied to solved blendshape targets.", nullptr,
                       [](Comp& c, float v) { c.StrengthLiveliness = v; }, refresh);
        AddFloatSlider(body, ctx, "Attack Smoothing", comp.AttackSmoothing, 0.0f, 0.95f, defaults.AttackSmoothing,
                       "Temporal smoothing on channel rise.", nullptr,
                       [](Comp& c, float v) { c.AttackSmoothing = v; }, refresh);
        AddFloatSlider(body, ctx, "Release Smoothing", comp.ReleaseSmoothing, 0.0f, 0.95f, defaults.ReleaseSmoothing,
                       "Temporal smoothing on channel decay.", nullptr,
                       [](Comp& c, float v) { c.ReleaseSmoothing = v; }, refresh);
    }

    // 6. Live 52-Channel Readout & Export
    if (Foldout* sec = AddSection(ctx.Parent, "readout_export", "Live 52-Channel Readout & Export", true))
    {
        UIElement* body = sec->GetContentContainer();
        readouts->MouthJaw = InspectorUI::AddReadoutRow(body, "Mouth / Jaw", nullptr, "Jaw 0.00", nullptr);
        readouts->EyesBlink = InspectorUI::AddReadoutRow(body, "Eyes / Blink", nullptr, "Blink 0.00", nullptr);
        readouts->Brows = InspectorUI::AddReadoutRow(body, "Brows", nullptr, "InnerUp 0.00", nullptr);
        readouts->CheeksTongue = InspectorUI::AddReadoutRow(body, "Cheeks / Tongue", nullptr, "Tongue 0.00", nullptr);

        if (UIElement* rmsRow = InspectorUI::AddRow(body))
        {
            InspectorUI::AddLabel(rmsRow, "RMS Energy");
            UIElement* field = InspectorUI::AddFieldContainer(rmsRow);
            field->AddClass("inspector-field-readout");
            auto poller = std::make_unique<PeriodicReadoutPoller>(ctx, readouts);
            readouts->Energy = poller.get();
            field->AddChild(std::move(poller));
        }

        readouts->ExportStatus = InspectorUI::AddReadoutRow(body, "Export Status", nullptr, "Ready", nullptr);
        AddFloatSlider(body, ctx, "Export FPS", comp.ExportFps, 12.0f, 120.0f, defaults.ExportFps,
                       "Frame rate used when sampling 52-channel JSON or CSV animation curves.", "fps",
                       [](Comp& c, float v) { c.ExportFps = v; }, refresh);

        InspectorUI::AddActionRowButtons(
            body, "a2f-export-row",
            {
                {"Export JSON", "Write 52-channel facial animation curve JSON to Assets/Exports/Audio2Face/.",
                 [ctx, readouts] {
                     ECS::World* w = ResolveWorld(ctx);
                     if (!w || !ctx.Entity.IsValid() || !w->IsValid(ctx.Entity))
                         return;
                     if (const Comp* c = w->GetComponent<Comp>(ctx.Entity); c && readouts->ExportStatus)
                         readouts->ExportStatus->SetText(WriteCurveExportFile(*c, false));
                 }},
                {"Export CSV", "Write 52-channel facial animation curve CSV to Assets/Exports/Audio2Face/.",
                 [ctx, readouts] {
                     ECS::World* w = ResolveWorld(ctx);
                     if (!w || !ctx.Entity.IsValid() || !w->IsValid(ctx.Entity))
                         return;
                     if (const Comp* c = w->GetComponent<Comp>(ctx.Entity); c && readouts->ExportStatus)
                         readouts->ExportStatus->SetText(WriteCurveExportFile(*c, true));
                 }},
            });

        refresh();
    }

    InspectorUI::AddActionButton(
        ctx.Parent, "a2f-reset-row", "Reset Defaults",
        [ctx, refresh] {
            ApplyEdit(ctx, "Reset Audio2Face Defaults", [](Comp& c) { c = Comp{}; }, refresh);
            if (ctx.RequestInspectorRefresh)
                ctx.RequestInspectorRefresh();
        },
        "Restore default Audio2Face post-processing, 10-axis emotion, and PGD solver parameters.");
}

} // namespace GameEngine::Audio2Face
