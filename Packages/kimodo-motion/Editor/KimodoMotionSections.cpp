#include "KimodoMotionSections.h"

#include "Inspectors/InspectorDragHelpers.h"
#include "Inspectors/InspectorUIHelpers.h"
#include "Types/FlatMap.h"
#include "Types/FormatNumber.h"
#include "Types/Fnv1a.h"
#include "UI/Controls/Dropdown.h"
#include "UI/Controls/Foldout.h"
#include "UI/Controls/IntField.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/Slider.h"
#include "UI/Controls/TextField.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <numbers>
#include <string>
#include <vector>

namespace GameEngine::KimodoMotion
{
namespace
{

using Comp = Components::KimodoMotion;

bool& SectionExpanded(const std::string& fullKey, bool expandedByDefault)
{
    static FlatMap<std::string, bool> s_Flags;
    if (bool* found = s_Flags.Find(fullKey))
        return *found;
    return s_Flags.InsertOrAssign(fullKey, expandedByDefault);
}

Foldout* AddSection(UIElement* parent,
                    std::string_view prefix,
                    std::string_view key,
                    std::string_view title,
                    bool expandedByDefault)
{
    if (!parent)
        return nullptr;
    const std::string fullKey = std::string(prefix) + "/" + std::string(key);
    bool& expanded = SectionExpanded(fullKey, expandedByDefault);

    auto section = std::make_unique<Foldout>();
    Foldout* raw = section.get();
    raw->SetTitle(std::string(title));
    raw->AddClass("rp-foldout");
    raw->AddClass("inspector-component-section");
    if (key == "model-selection") raw->SetIconClass("km-sec-icon-model");
    else if (key == "examples") raw->SetIconClass("km-sec-icon-examples");
    else if (key == "generate") raw->SetIconClass("km-sec-icon-generate");
    else if (key == "model-parameters") raw->SetIconClass("km-sec-icon-params");
    else if (key == "post-processing") raw->SetIconClass("km-sec-icon-post");
    else if (key == "constraints") raw->SetIconClass("km-sec-icon-constraints");
    else if (key == "root-2d-options") raw->SetIconClass("km-sec-icon-root2d");
    else if (key == "playback-display") raw->SetIconClass("km-sec-icon-playback");
    else if (key == "save-load-export") raw->SetIconClass("km-sec-icon-save");
    else if (key == "diagnostics") raw->SetIconClass("km-sec-icon-diagnostics");
    if (UIElement* titleEl = InspectorDrag::FindChildByClass(raw->GetHeader(), "foldout-title"))
        titleEl->AddClass("inspector-component-section-title");
    raw->SetExpanded(expanded);
    raw->SetOnExpandedChanged([&expanded](Foldout&, bool nowExpanded) { expanded = nowExpanded; });
    parent->AddChild(std::move(section));
    return raw;
}

void AddFloatSlider(UIElement* parent,
                    const KimodoMotionUiCallbacks& cb,
                    const std::string& label,
                    float initial,
                    float minVal,
                    float maxVal,
                    float defaultVal,
                    const char* unit,
                    const char* tooltip,
                    std::function<void(Comp&, float)> setter,
                    bool regenerate,
                    bool rebuildOnCommit = false)
{
    const auto row = InspectorDrag::AddFloatSliderRow(
        parent, label, initial, minVal, maxVal,
        [cb, label, setter, regenerate](float v) {
            if (cb.Edit)
                cb.Edit("Change " + label, [setter, v](Comp& c) { setter(c, v); }, false, regenerate, false);
        },
        [cb, label, setter, regenerate, rebuildOnCommit](float v) {
            if (cb.Edit)
                cb.Edit("Change " + label, [setter, v](Comp& c) { setter(c, v); }, true, regenerate, rebuildOnCommit);
        },
        tooltip, unit);
    InspectorDrag::SetupLabelDragSlider(row.Label, row.Slider, nullptr, nullptr, defaultVal);
}

void AddIntSlider(UIElement* parent,
                  const KimodoMotionUiCallbacks& cb,
                  const std::string& label,
                  int initial,
                  int minVal,
                  int maxVal,
                  int defaultVal,
                  const char* tooltip,
                  std::function<void(Comp&, int)> setter,
                  bool regenerate,
                  bool rebuildOnCommit = false)
{
    const int safeMax = std::max(minVal, maxVal);
    const int clampedInit = std::clamp(initial, minVal, safeMax);
    const auto row = InspectorDrag::AddSliderWithIntValueRow(
        parent, label, clampedInit, minVal, safeMax, tooltip, /*showValueBubble=*/true);
    if (row.ValueField)
        row.ValueField->SetRange(minVal, safeMax);

    auto apply = [cb, label, setter, minVal, safeMax, regenerate, rebuildOnCommit](int rawVal, bool commit) {
        const int clamped = std::clamp(rawVal, minVal, safeMax);
        if (cb.Edit)
        {
            cb.Edit("Change " + label,
                    [setter, clamped](Comp& c) { setter(c, clamped); },
                    commit,
                    regenerate,
                    commit && rebuildOnCommit);
        }
    };

    if (row.Slider && row.ValueField)
    {
        Slider* slider = row.Slider;
        IntField* field = row.ValueField;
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
        field->SetOnValueChanged([slider, field, minVal, safeMax, apply](const int& typed) {
            const int clamped = std::clamp(typed, minVal, safeMax);
            slider->SetValueWithoutNotify(static_cast<float>(clamped));
            field->SetValueWithoutNotify(clamped);
            apply(clamped, true);
        });
    }
    InspectorDrag::SetupLabelDragSlider(row.Label, row.Slider, nullptr, nullptr, static_cast<float>(defaultVal));
}

std::string FormatModelSummary(const Comp& comp)
{
    return std::string(KimodoModelVersionToString(comp.ModelVersion)) + " | " +
           KimodoSkeletonProfileToString(comp.GetSkeletonProfile()) + " (" +
           KimodoDatasetToString(comp.Dataset) + ")";
}

std::string FormatConstraintOptionLabel(uint32 index, const KimodoStoredConstraint& c)
{
    std::string label = "#" + std::to_string(index + 1u) + " [" + FormatFixed(c.TimeSeconds, 2) + "s] ";
    switch (c.Kind)
    {
    case KimodoConstraintKind::RootWaypoint2D:
        label += "2D Root (" + FormatFixed(c.PosX, 2) + ", " + FormatFixed(c.PosZ, 2) + ")";
        break;
    case KimodoConstraintKind::DensePath2D:
        label += "Dense Path (" + FormatFixed(c.PosX, 2) + ", " + FormatFixed(c.PosZ, 2) + ")";
        break;
    case KimodoConstraintKind::EndEffector:
        label += std::string(KimodoEffectorSlotToString(c.Effector)) + " (" +
                 FormatFixed(c.PosX, 2) + ", " + FormatFixed(c.PosY, 2) + ", " + FormatFixed(c.PosZ, 2) + ")";
        break;
    case KimodoConstraintKind::FullBodyKeyframe:
        label += std::string("Full-Body ") +
                 KimodoMotionIntentToString(static_cast<KimodoMotionIntent>(
                     std::min<uint8>(c.PosePreset, static_cast<uint8>(KimodoMotionIntent::Balance))));
        break;
    }
    return label;
}

uint32 ComputeTotalFrameCount(const Comp& comp)
{
    const float duration = std::max(0.25f, std::isfinite(comp.DurationSeconds) ? comp.DurationSeconds : 4.0f);
    const float fps = std::clamp(std::isfinite(comp.ModelFps) ? comp.ModelFps : 30.0f, 15.0f, 60.0f);
    return std::max<uint32>(2u, static_cast<uint32>(std::round(duration * fps)) + 1u);
}

int ComputeCurrentFrameIndex(const Comp& comp, uint32 totalFrames)
{
    const float duration = std::max(1e-4f, std::isfinite(comp.DurationSeconds) ? comp.DurationSeconds : 4.0f);
    const float clampedTime = std::clamp(std::isfinite(comp.PlaybackTime) ? comp.PlaybackTime : 0.0f, 0.0f, duration);
    if (totalFrames <= 1u)
        return 0;
    return std::clamp(static_cast<int>(std::lround((clampedTime / duration) * static_cast<float>(totalFrames - 1u))),
                      0,
                      static_cast<int>(totalFrames - 1u));
}

void StepFrame(const KimodoMotionUiCallbacks& cb, int deltaFrames)
{
    if (!cb.Edit)
        return;
    cb.Edit(deltaFrames < 0 ? "Previous Frame" : "Next Frame",
            [deltaFrames](Comp& c) {
                const uint32 total = ComputeTotalFrameCount(c);
                const int cur = ComputeCurrentFrameIndex(c, total);
                const int maxFrame = static_cast<int>(total - 1u);
                int nextFrame = cur + deltaFrames;
                if (c.Looping && maxFrame > 0)
                {
                    if (nextFrame < 0) nextFrame = maxFrame;
                    else if (nextFrame > maxFrame) nextFrame = 0;
                }
                else
                {
                    nextFrame = std::clamp(nextFrame, 0, maxFrame);
                }
                const float fps = std::clamp(c.ModelFps, 15.0f, 60.0f);
                c.Playing = false;
                c.PlaybackTime = std::clamp(static_cast<float>(nextFrame) / fps, 0.0f, std::max(0.1f, c.DurationSeconds));
            },
            true,
            false,
            true);
}

} // namespace

void BuildKimodoMotionSections(UIElement* parent,
                               std::string_view sectionPrefix,
                               const Comp& comp,
                               const KimodoMotionUiCallbacks& cb,
                               KimodoMotionDiagnosticsRefs& outRefs)
{
    outRefs = KimodoMotionDiagnosticsRefs{};
    if (!parent)
        return;

    const float safeDuration = std::max(0.25f, std::isfinite(comp.DurationSeconds) ? comp.DurationSeconds : 4.0f);
    const uint32 totalFrames = ComputeTotalFrameCount(comp);
    const int curFrame = ComputeCurrentFrameIndex(comp, totalFrames);

    // 1. Model Selection
    if (Foldout* sec = AddSection(parent, sectionPrefix, "model-selection", "Model Selection", true))
    {
        UIElement* body = sec->GetContentContainer();
        InspectorDrag::AddToggleRow(
            body, "Enabled", comp.Enabled,
            [cb](bool v) {
                if (cb.Edit)
                    cb.Edit("Toggle Kimodo Motion", [v](Comp& c) { c.Enabled = v; }, true, false, false);
            },
            "Enable or disable two-stage kinematic motion synthesis on this entity.");

        const std::vector<Dropdown::Option> datasetOptions = {
            {"0", "Bones-SEED"},
            {"1", "Unitree G1"},
        };
        if (Dropdown* dd = InspectorUI::AddDropdownRow(
                body, "Training Dataset", datasetOptions, static_cast<int>(comp.Dataset),
                "Dataset profile pairing SOMA humanoids (Bones-SEED) or the 34-joint Unitree G1 robot."))
        {
            dd->SetOnValueChanged([cb](const std::string& val) {
                const auto dataset = (val == "1") ? KimodoDataset::UnitreeG1 : KimodoDataset::BonesSeed;
                if (cb.Edit)
                {
                    cb.Edit("Change Kimodo Dataset",
                            [dataset](Comp& c) {
                                c.Dataset = dataset;
                                if (dataset == KimodoDataset::UnitreeG1)
                                {
                                    c.SkeletonKind = KimodoSkeletonKind::G1;
                                    c.Core30Only = true;
                                }
                                else if (c.SkeletonKind == KimodoSkeletonKind::G1)
                                {
                                    c.SkeletonKind = KimodoSkeletonKind::Soma;
                                    c.Core30Only = true;
                                }
                            },
                            true, true, true);
                }
            });
        }

        const std::vector<Dropdown::Option> skelOptions = {
            {"0", "SOMA-77"},
            {"1", "SOMA-30 Core"},
            {"2", "G1-34"},
        };
        if (Dropdown* dd = InspectorUI::AddDropdownRow(
                body, "Skeleton", skelOptions, static_cast<int>(comp.GetSkeletonProfile()),
                "Target clean-room skeleton layout (SOMA-77 full, SOMA-30 Core, or G1-34 robot)."))
        {
            dd->SetOnValueChanged([cb](const std::string& val) {
                KimodoSkeletonProfile profile = KimodoSkeletonProfile::Soma30Core;
                if (val == "0") profile = KimodoSkeletonProfile::Soma77;
                else if (val == "2") profile = KimodoSkeletonProfile::G1_34;
                if (cb.Edit)
                {
                    cb.Edit("Change Kimodo Skeleton",
                            [profile](Comp& c) { c.SetSkeletonProfile(profile); },
                            true, true, true);
                }
            });
        }

        const std::vector<Dropdown::Option> versionOptions = {
            {"0", "Local Kinematic v1.0"},
            {"1", "Remote PyTorch Server"},
        };
        if (Dropdown* dd = InspectorUI::AddDropdownRow(
                body, "Model Version", versionOptions, static_cast<int>(comp.ModelVersion),
                "Run deterministic local two-stage kinematic synthesis or delegate to an external PyTorch server."))
        {
            dd->SetOnValueChanged([cb](const std::string& val) {
                const auto version = (val == "1")
                    ? KimodoModelVersion::RemotePyTorchServer
                    : KimodoModelVersion::LocalKinematicV1;
                if (cb.Edit)
                {
                    cb.Edit("Change Model Version",
                            [version](Comp& c) { c.ModelVersion = version; },
                            true, true, true);
                }
            });
        }

        if (TextField* endpointField = InspectorUI::AddTextRow(
                body, "External Endpoint", std::string(comp.GetEndpointView()),
                "Optional user-run remote PyTorch motion server URL. Leave empty for clean-room local synthesis."))
        {
            endpointField->SetPlaceholder("http://127.0.0.1:7860/generate (optional)");
            endpointField->SetOnValueChanged([cb](const std::string& val) {
                if (cb.Edit)
                    cb.Edit("Change External Endpoint", [val](Comp& c) { c.SetEndpoint(val); }, true, true, false);
            });
        }

        outRefs.ModelSummary = InspectorUI::AddReadoutRow(
            body, "Active Model", nullptr, FormatModelSummary(comp), nullptr);

        InspectorUI::AddActionRowButtons(body, "km-model-actions-row", {
            {"Load Model", "Apply dataset, skeleton, and backend selection and resynthesize.", [cb] {
                if (cb.OnGenerate)
                    cb.OnGenerate("Applied model selection and synthesized clip.");
            }},
        });
    }

    // 2. Examples Library
    if (Foldout* sec = AddSection(parent, sectionPrefix, "examples", "Examples", true))
    {
        UIElement* body = sec->GetContentContainer();
        const auto& examples = GetKimodoExamples();
        std::vector<Dropdown::Option> exampleOptions;
        exampleOptions.reserve(examples.size());
        for (size_t i = 0u; i < examples.size(); ++i)
            exampleOptions.push_back({std::to_string(i), examples[i].Name});

        const int selectedEx = std::clamp(
            static_cast<int>(comp.ActiveExampleIndex), 0, static_cast<int>(examples.size()) - 1);
        if (Dropdown* dd = InspectorUI::AddDropdownRow(
                body, "Example", exampleOptions, selectedEx,
                "Curated presets bundling prompt, duration, waypoints, and end-effector constraints."))
        {
            dd->SetOnValueChanged([cb](const std::string& val) {
                int idx = 0;
                try { idx = std::stoi(val); } catch (...) { idx = 0; }
                const uint8 clamped = static_cast<uint8>(std::clamp(idx, 0, static_cast<int>(GetKimodoExamples().size()) - 1));
                if (cb.Edit)
                    cb.Edit("Select Example Preset", [clamped](Comp& c) { c.ActiveExampleIndex = clamped; }, true, false, false);
            });
        }

        InspectorUI::AddActionRowButtons(body, "km-examples-actions-row", {
            {"Load Example", "Load the selected example prompt, duration, waypoints, and constraints.", [cb] {
                if (!cb.Edit)
                    return;
                uint8 exIdx = 0u;
                Comp current{};
                if (cb.Read && cb.Read(current))
                    exIdx = current.ActiveExampleIndex;
                cb.Edit("Load Kimodo Example",
                        [exIdx](Comp& c) { ApplyKimodoExampleToComponent(exIdx, c); },
                        true, true, true);
                if (cb.OnStatus && exIdx < GetKimodoExamples().size())
                    cb.OnStatus(std::string("Loaded example: ") + GetKimodoExamples()[exIdx].Name);
            }},
        });
    }

    // 3. Generate
    if (Foldout* sec = AddSection(parent, sectionPrefix, "generate", "Generate", true))
    {
        UIElement* body = sec->GetContentContainer();
        if (TextField* promptField = InspectorUI::AddTextRow(
                body, "Motion Prompt", std::string(comp.GetPromptView()),
                "Natural-language keywords: walk, run, turn, reach, wave, crouch, pick up, balance."))
        {
            promptField->SetPlaceholder("walk, run, turn left, reach, wave, crouch, pick up");
            promptField->SetOnValueChanged([cb](const std::string& val) {
                if (cb.Edit)
                    cb.Edit("Change Motion Prompt", [val](Comp& c) { c.SetPrompt(val); }, true, true, false);
            });
        }

        AddFloatSlider(body, cb, "Duration", safeDuration, 0.5f, 12.0f, 4.0f, "s",
                       "Total clip duration in seconds.",
                       [](Comp& c, float v) { c.DurationSeconds = v; }, true, true);
        AddFloatSlider(body, cb, "Target Speed", comp.TargetSpeedMps, 0.0f, 5.0f, 1.35f, "m/s",
                       "Preferred locomotion speed along the Stage-1 trajectory.",
                       [](Comp& c, float v) { c.TargetSpeedMps = v; }, true);

        const int numSamples = std::clamp(static_cast<int>(comp.NumSamples), 1, 8);
        const int activeSample1Based = std::clamp(static_cast<int>(comp.ActiveSampleIndex) + 1, 1, numSamples);
        AddIntSlider(body, cb, "Num Samples", numSamples, 1, 8, 1,
                     "Number of deterministic motion variations generated from Seed.",
                     [](Comp& c, int v) {
                         c.NumSamples = static_cast<uint32>(std::clamp(v, 1, 8));
                         if (c.ActiveSampleIndex >= c.NumSamples)
                             c.ActiveSampleIndex = c.NumSamples - 1u;
                     },
                     true, true);
        AddIntSlider(body, cb, "Active Sample", activeSample1Based, 1, numSamples, 1,
                     "Select which deterministic variation (1..Num Samples) drives the rig.",
                     [](Comp& c, int v) {
                         const int maxS = std::clamp(static_cast<int>(c.NumSamples), 1, 8);
                         c.ActiveSampleIndex = static_cast<uint32>(std::clamp(v, 1, maxS) - 1);
                     },
                     true);

        InspectorDrag::AddToggleRow(
            body, "SOMA Layer Skin", comp.UseSomaLayerSkin,
            [cb](bool v) {
                if (cb.Edit)
                    cb.Edit("Toggle SOMA Layer Skin", [v](Comp& c) { c.UseSomaLayerSkin = v; }, true, true, false);
            },
            "Request SOMA layered skinning representation when exporting or calling a remote server.");

        InspectorUI::AddActionRowButtons(body, "km-generate-actions-row", {
            {"Generate", "Synthesize Stage-1 root trajectory and Stage-2 full-body motion.", [cb] {
                if (cb.OnGenerate)
                    cb.OnGenerate("Synthesized two-stage kinematic motion clip.");
            }},
            {"Next Sample", "Cycle to the next deterministic sample variation.", [cb] {
                if (!cb.Edit)
                    return;
                cb.Edit("Next Motion Sample",
                        [](Comp& c) {
                            const uint32 n = std::clamp(c.NumSamples, 1u, 8u);
                            if (n == 1u)
                                ++c.Seed;
                            else
                                c.ActiveSampleIndex = (c.ActiveSampleIndex + 1u) % n;
                        },
                        true, true, true);
            }},
        });
    }

    // 4. Model Parameters (collapsed by default, matching upstream Viser)
    if (Foldout* sec = AddSection(parent, sectionPrefix, "model-parameters", "Model Parameters", false))
    {
        UIElement* body = sec->GetContentContainer();
        if (IntField* seedField = InspectorDrag::AddIntRowWithDrag(
                body, "Seed", static_cast<int>(comp.Seed),
                [cb](int v) {
                    if (cb.Edit)
                        cb.Edit("Change Seed", [v](Comp& c) { c.Seed = static_cast<uint32>(std::max(0, v)); }, false, true, false);
                },
                [cb](int v) {
                    if (cb.Edit)
                        cb.Edit("Change Seed", [v](Comp& c) { c.Seed = static_cast<uint32>(std::max(0, v)); }, true, true, false);
                },
                42,
                "Deterministic RNG seed controlling motion sample variation."))
        {
            seedField->SetRange(0, 999999);
        }

        AddIntSlider(body, cb, "Denoising Steps", static_cast<int>(comp.DiffusionSteps), 10, 100, 50,
                     "Number of denoising / temporal polish iterations (10..100).",
                     [](Comp& c, int v) { c.DiffusionSteps = static_cast<uint32>(std::clamp(v, 10, 100)); }, true);

        InspectorDrag::AddToggleRow(
            body, "Enable CFG", comp.UseCfg,
            [cb](bool v) {
                if (cb.Edit)
                    cb.Edit("Toggle Classifier-Free Guidance", [v](Comp& c) { c.UseCfg = v; }, true, true, false);
            },
            "Enable classifier-free guidance weights for text expressiveness and constraint adherence.");

        AddFloatSlider(body, cb, "Text Weight", comp.CfgTextWeight, 0.0f, 10.0f, 2.0f, nullptr,
                       "Classifier-free guidance scale for motion prompt expressiveness (0..10).",
                       [](Comp& c, float v) { c.CfgTextWeight = std::clamp(v, 0.0f, 10.0f); }, true);

        AddFloatSlider(body, cb, "Constraint Weight", comp.CfgConstraintWeight, 0.0f, 10.0f, 2.0f, nullptr,
                       "Classifier-free guidance scale for waypoint and pose constraint adherence (0..10).",
                       [](Comp& c, float v) { c.CfgConstraintWeight = std::clamp(v, 0.0f, 10.0f); }, true);

        AddIntSlider(body, cb, "Transition Frames", static_cast<int>(comp.NumTransitionFrames), 1, 30, 5,
                     "Number of transition blending frames around keyframes and constraints (1..30).",
                     [](Comp& c, int v) { c.NumTransitionFrames = static_cast<uint32>(std::clamp(v, 1, 30)); }, true);

        InspectorUI::AddActionRowButtons(body, "km-seed-actions-row", {
            {"Randomize Seed", "Advance the deterministic seed to explore a new variation.", [cb] {
                if (!cb.Edit)
                    return;
                cb.Edit("Randomize Seed",
                        [](Comp& c) {
                            const uint64 h = Hashing::HashCombine(Hashing::kFnv1a64OffsetBasis, static_cast<uint64>(c.Seed) + 137u);
                            c.Seed = static_cast<uint32>(h % 100000u);
                        },
                        true, true, true);
            }},
        });
    }

    // 5. Post Processing (collapsed by default, matching upstream Viser)
    if (Foldout* sec = AddSection(parent, sectionPrefix, "post-processing", "Post Processing", false))
    {
        UIElement* body = sec->GetContentContainer();
        InspectorDrag::AddToggleRow(
            body, "Foot Contact Lock", comp.FootLockEnabled,
            [cb](bool v) {
                if (cb.Edit)
                    cb.Edit("Toggle Foot Contact Lock", [v](Comp& c) { c.FootLockEnabled = v; }, true, true, false);
            },
            "Lock planted stance feet using analytical two-bone leg IK to suppress foot skating.");

        AddFloatSlider(body, cb, "Root Margin", comp.RootMargin, 0.0f, 0.5f, 0.04f, "m",
                       "Tolerance margin (meters) for root pinning; lower values pin closer to target.",
                       [](Comp& c, float v) { c.RootMargin = std::clamp(v, 0.0f, 0.5f); }, true);

        InspectorDrag::AddToggleRow(
            body, "Real Robot Rotations", comp.RealRobotRotations,
            [cb](bool v) {
                if (cb.Edit)
                    cb.Edit("Toggle Real Robot Rotations", [v](Comp& c) { c.RealRobotRotations = v; }, true, true, false);
            },
            "Clamp joint rotations to physical Unitree G1 1-DoF actuator limits.");

        InspectorDrag::AddToggleRow(
            body, "Apply Root Motion", comp.ApplyRootMotion,
            [cb](bool v) {
                if (cb.Edit)
                    cb.Edit("Toggle Root Motion", [v](Comp& c) { c.ApplyRootMotion = v; }, true, false, false);
            },
            "Drive the entity Transform along the synthesized Stage-1 root trajectory.");

        InspectorDrag::AddToggleRow(
            body, "Drive Child Rig", comp.DriveChildTransforms,
            [cb](bool v) {
                if (cb.Edit)
                    cb.Edit("Toggle Child Rig", [v](Comp& c) { c.DriveChildTransforms = v; }, true, false, false);
            },
            "Mirror canonical joint rotations onto articulated child bone Transforms.");
    }

    // 6. Constraints (with Root 2D Options & active constraint list)
    if (Foldout* sec = AddSection(parent, sectionPrefix, "constraints", "Constraints", false))
    {
        UIElement* body = sec->GetContentContainer();

        const std::vector<Dropdown::Option> spaceOptions = {
            {"0", "World"},
            {"1", "Local"},
        };
        if (Dropdown* dd = InspectorUI::AddDropdownRow(
                body, "Gizmo Space", spaceOptions, static_cast<int>(comp.GizmoSpace),
                "Coordinate space used when authoring and visualizing constraints."))
        {
            dd->SetOnValueChanged([cb](const std::string& val) {
                const auto space = (val == "0") ? KimodoGizmoSpace::World : KimodoGizmoSpace::Local;
                if (cb.Edit)
                    cb.Edit("Change Gizmo Space", [space](Comp& c) { c.GizmoSpace = space; }, true, false, false);
            });
        }

        InspectorDrag::AddToggleRow(
            body, "Show Only Current", comp.ShowOnlyCurrentConstraint,
            [cb](bool v) {
                if (cb.Edit)
                    cb.Edit("Toggle Show Only Current Constraint", [v](Comp& c) { c.ShowOnlyCurrentConstraint = v; }, true, false, false);
            },
            "Show only Scene View constraint overlays near the current playback frame.");

        const std::vector<Dropdown::Option> kindOptions = {
            {"0", "2D Root Waypoint"},
            {"1", "2D Dense Path"},
            {"2", "End-Effector"},
            {"3", "Full-Body Keyframe"},
        };
        if (Dropdown* dd = InspectorUI::AddDropdownRow(
                body, "Constraint Type", kindOptions, static_cast<int>(comp.DraftConstraint.Kind),
                "Type of constraint to add or update at the target timestamp."))
        {
            dd->SetOnValueChanged([cb](const std::string& val) {
                int raw = 0;
                try { raw = std::stoi(val); } catch (...) { raw = 0; }
                const auto kind = static_cast<KimodoConstraintKind>(std::clamp(raw, 0, 3));
                if (cb.Edit)
                {
                    cb.Edit("Change Constraint Type",
                            [kind](Comp& c) { c.DraftConstraint.Kind = kind; },
                            true, false, true);
                }
            });
        }

        if (comp.DraftConstraint.Kind == KimodoConstraintKind::EndEffector)
        {
            const std::vector<Dropdown::Option> effOptions = {
                {"0", "Right Hand"},
                {"1", "Left Hand"},
                {"2", "Right Foot"},
                {"3", "Left Foot"},
            };
            if (Dropdown* dd = InspectorUI::AddDropdownRow(
                    body, "Effector Joint", effOptions, static_cast<int>(comp.DraftConstraint.Effector),
                    "Hand or foot effector targeted by analytical two-bone IK."))
            {
                dd->SetOnValueChanged([cb](const std::string& val) {
                    int raw = 0;
                    try { raw = std::stoi(val); } catch (...) { raw = 0; }
                    const auto slot = static_cast<KimodoEffectorSlot>(std::clamp(raw, 0, 3));
                    if (cb.Edit)
                        cb.Edit("Change Effector Joint", [slot](Comp& c) { c.DraftConstraint.Effector = slot; }, true, false, false);
                });
            }
        }

        if (comp.DraftConstraint.Kind == KimodoConstraintKind::FullBodyKeyframe)
        {
            const std::vector<Dropdown::Option> poseOptions = {
                {"0", "Idle"},
                {"1", "Walk"},
                {"2", "Run"},
                {"3", "Turn"},
                {"4", "Reach"},
                {"5", "Wave"},
                {"6", "Crouch"},
                {"7", "PickUp"},
                {"8", "Balance"},
            };
            const int curPreset = std::clamp(static_cast<int>(comp.DraftConstraint.PosePreset), 0, 8);
            if (Dropdown* dd = InspectorUI::AddDropdownRow(
                    body, "Keyframe Pose", poseOptions, curPreset,
                    "Full-body pose blended into Stage-2 synthesis at the constraint timestamp."))
            {
                dd->SetOnValueChanged([cb](const std::string& val) {
                    int raw = 0;
                    try { raw = std::stoi(val); } catch (...) { raw = 0; }
                    const uint8 preset = static_cast<uint8>(std::clamp(raw, 0, 8));
                    if (cb.Edit)
                        cb.Edit("Change Keyframe Pose", [preset](Comp& c) { c.DraftConstraint.PosePreset = preset; }, true, false, false);
                });
            }
        }

        AddFloatSlider(body, cb, "Constraint Time",
                       std::clamp(comp.DraftConstraint.TimeSeconds, 0.0f, safeDuration),
                       0.0f, safeDuration, safeDuration * 0.5f, "s",
                       "Timestamp along the motion clip where this constraint applies.",
                       [](Comp& c, float v) { c.DraftConstraint.TimeSeconds = v; }, false);
        AddFloatSlider(body, cb, "Target X", comp.DraftConstraint.PosX, -8.0f, 8.0f, 0.0f, "m",
                       "Constraint X coordinate in meters.",
                       [](Comp& c, float v) { c.DraftConstraint.PosX = v; }, false);
        if (comp.DraftConstraint.Kind == KimodoConstraintKind::EndEffector)
        {
            AddFloatSlider(body, cb, "Target Y", comp.DraftConstraint.PosY, 0.0f, 2.5f, 1.28f, "m",
                           "End-effector height (Y) in meters.",
                           [](Comp& c, float v) { c.DraftConstraint.PosY = v; }, false);
        }
        AddFloatSlider(body, cb, "Target Z", comp.DraftConstraint.PosZ, -8.0f, 8.0f, 1.5f, "m",
                       "Constraint Z coordinate in meters.",
                       [](Comp& c, float v) { c.DraftConstraint.PosZ = v; }, false);

        if (comp.DraftConstraint.Kind == KimodoConstraintKind::RootWaypoint2D ||
            comp.DraftConstraint.Kind == KimodoConstraintKind::FullBodyKeyframe)
        {
            InspectorDrag::AddToggleRow(
                body, "Lock Heading", comp.DraftConstraint.HasHeading != 0u,
                [cb](bool v) {
                    if (cb.Edit)
                        cb.Edit("Toggle Constraint Heading", [v](Comp& c) { c.DraftConstraint.HasHeading = v ? 1u : 0u; }, true, false, false);
                },
                "Pin root facing orientation at this waypoint or keyframe.");
            AddFloatSlider(body, cb, "Heading", comp.DraftConstraint.HeadingDeg, -180.0f, 180.0f, 0.0f, "deg",
                           "Target facing heading in degrees.",
                           [](Comp& c, float v) { c.DraftConstraint.HeadingDeg = v; }, false);
        }

        AddFloatSlider(body, cb, "Weight", comp.DraftConstraint.Weight, 0.0f, 1.0f, 1.0f, nullptr,
                       "Blend weight for this constraint (0..1).",
                       [](Comp& c, float v) { c.DraftConstraint.Weight = std::clamp(v, 0.0f, 1.0f); }, false);

        InspectorUI::AddActionRowButtons(body, "km-constraint-edit-row", {
            {"Add / Update Constraint", "Add or update a constraint at Constraint Time.", [cb] {
                if (!cb.Edit)
                    return;
                cb.Edit("Add / Update Constraint",
                        [](Comp& c) { CommitDraftConstraint(c); },
                        true, true, true);
                if (cb.OnStatus)
                    cb.OnStatus("Committed constraint and updated motion clip.");
            }},
            {"Snap To Constraint", "Jump timeline to the nearest constraint and load its values.", [cb] {
                if (!cb.Edit)
                    return;
                cb.Edit("Snap To Constraint",
                        [](Comp& c) { SnapComponentToNearestConstraint(c); },
                        true, false, true);
            }},
        });

        InspectorUI::AddActionRowButtons(body, "km-constraint-reset-row", {
            {"Reset Constraint", "Remove the constraint at the current frame or selection.", [cb] {
                if (!cb.Edit)
                    return;
                cb.Edit("Reset Constraint",
                        [](Comp& c) { ResetConstraintAtCurrentTime(c); },
                        true, true, true);
            }},
            {"Clear All Constraints", "Remove all authored constraints from this entity.", [cb] {
                if (!cb.Edit)
                    return;
                cb.Edit("Clear All Constraints",
                        [](Comp& c) { c.ClearAllConstraints(); },
                        true, true, true);
                if (cb.OnStatus)
                    cb.OnStatus("Cleared all authored constraints.");
            }},
        });

        // Nested Root 2D Options sub-foldout (matching upstream Viser folder)
        if (Foldout* root2dSec = AddSection(body, sectionPrefix, "root-2d-options", "Root 2D Options", true))
        {
            UIElement* rBody = root2dSec->GetContentContainer();
            InspectorDrag::AddToggleRow(
                rBody, "Make Smooth Dense Path", comp.DensePath,
                [cb](bool v) {
                    if (cb.Edit)
                        cb.Edit("Toggle Dense Path", [v](Comp& c) { c.DensePath = v; }, true, true, false);
                },
                "Densify sparse 2D root waypoints into a smooth Catmull-Rom corridor.");
            AddFloatSlider(rBody, cb, "Waypoint End X", comp.WaypointEndX, -8.0f, 8.0f, 0.0f, "m",
                           "Fallback ground-plane X endpoint when no explicit waypoints are authored.",
                           [](Comp& c, float v) { c.WaypointEndX = v; }, true);
            AddFloatSlider(rBody, cb, "Waypoint End Z", comp.WaypointEndZ, -8.0f, 8.0f, 2.4f, "m",
                           "Fallback ground-plane Z endpoint when no explicit waypoints are authored.",
                           [](Comp& c, float v) { c.WaypointEndZ = v; }, true);
            InspectorDrag::AddToggleRow(
                rBody, "Quick Right-Hand IK", comp.UseHandConstraint,
                [cb](bool v) {
                    if (cb.Edit)
                        cb.Edit("Toggle Quick Hand IK", [v](Comp& c) { c.UseHandConstraint = v; }, true, true, true);
                },
                "Enable an always-on right-hand analytical two-bone IK target.");
            if (comp.UseHandConstraint)
            {
                AddFloatSlider(rBody, cb, "Hand Target X", comp.HandTargetX, -1.5f, 1.5f, 0.35f, "m", nullptr,
                               [](Comp& c, float v) { c.HandTargetX = v; }, true);
                AddFloatSlider(rBody, cb, "Hand Target Y", comp.HandTargetY, 0.2f, 2.2f, 1.28f, "m", nullptr,
                               [](Comp& c, float v) { c.HandTargetY = v; }, true);
                AddFloatSlider(rBody, cb, "Hand Target Z", comp.HandTargetZ, -1.5f, 1.5f, 0.42f, "m", nullptr,
                               [](Comp& c, float v) { c.HandTargetZ = v; }, true);
            }
        }

        // Active constraint list selector
        const uint32 count = std::min(comp.ConstraintCount, kMaxKimodoConstraints);
        if (count > 0u)
        {
            std::vector<Dropdown::Option> listOptions;
            listOptions.reserve(count);
            for (uint32 i = 0u; i < count; ++i)
                listOptions.push_back({std::to_string(i), FormatConstraintOptionLabel(i, comp.Constraints[i])});
            const int activeIdx = std::clamp(static_cast<int>(comp.ActiveConstraintIndex), 0, static_cast<int>(count) - 1);
            if (Dropdown* dd = InspectorUI::AddDropdownRow(
                    body, "Active Constraints", listOptions, activeIdx,
                    "Select an authored constraint to inspect, edit, or remove."))
            {
                dd->SetOnValueChanged([cb](const std::string& val) {
                    int idx = 0;
                    try { idx = std::stoi(val); } catch (...) { idx = 0; }
                    if (cb.Edit)
                    {
                        cb.Edit("Select Constraint",
                                [idx](Comp& c) { PopulateDraftFromConstraint(c, static_cast<uint32>(std::max(0, idx))); },
                                true, false, true);
                    }
                });
            }
            InspectorUI::AddActionRowButtons(body, "km-constraint-remove-row", {
                {"Remove Selected", "Delete the currently selected constraint entry.", [cb] {
                    if (!cb.Edit)
                        return;
                    cb.Edit("Remove Constraint",
                            [](Comp& c) {
                                c.RemoveConstraintAt(c.ActiveConstraintIndex);
                                if (c.ConstraintCount > 0u)
                                    PopulateDraftFromConstraint(c, std::min(c.ActiveConstraintIndex, c.ConstraintCount - 1u));
                            },
                            true, true, true);
                }},
            });
        }
        else
        {
            InspectorUI::AddReadoutRow(body, "Active Constraints", nullptr, "None (using quick endpoint)", nullptr);
        }

        // Constraints JSON Save / Load
        if (TextField* cFileField = InspectorUI::AddTextRow(
                body, "Constraints File", std::string(comp.GetConstraintsIoNameView()),
                "File stem saved/loaded as JSON under Assets/Exports/KimodoMotion/."))
        {
            cFileField->SetPlaceholder("kimodo_constraints");
            cFileField->SetOnValueChanged([cb](const std::string& val) {
                if (cb.Edit)
                    cb.Edit("Change Constraints File", [val](Comp& c) { c.SetConstraintsIoName(val); }, true, false, false);
            });
        }
        InspectorUI::AddActionRowButtons(body, "km-constraints-io-row", {
            {"Save Constraints JSON", "Write active constraints to JSON under Assets/Exports/KimodoMotion/.", [cb] {
                if (cb.OnConstraintsIo)
                    cb.OnConstraintsIo(false);
            }},
            {"Load Constraints JSON", "Load constraints JSON from Assets/Exports/KimodoMotion/.", [cb] {
                if (cb.OnConstraintsIo)
                    cb.OnConstraintsIo(true);
            }},
        });
    }

    // 7. Playback & Display
    if (Foldout* sec = AddSection(parent, sectionPrefix, "playback-display", "Playback & Display", true))
    {
        UIElement* body = sec->GetContentContainer();
        InspectorUI::AddActionRowButtons(body, "km-transport-row", {
            {"Prev Frame", "Step backward one frame.", [cb] { StepFrame(cb, -1); }},
            {comp.Playing ? "Pause" : "Play", "Toggle live preview playback.", [cb] {
                if (cb.Edit)
                    cb.Edit("Toggle Playback", [](Comp& c) { c.Playing = !c.Playing; }, true, false, true);
            }},
            {"Next Frame", "Step forward one frame.", [cb] { StepFrame(cb, 1); }},
        });

        InspectorDrag::AddToggleRow(
            body, "Playing", comp.Playing,
            [cb](bool v) {
                if (cb.Edit)
                    cb.Edit("Toggle Playing", [v](Comp& c) { c.Playing = v; }, true, false, true);
            });
        InspectorDrag::AddToggleRow(
            body, "Looping", comp.Looping,
            [cb](bool v) {
                if (cb.Edit)
                    cb.Edit("Toggle Looping", [v](Comp& c) { c.Looping = v; }, true, false, false);
            });

        AddIntSlider(body, cb, "Model FPS", static_cast<int>(std::lround(std::clamp(comp.ModelFps, 15.0f, 60.0f))),
                     15, 60, 30,
                     "Synthesis and playback frame rate (15..60 fps, default 30).",
                     [](Comp& c, int v) { c.ModelFps = static_cast<float>(std::clamp(v, 15, 60)); }, true, true);

        AddFloatSlider(body, cb, "Playback Speed", comp.PlaybackSpeed, 0.1f, 3.0f, 1.0f, "x",
                       "Playback rate multiplier.",
                       [](Comp& c, float v) { c.PlaybackSpeed = v; }, false);

        const int maxFrame = static_cast<int>(std::max<uint32>(1u, totalFrames - 1u));
        AddIntSlider(body, cb, "Timeline Frame", curFrame, 0, maxFrame, 0,
                     "Scrub to an exact clip frame index.",
                     [](Comp& c, int frameIdx) {
                         const float fps = std::clamp(c.ModelFps, 15.0f, 60.0f);
                         c.Playing = false;
                         c.PlaybackTime = std::clamp(static_cast<float>(frameIdx) / fps, 0.0f, std::max(0.1f, c.DurationSeconds));
                     },
                     false);

        AddFloatSlider(body, cb, "Scrub Time", std::clamp(comp.PlaybackTime, 0.0f, safeDuration),
                       0.0f, safeDuration, 0.0f, "s",
                       "Scrub playback position along the synthesized clip in seconds.",
                       [](Comp& c, float v) {
                           c.Playing = false;
                           c.PlaybackTime = std::clamp(v, 0.0f, std::max(0.1f, c.DurationSeconds));
                       },
                       false);

        InspectorDrag::AddToggleRow(
            body, "Show Skeleton", comp.ShowSkeleton,
            [cb](bool v) {
                if (cb.Edit)
                    cb.Edit("Toggle Show Skeleton", [v](Comp& c) { c.ShowSkeleton = v; }, true, false, false);
            },
            "Draw the full SOMA/G1 skeleton stick rig gizmo in the Scene View.");

        InspectorDrag::AddToggleRow(
            body, "Show Foot Contacts", comp.ShowFootContacts,
            [cb](bool v) {
                if (cb.Edit)
                    cb.Edit("Toggle Show Foot Contacts", [v](Comp& c) { c.ShowFootContacts = v; }, true, false, false);
            },
            "Draw ground foot-contact lock rings in the Scene View (green = locked, amber = swing).");

        InspectorDrag::AddToggleRow(
            body, "Show Skinned Mesh", comp.ShowSkinnedMesh,
            [cb](bool v) {
                if (cb.Edit)
                    cb.Edit("Toggle Show Skinned Mesh", [v](Comp& c) { c.ShowSkinnedMesh = v; }, true, false, false);
            },
            "Show or hide the articulated character mesh renderers under this entity.");

        AddFloatSlider(body, cb, "Mesh Opacity", comp.SkinnedMeshOpacity, 0.0f, 1.0f, 1.0f, nullptr,
                       "Desired character mesh opacity (0..1).",
                       [](Comp& c, float v) { c.SkinnedMeshOpacity = std::clamp(v, 0.0f, 1.0f); }, false);
    }

    // 8. Save / Load & Export
    if (Foldout* sec = AddSection(parent, sectionPrefix, "save-load-export", "Save / Load & Export", false))
    {
        UIElement* body = sec->GetContentContainer();
        if (TextField* motionFileField = InspectorUI::AddTextRow(
                body, "Motion File", std::string(comp.GetMotionIoNameView()),
                "File stem saved/loaded under Assets/Exports/KimodoMotion/."))
        {
            motionFileField->SetPlaceholder("kimodo_motion");
            motionFileField->SetOnValueChanged([cb](const std::string& val) {
                if (cb.Edit)
                    cb.Edit("Change Motion File", [val](Comp& c) { c.SetMotionIoName(val); }, true, false, false);
            });
        }

        const std::vector<Dropdown::Option> fmtOptions = {
            {"0", "BVH"},
            {"1", "JSON"},
        };
        if (Dropdown* dd = InspectorUI::AddDropdownRow(
                body, "Format", fmtOptions, static_cast<int>(comp.ExportFormat),
                "Motion file serialization format for Save / Load Motion."))
        {
            dd->SetOnValueChanged([cb](const std::string& val) {
                const auto fmt = (val == "1") ? KimodoMotionExportFormat::Json : KimodoMotionExportFormat::Bvh;
                if (cb.Edit)
                    cb.Edit("Change Motion Export Format", [fmt](Comp& c) { c.ExportFormat = fmt; }, true, false, false);
            });
        }

        InspectorDrag::AddToggleRow(
            body, "Standard T-Pose BVH", comp.StandardTPoseBvh,
            [cb](bool v) {
                if (cb.Edit)
                    cb.Edit("Toggle Standard T-Pose BVH", [v](Comp& c) { c.StandardTPoseBvh = v; }, true, false, false);
            },
            "Normalize rest arm offsets onto the horizontal T-pose axis during BVH export.");

        InspectorUI::AddActionRowButtons(body, "km-motion-io-row", {
            {"Save Motion", "Save synthesized clip as BVH or JSON under Assets/Exports/KimodoMotion/.", [cb] {
                if (cb.OnMotionIo)
                    cb.OnMotionIo(false);
            }},
            {"Load Motion", "Load a saved BVH or JSON clip from Assets/Exports/KimodoMotion/.", [cb] {
                if (cb.OnMotionIo)
                    cb.OnMotionIo(true);
            }},
            {"Export BVH", "Write a BVH file directly to Assets/Exports/KimodoMotion/.", [cb] {
                if (cb.OnExportBvh)
                    cb.OnExportBvh();
            }},
        });
    }

    // 9. Synthesized Diagnostics
    if (Foldout* sec = AddSection(parent, sectionPrefix, "diagnostics", "Synthesized Diagnostics", true))
    {
        UIElement* body = sec->GetContentContainer();
        outRefs.Intent = InspectorUI::AddReadoutRow(body, "Parsed Intent", nullptr, "Walk", nullptr);
        outRefs.SampleInfo = InspectorUI::AddReadoutRow(body, "Sample / Seed", nullptr, "1 / 1 (Seed 42)", nullptr);
        outRefs.FrameInfo = InspectorUI::AddReadoutRow(body, "Timeline Frame", nullptr, "0 / 121 @ 30 fps", nullptr);
        outRefs.Root = InspectorUI::AddReadoutRow(body, "Root / Heading", nullptr, "0.00, 0.00, 0.00 (0.0 deg)", nullptr);
        outRefs.Contacts = InspectorUI::AddReadoutRow(body, "Contacts (L / R)", nullptr, "Locked / Locked", nullptr);
        outRefs.ConstraintsSummary = InspectorUI::AddReadoutRow(body, "Constraints", nullptr, "0 active (Local)", nullptr);
        outRefs.Status = InspectorUI::AddReadoutRow(body, "Status", nullptr, "Ready", nullptr);
    }
}

void UpdateKimodoDiagnosticsLabels(const Comp& comp,
                                   const KimodoMotionClip* clip,
                                   const KimodoMotionDiagnosticsRefs& refs,
                                   const std::string* statusOverride)
{
    if (refs.ModelSummary)
        refs.ModelSummary->SetText(FormatModelSummary(comp));

    KimodoMotionIntent intent = static_cast<KimodoMotionIntent>(comp.ActiveIntent);
    float rootX = comp.ActiveRootX;
    float rootY = comp.ActiveRootY;
    float rootZ = comp.ActiveRootZ;
    float headingDeg = comp.ActiveHeadingDeg;
    bool leftLocked = (comp.LeftFootLocked != 0u);
    bool rightLocked = (comp.RightFootLocked != 0u);
    uint32 totalFrames = (comp.TotalFrameCount > 0u) ? comp.TotalFrameCount : ComputeTotalFrameCount(comp);
    int frameIdx = (comp.TotalFrameCount > 0u) ? static_cast<int>(comp.ActiveFrameIndex) : ComputeCurrentFrameIndex(comp, totalFrames);
    float fps = std::clamp(comp.ModelFps, 15.0f, 60.0f);

    if (clip && !clip->Frames.empty())
    {
        intent = clip->Intent;
        totalFrames = static_cast<uint32>(clip->Frames.size());
        fps = clip->Fps;
        Animation::CanonicalHumanoidPose pose;
        KimodoTrajectorySample root;
        if (SampleKimodoClip(*clip, comp.PlaybackTime, comp.Looping, pose, root))
        {
            rootX = root.RootX;
            rootY = root.RootY;
            rootZ = root.RootZ;
            headingDeg = root.HeadingRadians * (180.0f / std::numbers::pi_v<float>);
            leftLocked = root.LeftFootContact;
            rightLocked = root.RightFootContact;
            const float dur = std::max(1e-4f, clip->DurationSeconds);
            frameIdx = (totalFrames > 1u)
                ? std::clamp(static_cast<int>(std::lround((root.TimeSeconds / dur) * static_cast<float>(totalFrames - 1u))),
                             0,
                             static_cast<int>(totalFrames - 1u))
                : 0;
        }
    }

    if (refs.Intent)
        refs.Intent->SetText(KimodoMotionIntentToString(intent));
    if (refs.SampleInfo)
    {
        const uint32 numSamples = std::clamp(comp.NumSamples, 1u, 8u);
        const uint32 activeSample = std::min(comp.ActiveSampleIndex, numSamples - 1u) + 1u;
        refs.SampleInfo->SetText(
            std::to_string(activeSample) + " / " + std::to_string(numSamples) +
            " (Seed " + std::to_string(comp.Seed) + ")");
    }
    if (refs.FrameInfo)
    {
        refs.FrameInfo->SetText(
            std::to_string(frameIdx) + " / " + std::to_string(totalFrames) +
            " @ " + FormatFixed(fps, 0) + " fps");
    }
    if (refs.Root)
    {
        refs.Root->SetText(
            FormatFixed(rootX, 2) + ", " +
            FormatFixed(rootY, 2) + ", " +
            FormatFixed(rootZ, 2) + " (" +
            FormatFixed(headingDeg, 1) + " deg)");
    }
    if (refs.Contacts)
    {
        refs.Contacts->SetText(
            std::string(leftLocked ? "Locked" : "Swing") + " / " +
            std::string(rightLocked ? "Locked" : "Swing"));
    }
    if (refs.ConstraintsSummary)
    {
        refs.ConstraintsSummary->SetText(
            std::to_string(std::min(comp.ConstraintCount, kMaxKimodoConstraints)) + " active (" +
            KimodoGizmoSpaceToString(comp.GizmoSpace) +
            (comp.DensePath ? ", Dense)" : ")"));
    }
    if (refs.Status && statusOverride)
        refs.Status->SetText(*statusOverride);
}

} // namespace GameEngine::KimodoMotion
