#pragma once

#include "Editor/Registries/EditorPluginRegistry.h"
#include "UI/AssetBoundDockPanel.h"

#include <memory>
#include <string>
#include <nlohmann/json_fwd.hpp>

namespace GameEngine::Editor
{
class MediaWorkspacePanel final : public AssetBoundDockPanel
{
  public:
    static constexpr const char* kLayoutAssetPath = "UI/panels/MediaWorkspaces/MediaWorkspacePanel.uxml";
    static constexpr const char* kStyleAssetPath = "UI/panels/MediaWorkspaces/MediaWorkspacePanel.css";

    MediaWorkspacePanel(std::string name, std::string packageId);
    ~MediaWorkspacePanel() override;

    static bool IsHostAvailable(const std::string& name, const std::string& packageId);

    bool HasCloseConfirmation() const;
    void ConfirmClose(std::function<void(bool)> done);

    nlohmann::json RunDocumentCommand(const nlohmann::json& request) const;

    void SyncHost(const NativePanelHost& host);
    void OnMountVisibilityChanged(bool visible) override;

  private:
    struct Workspace;

    void SetStatus(const std::string& status);
    void LoadWorkspace();

    std::string m_Name;
    std::string m_PackageId;
    std::unique_ptr<Workspace> m_Workspace;
    bool m_Mounted = false;
    bool m_LoadAttempted = false;
};
}
