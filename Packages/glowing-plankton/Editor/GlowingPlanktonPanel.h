#pragma once

#include "ECS/Entity.h"
#include "Editor/Registries/EditorPanelRegistry.h"
#include "UI/AssetBoundDockPanel.h"
#include "UndoRedo/UndoRedoService.h"

#include <cstdint>
#include <functional>
#include <memory>

namespace GameEngine::ECS
{
class World;
}

namespace GameEngine::GlowingPlanktonEditor
{

void FocusGlowingPlanktonCove(const ECS::World& world, ECS::EntityHandle entity);

class GlowingPlanktonPanel final : public Editor::AssetBoundDockPanel, public Editor::IPanelUndoRedo
{
public:
    static constexpr const char* kPanelId = "GlowingPlankton";
    static constexpr const char* kTabIconClass = "glowing-plankton-tab-icon";
    static constexpr const char* kAssetSourceAlias = "glowing-plankton";
    static constexpr const char* kLayoutAssetPath = "UI/GlowingPlanktonPanel.uxml";
    static constexpr const char* kStyleAssetPath = "UI/GlowingPlanktonPanel.css";
    static constexpr const char* kChromeStyleAssetPath = "UI/GlowingPlanktonChrome.css";

    GlowingPlanktonPanel();
    ~GlowingPlanktonPanel() override;

    void SetUndoRedoService(Editor::UndoRedoService* undo) override { m_Undo = undo; }

private:
    void OnLayoutBound() override;
    void OnLayoutReconciled() override;
    ECS::EntityHandle ResolveTargetEntity(ECS::World* world) const;
    void SpawnCove();
    void ApplyPreset(int presetIndex);
    void RebuildQuickControls();
    void RefreshTelemetry();

    Editor::UndoRedoService* m_Undo = nullptr;
    UIElement* m_StatusLabel = nullptr;
    UIElement* m_PadHost = nullptr;
    UIElement* m_ControlsHost = nullptr;
    std::uint64_t m_RefreshToken = 0u;
    std::uint64_t m_ControlsEntityKey = 0u;
    std::shared_ptr<bool> m_Alive;
};

} // namespace GameEngine::GlowingPlanktonEditor
