#pragma once

#include "AssetCore/AssetTypes.h"
#include "ECS/ECS.h"
#include "UI/UIElement.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace GameEngine
{
class Button;
class Label;
namespace ECS { class World; }
namespace Editor
{
class EditorChangeNotifications;
class UndoRedoService;
} // namespace Editor

/// Applies a dropped material or texture asset to one splat channel role (0..3) on a Terrain entity.
/// Uses the bound TerrainMaterialLibraryAsset when present (minting one for `.material` drops when
/// a project root is available), or falls back to the pre-library per-layer albedo field.
bool ApplyAssetToTerrainLayer(ECS::World& world,
                              ECS::EntityHandle terrainEntity,
                              uint32_t role,
                              const std::filesystem::path& assetPath,
                              AssetType assetType,
                              Editor::UndoRedoService* undo,
                              Editor::EditorChangeNotifications* notifications,
                              const std::function<void()>& onDirty);

/// Blocking modal that asks which terrain splat layer (Grass, Rock, Dirt, Snow / bound material name)
/// should receive a material or texture dropped onto a terrain in the Scene View.
class TerrainMaterialDropModal final : public UIElement
{
public:
    struct LayerOption
    {
        uint32_t Role = 0u;
        std::string Label;
        uint32_t SwatchArgb = 0xFF808080u;
    };

    TerrainMaterialDropModal();
    static TerrainMaterialDropModal* FindOrCreate(UIElement& root,
                                                  const char* id = "terrain-material-drop-modal");

    /// Builds the four layer buttons for `terrain` and displays the modal.
    static std::vector<LayerOption> BuildLayerOptions(const ECS::World& world,
                                                      ECS::EntityHandle terrainEntity);

    void Show(const std::string& assetDisplayName,
              AssetType assetType,
              const std::vector<LayerOption>& layers,
              std::function<void(uint32_t role)> onSelect);
    void Hide();
    bool IsVisible() const { return m_Visible; }
    void ChooseRole(uint32_t role);

private:
    UIElement* m_Backdrop = nullptr;
    Label* m_Title = nullptr;
    Label* m_Message = nullptr;
    UIElement* m_LayersContainer = nullptr;
    Button* m_CancelBtn = nullptr;
    std::vector<uint32_t> m_RoleOrder;
    std::function<void(uint32_t)> m_OnSelect;
    bool m_Visible = false;
};

} // namespace GameEngine
