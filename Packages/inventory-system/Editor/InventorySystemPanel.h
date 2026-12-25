#pragma once

#include "InventorySystem.h"

#include "Editor/Registries/EditorPanelRegistry.h"
#include "UI/AssetBoundDockPanel.h"
#include "UndoRedo/UndoRedoService.h"

#include <cstdint>
#include <memory>
#include <string>

namespace GameEngine
{
class UIElement;
}

namespace GameEngine::InventorySystem
{

class InventorySystemPanel final : public Editor::AssetBoundDockPanel, public Editor::IPanelUndoRedo
{
public:
    static constexpr const char* kPanelId = "InventorySystem";
    static constexpr const char* kAssetSourceAlias = "inventory-system";
    static constexpr const char* kLayoutAssetPath = "UI/InventorySystemPanel.uxml";
    static constexpr const char* kStyleAssetPath = "UI/InventorySystemPanel.css";
    static constexpr const char* kChromeStyleAssetPath = "UI/InventorySystemChrome.css";
    static constexpr const char* kTabIconClass = "inventory-system-tab-icon";

    InventorySystemPanel();
    ~InventorySystemPanel() override;

    void SetUndoRedoService(Editor::UndoRedoService* undo) override { m_Undo = undo; }

    const ItemPrototypeRegistry& GetRegistry() const { return m_Registry; }
    const GridInventory& GetGrid() const { return m_State->Grid; }
    const EquipmentSlots& GetEquipment() const { return m_State->Equipment; }

private:
    struct WorkbenchState
    {
        GridInventory Grid{8, 5, 25.0f};
        EquipmentSlots Equipment;
        std::uint64_t SelectedInstanceId = 0u;
    };

    struct WorkbenchSnapshotState;

    void OnLayoutBound() override;
    void OnLayoutReconciled() override;
    void PopulateDefaultLoadout(WorkbenchState& state) const;
    void RebuildView();
    void RefreshMetrics();
    void SetStatus(std::string message);

    void BuildGridSection(UIElement& fields);
    void BuildControlsSection(UIElement& fields);
    void BuildEquipmentSection(UIElement& fields);

    template <typename Fn>
    void ApplyUndoableEdit(const std::string& label, Fn&& mutator);

    void ScheduleRebuild();

    ItemPrototypeRegistry m_Registry;
    std::shared_ptr<WorkbenchState> m_State;
    std::shared_ptr<bool> m_Alive;
    std::string m_StatusText = "Ready";
    std::string m_AddPrototypeId = "field-kit";
    Editor::UndoRedoService* m_Undo = nullptr;
};

} // namespace GameEngine::InventorySystem
