#pragma once

#include "ECS/ECS.h"
#include "ProcgenCitiesTypes.h"

#include <functional>

namespace GameEngine
{
struct InspectorContext;
namespace ECS { class World; }
namespace Editor { class UndoRedoService; }
} // namespace GameEngine

namespace GameEngine::ProcgenCities
{

inline constexpr const char* kCityAssetSourceAlias = "procgen-cities";
inline constexpr const char* kCityStyleAssetPath = "UI/ProcgenCitiesPanel.css";
inline constexpr const char* kCityChromeStyleAssetPath = "UI/ProcgenCitiesChrome.css";
inline constexpr const char* kCityTabIconClass = "procgen-cities-tab-icon";

/// Creates a new textured Procedural City entity in `world` (parented under `parentEntity` when
/// valid), immediately builds its child hierarchy in place, and selects it for Inspector editing.
ECS::EntityHandle CreateProceduralCityEntity(
    ECS::World& world,
    ECS::EntityHandle parentEntity,
    CityPlan plan,
    Editor::UndoRedoService* undo = nullptr,
    const std::function<void()>& notifyStructureChanged = {},
    const std::function<void(ECS::EntityHandle)>& selectEntity = {});

/// Applies `plan` to the currently selected Procedural City entity, or creates a new one if none is selected.
void OpenCityPresetInScene(CityPlan plan);

void BuildProcgenCityInspector(const InspectorContext& ctx);

} // namespace GameEngine::ProcgenCities
