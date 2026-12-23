#pragma once

#include "Components/Rendering/SurfaceBlend.h"
#include "Components/Rendering/SurfaceBlendBridge.h"
#include "ECS/ECS.h"

#include <functional>
#include <span>
#include <string>

namespace GameEngine
{
class SceneViewController;
class UIElement;
} // namespace GameEngine

namespace GameEngine::Editor
{

/// Registers the Surface Blend Scene View toolbar tool entry.
void RegisterSurfaceBlendTool();

/// Mounts and refreshes the Surface Blend bottom toolbar when the tool is active in `view`.
void UpdateSurfaceBlendToolbar(UIElement& toolbar, SceneViewController& view);

/// Assigns a SurfaceBlend preset to the given entities as one undoable history step.
bool ApplySurfaceBlendPresetToEntities(SceneViewController& view, std::span<const ECS::EntityHandle> entities,
                                       Components::SurfaceBlendPreset preset);

/// Bulk-applies a SurfaceBlend preset to every enabled mesh and terrain entity in `view`'s world as one undo step.
bool BulkApplySurfaceBlendPresetToWorld(SceneViewController& view, Components::SurfaceBlendPreset preset);

/// Removes explicit SurfaceBlend overrides from the given entities as one undoable history step.
bool ClearSurfaceBlendFromEntities(SceneViewController& view, std::span<const ECS::EntityHandle> entities);

/// Toggles procedural blend-zone bridge geometry on the given entities as one undoable history step.
bool SetSurfaceBlendBridgeEnabledOnEntities(SceneViewController& view, std::span<const ECS::EntityHandle> entities,
                                            bool enabled);

/// Updates procedural blend-zone bridge parameters on the given entities as one undoable history step.
bool UpdateSurfaceBlendBridgeOnEntities(SceneViewController& view, std::span<const ECS::EntityHandle> entities,
                                        const char* undoLabel,
                                        const std::function<void(Components::SurfaceBlendBridge&)>& mutator);

/// Bakes procedural blend-zone bridge geometry for the given entities to `.glb` files under the project's
/// `Assets/Models/Baked/` folder; returns the number of successfully baked meshes.
size_t BakeSurfaceBlendBridgeForEntities(SceneViewController& view, std::span<const ECS::EntityHandle> entities,
                                         std::string* outLastBakedPath = nullptr);

} // namespace GameEngine::Editor
