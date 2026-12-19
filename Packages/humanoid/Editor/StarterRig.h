#pragma once

namespace GameEngine::Humanoid
{
class CharacterDocument;

/// Geometry and looping clip settings for the starter.
struct StarterSettings
{
    float Duration = 3.f;
    float Lift = .009f;
    float Sway = 4.f;
    float Damping = .5f;
    bool Skirt = false;
};

/// Create a skinned character with independently editable parts.
CharacterDocument MakeStarterRig(const StarterSettings& motion = {});

/// Export the authored shape as the rest mesh and keep relative targets for scene edits.
CharacterDocument BakeStarter(const CharacterDocument& source, const StarterSettings& settings);

/// Recognize a starter only if rebuilding will preserve the binary mesh and animation streams.
bool ReadStarterSettings(CharacterDocument& document, StarterSettings& motion);
}
