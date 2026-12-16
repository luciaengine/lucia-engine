#pragma once

namespace GameEngine::Editor::SceneTools
{

/// Registers Scene View gizmos for ContactShadowReceiver (XZ footprint bounds + caster gap ceiling)
/// and WaterRipplePool (water surface bounds + splasher interaction height band).
void RegisterPlanarBoundsGizmos();

} // namespace GameEngine::Editor::SceneTools
