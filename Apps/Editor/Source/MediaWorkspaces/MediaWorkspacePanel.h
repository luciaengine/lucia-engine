#pragma once

#include "Editor/Registries/EditorPluginRegistry.h"
#include "UI/AssetBoundDockPanel.h"
#include "UI/Interaction/DropTarget.h"

#include <filesystem>
#include <memory>
#include <string>
#include <vector>
#include <nlohmann/json_fwd.hpp>

namespace GameEngine::Editor
{
class MediaWorkspacePanel final : public AssetBoundDockPanel, public UI::Interaction::IDropTarget
{
  public:
    static void OpenInEditroom(const std::vector<std::filesystem::path>& files);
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

    bool AcceptsPayload(UI::Interaction::PayloadTypeId typeId) const override;
    bool HitTestDropTarget(float x, float y, UI::Interaction::DropHit& hit) const override;
    UI::Interaction::DropFeedback CanDrop(const UI::Interaction::DropRequest& request) const override;
    void PerformDrop(const UI::Interaction::DropRequest& request) override;
    void SetDropPreview(const UI::Interaction::DropPreviewState& state) override;

  private:
    struct Workspace;

    void SetStatus(const std::string& status);
    void LoadWorkspace();
    enum class DropPhase { Validate, Preview, Commit };
    bool RouteProjectFileDrop(const UI::Interaction::DragPayload& payload, DropPhase phase) const;

    void UpdateEditroomImport();
    std::string m_ImportRequest;
    std::string m_Name;
    std::string m_PackageId;
    std::unique_ptr<Workspace> m_Workspace;
    double m_HostScale = 1.0;
    bool m_Mounted = false;
    bool m_LoadAttempted = false;
};
}
