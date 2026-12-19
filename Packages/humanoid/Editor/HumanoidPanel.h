#pragma once

#include "CharacterDocument.h"
#include "StarterRig.h"
#include "UI/AssetBoundDockPanel.h"

namespace GameEngine
{
class Label;
}

namespace GameEngine::Humanoid
{
/// Add a themed glyph to the shared Inspector label cell.
void AddPropertyIcon(Label& label, std::string_view subject);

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
    void Save(bool create = false);
    void Status(const std::string& message);
    void AddPresets(UIElement& fields);
    void AddPose(UIElement& fields);
    void AddAnimation(UIElement& fields);
    void AddDynamics(UIElement& fields);
    void AddMorphs(UIElement& fields);
    void AddMaterials(UIElement& fields);

    StarterSettings m_Settings;
    CharacterDocument m_Document;
    bool m_Starter = true;
    std::string m_Page = "Body";
    std::string m_Name = "Starter";
};
}
