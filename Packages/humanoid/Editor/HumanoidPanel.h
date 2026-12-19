#pragma once

#include "CharacterDocument.h"
#include "UI/AssetBoundDockPanel.h"

namespace GameEngine::Humanoid
{
class HumanoidPanel final : public Editor::AssetBoundDockPanel
{
public:
    static constexpr auto kLayout = "Editor/UI/Humanoid.uxml";
    static constexpr auto kStyle = "Editor/UI/Humanoid.css";

    HumanoidPanel();

private:
    void OnLayoutBound() override;
    void OnLayoutReconciled() override;
    void Refresh();
    void Open();
    void Save();
    void Status(const std::string& message);
    void AddMorphs(UIElement& fields);
    void AddMaterials(UIElement& fields);

    CharacterDocument m_Document;
    std::string m_Name = "Starter";
};
}
