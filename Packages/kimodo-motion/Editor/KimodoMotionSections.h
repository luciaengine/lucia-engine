#pragma once

#include "KimodoConstraintSolver.h"
#include "KimodoMotionComponent.h"

#include <functional>
#include <string>
#include <string_view>

namespace GameEngine
{
class Label;
class UIElement;
}

namespace GameEngine::KimodoMotion
{

/// Live readout labels populated inside the shared Kimodo Motion UI sections.
struct KimodoMotionDiagnosticsRefs
{
    Label* ModelSummary = nullptr;
    Label* Intent = nullptr;
    Label* SampleInfo = nullptr;
    Label* FrameInfo = nullptr;
    Label* Root = nullptr;
    Label* Contacts = nullptr;
    Label* ConstraintsSummary = nullptr;
    Label* Status = nullptr;
};

/// Callbacks decoupling the shared Viser-parity UI sections from Panel vs Inspector hosting.
struct KimodoMotionUiCallbacks
{
    /// Reads the current component values into `outComp`. Returns false if target is invalid.
    std::function<bool(Components::KimodoMotion& outComp)> Read;

    /// Applies an edit (preview when `!commit`, coalesced commit when `commit`).
    /// When `regenerate` is true, bumps DirtyRevision and refreshes the preview clip.
    /// When `rebuildUi` is true, requests a layout rebuild after commit.
    std::function<void(const std::string& undoLabel,
                       std::function<void(Components::KimodoMotion&)> mutate,
                       bool commit,
                       bool regenerate,
                       bool rebuildUi)> Edit;

    /// Triggers explicit clip regeneration and updates status feedback.
    std::function<void(const std::string& statusMessage)> OnGenerate;

    /// Saves (`!isLoad`) or loads (`isLoad`) a motion clip under Assets/Exports/KimodoMotion/.
    std::function<void(bool isLoad)> OnMotionIo;

    /// Exports the synthesized clip as BVH under Assets/Exports/KimodoMotion/.
    std::function<void()> OnExportBvh;

    /// Saves (`!isLoad`) or loads (`isLoad`) constraints JSON under Assets/Exports/KimodoMotion/.
    std::function<void(bool isLoad)> OnConstraintsIo;

    /// Optional status banner update callback.
    std::function<void(const std::string& message)> OnStatus;
};

/// Builds every upstream Kimodo Viser control section natively using Lucia inspector controls:
/// Model Selection, Examples, Generate, Model Parameters, Post Processing, Constraints (with
/// Root 2D Options & active constraint list), Playback & Display, Save / Load & Export,
/// and Synthesized Diagnostics.
void BuildKimodoMotionSections(UIElement* parent,
                               std::string_view sectionPrefix,
                               const Components::KimodoMotion& initialComp,
                               const KimodoMotionUiCallbacks& callbacks,
                               KimodoMotionDiagnosticsRefs& outRefs);

/// Refreshes all diagnostic readout labels from `comp` and optional `clip` preview.
void UpdateKimodoDiagnosticsLabels(const Components::KimodoMotion& comp,
                                   const KimodoMotionClip* clip,
                                   const KimodoMotionDiagnosticsRefs& refs,
                                   const std::string* statusOverride = nullptr);

} // namespace GameEngine::KimodoMotion
