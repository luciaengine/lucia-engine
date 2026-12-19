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

/// Recognize a starter only if rebuilding will preserve the binary mesh and animation streams.
bool ReadStarterSettings(const CharacterDocument& document, StarterSettings& motion);
}
