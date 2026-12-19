#pragma once

#include <glm/gtc/quaternion.hpp>
#include <string_view>

namespace GameEngine::Humanoid
{
class CharacterDocument;

/// Geometry and looping clip settings for the starter.
enum class Motion { Idle, Nod, Wave, Walk };

struct StarterSettings
{
    float Duration = 3.f;
    float Lift = .009f;
    float Sway = 4.f;
    float Damping = .5f;
    bool Skirt = false;
    Motion Action = Motion::Idle;
    bool Detailed = true;
    bool operator==(const StarterSettings&) const = default;
};

/// Shared by the preview, the pose sampler and the GLB animation writer.
glm::quat SampleMotion(Motion action, std::string_view joint, float phase);

/// Create a skinned character with independently editable parts.
CharacterDocument MakeStarterRig(const StarterSettings& motion = {});

/// Replace a layer with a baked meter-space GLB, or restore its draft with empty input.
bool ImportGarment(CharacterDocument& doc, const StarterSettings& settings, int id, std::string_view bytes);

void RebuildPanels(CharacterDocument& doc, const StarterSettings& settings);

void SetSkirt(CharacterDocument& doc, StarterSettings& settings, bool enabled);

/// Export the authored shape as the rest mesh and keep relative targets for scene edits.
CharacterDocument BakeStarter(const CharacterDocument& source, const StarterSettings& settings);

/// Recognize a starter only if rebuilding will preserve the binary mesh and animation streams.
bool ReadStarterSettings(CharacterDocument& document, StarterSettings& motion);
}
