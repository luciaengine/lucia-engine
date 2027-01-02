#include "Audio2FaceInspector.h"

#include "Audio2FaceComponent.h"
#include "Audio2FaceDemoSpawner.h"

#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "EditorChangeNotifications.h"
#include "InspectorRegistry.h"
#include "Inspectors/InspectorDragHelpers.h"
#include "Inspectors/InspectorUIHelpers.h"
#include "Types/FormatNumber.h"
#include "UI/Controls/Foldout.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/TextField.h"
#include "UndoRedo/UndoRedoService.h"

#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <string_view>

namespace GameEngine::Audio2Face
{
namespace
{

using Comp = Components::Audio2Face;
using History = Editor::UndoRedoService;
using Snapshot = History::SnapshotTarget::Snapshot;

bool& SectionExpanded(std::string_view key, bool expandedByDefault)
{
    static std::map<std::string, bool, std::less<>> s_Flags;
    if (auto it = s_Flags.find(key); it != s_Flags.end())
        return it->second;
    return s_Flags.emplace(std::string(key), expandedByDefault).first->second;
}

Foldout* AddSection(UIElement* parent, std::string_view key, std::string_view title, bool expandedByDefault)
{
    if (!parent)
        return nullptr;
    bool& expanded = SectionExpanded("Audio2Face/" + std::string(key), expandedByDefault);
    auto section = std::make_unique<Foldout>();
    Foldout* raw = section.get();
    raw->SetTitle(std::string(title));
    raw->AddClass("rp-foldout");
    raw->AddClass("inspector-component-section");
    if (UIElement* titleEl = InspectorDrag::FindChildByClass(raw->GetHeader(), "foldout-title"))
        titleEl->AddClass("inspector-component-section-title");
    raw->SetExpanded(expanded);
    raw->SetOnExpandedChanged([&expanded](Foldout&, bool nowExpanded) { expanded = nowExpanded; });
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
        if (!target.IsValid()) return false;
        const Comp* comp = target.World->GetComponent<Comp>(target.Entity);
        if (!comp) return false;
        bytes.resize(sizeof(Comp));
        std::memcpy(bytes.data(), comp, sizeof(Comp));
        return true;
    }

    static bool Restore(const EditTarget& target, const Snapshot& bytes)
    {
        if (!target.IsValid() || bytes.size() != sizeof(Comp)) return false;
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
    if (!existing) return;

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
        if (refresh) refresh();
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
        ECS::World* world = ResolveWorld(ctx);
        if (!world || !ctx.Entity.IsValid() || !world->IsValid(ctx.Entity))
            return;
        auto writeVal = [world, entity = ctx.Entity, setter, value]() {
            if (const Comp* cur = world->GetComponent<Comp>(entity))
            {
                Comp next = *cur;
                setter(next, value);
                world->AddComponentImmediate(entity, next);
            }
        };
        if (!ctx.Undo)
        {
            writeVal();
            if (ctx.ChangeNotifications)
                ctx.ChangeNotifications->NotifyComponentChange<Comp>(
                    world, ctx.Entity, commit ? Editor::EditChangeKind::Commit : Editor::EditChangeKind::Preview);
            if (refresh) refresh();
            return;
        }
        EditTarget target{world, ctx.Entity, ctx.ChangeNotifications, refresh};
        if (!*edit)
        {
            *edit = ctx.Undo->BeginInteractiveEdit(
                "Change " + label,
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
    };

    const auto row = InspectorDrag::AddFloatSliderRow(
        parent, label, initial, minVal, maxVal,
        [apply](float v) { apply(v, false); },
        [apply](float v) { apply(v, true); },
        tooltip, unit);
    InspectorDrag::SetupLabelDragSlider(row.Label, row.Slider, nullptr, nullptr, defaultVal);
}

} // namespace

void BuildAudio2FaceInspector(const InspectorContext& ctx)
{
    ECS::World* world = ResolveWorld(ctx);
    if (!ctx.Parent || !world || !ctx.Entity.IsValid() || !world->IsValid(ctx.Entity))
        return;
    const Comp* compPtr = world->GetComponent<Comp>(ctx.Entity);
    if (!compPtr) return;
    const Comp comp = *compPtr;

    struct Readouts
    {
        Label* Jaw = nullptr;
        Label* Funnel = nullptr;
        Label* Pucker = nullptr;
        Label* Smile = nullptr;
        Label* Brow = nullptr;
        Label* Blink = nullptr;
        Label* Energy = nullptr;
    };
    auto readouts = std::make_shared<Readouts>();

    auto refresh = [ctx, readouts]() {
        ECS::World* w = ResolveWorld(ctx);
        if (!w || !ctx.Entity.IsValid() || !w->IsValid(ctx.Entity))
            return;
        const Comp* cur = w->GetComponent<Comp>(ctx.Entity);
        if (!cur) return;
        if (readouts->Jaw) readouts->Jaw->SetText(FormatFixed(cur->OutJawOpen, 2));
        if (readouts->Funnel) readouts->Funnel->SetText(FormatFixed(cur->OutMouthFunnel, 2));
        if (readouts->Pucker) readouts->Pucker->SetText(FormatFixed(cur->OutMouthPucker, 2));
        if (readouts->Smile) readouts->Smile->SetText(FormatFixed(cur->OutSmileAvg, 2));
        if (readouts->Brow) readouts->Brow->SetText(FormatFixed(cur->OutBrowInnerUp, 2));
        if (readouts->Blink) readouts->Blink->SetText(FormatFixed(cur->OutBlinkAvg, 2));
        if (readouts->Energy) readouts->Energy->SetText(FormatFixed(cur->OutEnergyRms, 3));
    };

    InspectorDrag::AddToggleRow(
        ctx.Parent, "Enabled", comp.Enabled,
        [ctx, refresh](bool v) { ApplyEdit(ctx, "Toggle Audio2Face", [v](Comp& c) { c.Enabled = v; }, refresh); });
    InspectorDrag::AddToggleRow(
        ctx.Parent, "Test Speech", comp.UseSyntheticSpeech,
        [ctx, refresh](bool v) { ApplyEdit(ctx, "Toggle Test Speech", [v](Comp& c) { c.UseSyntheticSpeech = v; }, refresh); },
        "Use the built-in synthetic speech cadence generator for live preview without a WAV file.");
    InspectorDrag::AddToggleRow(
        ctx.Parent, "Drive Face Rig", comp.DriveChildFaceRig,
        [ctx, refresh](bool v) { ApplyEdit(ctx, "Toggle Child Face Rig", [v](Comp& c) { c.DriveChildFaceRig = v; }, refresh); },
        "Animate procedural child jaw/eye/brow entities in addition to MorphTargetWeights.");

    if (TextField* wavField = InspectorUI::AddTextRow(
            ctx.Parent, "WAV File Path", std::string(comp.GetWavPathView()),
            "Path to a PCM/float WAV file (resampled to 16 kHz mono)."))
    {
        wavField->SetOnValueChanged([ctx, refresh](const std::string& val) {
            ApplyEdit(ctx, "Change WAV Path", [val](Comp& c) { c.SetWavPath(val); }, refresh);
        });
    }

    if (TextField* endpointField = InspectorUI::AddTextRow(
            ctx.Parent, "External Endpoint", std::string(comp.GetEndpointView()),
            "Optional external microservice URL. Leave empty for local clean-room formant solving."))
    {
        endpointField->SetOnValueChanged([ctx, refresh](const std::string& val) {
            ApplyEdit(ctx, "Change External Endpoint", [val](Comp& c) { c.SetEndpoint(val); }, refresh);
        });
    }

    if (Foldout* sec = AddSection(ctx.Parent, "emotions", "6-Axis Emotion Modulator", true))
    {
        UIElement* body = sec->GetContentContainer();
        AddFloatSlider(body, ctx, "Emotion Blend", comp.EmotionBlend, 0.0f, 1.0f, 0.75f, nullptr, nullptr,
                       [](Comp& c, float v) { c.EmotionBlend = v; }, refresh);
        AddFloatSlider(body, ctx, "Neutral", comp.EmotionNeutral, 0.0f, 1.0f, 0.60f, nullptr, nullptr,
                       [](Comp& c, float v) { c.EmotionNeutral = v; }, refresh);
        AddFloatSlider(body, ctx, "Joy", comp.EmotionJoy, 0.0f, 1.0f, 0.25f, nullptr, nullptr,
                       [](Comp& c, float v) { c.EmotionJoy = v; }, refresh);
        AddFloatSlider(body, ctx, "Anger", comp.EmotionAnger, 0.0f, 1.0f, 0.0f, nullptr, nullptr,
                       [](Comp& c, float v) { c.EmotionAnger = v; }, refresh);
        AddFloatSlider(body, ctx, "Sadness", comp.EmotionSadness, 0.0f, 1.0f, 0.0f, nullptr, nullptr,
                       [](Comp& c, float v) { c.EmotionSadness = v; }, refresh);
        AddFloatSlider(body, ctx, "Fear", comp.EmotionFear, 0.0f, 1.0f, 0.0f, nullptr, nullptr,
                       [](Comp& c, float v) { c.EmotionFear = v; }, refresh);
        AddFloatSlider(body, ctx, "Surprise", comp.EmotionSurprise, 0.0f, 1.0f, 0.15f, nullptr, nullptr,
                       [](Comp& c, float v) { c.EmotionSurprise = v; }, refresh);
    }

    if (Foldout* sec = AddSection(ctx.Parent, "solver", "PGD Solver Controls", true))
    {
        UIElement* body = sec->GetContentContainer();
        AddFloatSlider(body, ctx, "Gain", comp.Gain, 0.2f, 8.0f, 3.2f, nullptr, nullptr,
                       [](Comp& c, float v) { c.Gain = v; }, refresh);
        AddFloatSlider(body, ctx, "Attack Smooth", comp.AttackSmoothing, 0.0f, 0.95f, 0.25f, nullptr, nullptr,
                       [](Comp& c, float v) { c.AttackSmoothing = v; }, refresh);
        AddFloatSlider(body, ctx, "Release Smooth", comp.ReleaseSmoothing, 0.0f, 0.95f, 0.55f, nullptr, nullptr,
                       [](Comp& c, float v) { c.ReleaseSmoothing = v; }, refresh);
        AddFloatSlider(body, ctx, "L2 Regularization", comp.RegularizationL2, 0.0f, 0.8f, 0.08f, nullptr, nullptr,
                       [](Comp& c, float v) { c.RegularizationL2 = v; }, refresh);
        AddFloatSlider(body, ctx, "Symmetry", comp.SymmetryCoupling, 0.0f, 1.0f, 0.65f, nullptr, nullptr,
                       [](Comp& c, float v) { c.SymmetryCoupling = v; }, refresh);
        AddFloatSlider(body, ctx, "Blink Rate", comp.BlinkRatePerMin, 0.0f, 40.0f, 16.0f, nullptr, "/min",
                       [](Comp& c, float v) { c.BlinkRatePerMin = v; }, refresh);
        InspectorDrag::AddToggleRow(
            body, "Micro-Saccades", comp.EnableMicroSaccades,
            [ctx, refresh](bool v) {
                ApplyEdit(ctx, "Toggle Micro-Saccades", [v](Comp& c) { c.EnableMicroSaccades = v; }, refresh);
            });
    }

    if (Foldout* sec = AddSection(ctx.Parent, "readout", "Live Channel Readouts", true))
    {
        UIElement* body = sec->GetContentContainer();
        readouts->Jaw = InspectorUI::AddReadoutRow(body, "JawOpen", nullptr, "0.00", nullptr);
        readouts->Funnel = InspectorUI::AddReadoutRow(body, "MouthFunnel", nullptr, "0.00", nullptr);
        readouts->Pucker = InspectorUI::AddReadoutRow(body, "MouthPucker", nullptr, "0.00", nullptr);
        readouts->Smile = InspectorUI::AddReadoutRow(body, "Smile (Avg)", nullptr, "0.00", nullptr);
        readouts->Brow = InspectorUI::AddReadoutRow(body, "BrowInnerUp", nullptr, "0.00", nullptr);
        readouts->Blink = InspectorUI::AddReadoutRow(body, "EyeBlink (Avg)", nullptr, "0.00", nullptr);
        readouts->Energy = InspectorUI::AddReadoutRow(body, "RMS Energy", nullptr, "0.000", nullptr);
        refresh();
    }

    InspectorUI::AddActionButton(
        ctx.Parent, "a2f-reset-row", "Reset Defaults",
        [ctx, refresh] {
            ApplyEdit(ctx, "Reset Audio2Face Defaults", [](Comp& c) { c = Comp{}; }, refresh);
            if (ctx.RequestInspectorRefresh)
                ctx.RequestInspectorRefresh();
        },
        "Restore default Audio2Face formant solver and emotion weights.");
}

} // namespace GameEngine::Audio2Face
