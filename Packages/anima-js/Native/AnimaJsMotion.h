#pragma once

#include "AnimaJsTypes.h"

namespace GameEngine::AnimaJs
{

/// Evaluates articulated pose state for a creature at `settings.Phase` (seconds).
/// Covers flight/glide (birds, bats, winged insects), swimming undulation (fish, diving beetles),
/// lateral slither/burrow/glide (snakes, worms, molluscs), frog hopping, and alternating tripod /
/// quadruped / biped stepping gaits.
AnimalPoseState EvaluateAnimaPose(const AnimalSettings& settings) noexcept;

AnimalActivity ResolveEffectiveActivity(const SpeciesInfo& species, AnimalActivity requested) noexcept;

} // namespace GameEngine::AnimaJs
