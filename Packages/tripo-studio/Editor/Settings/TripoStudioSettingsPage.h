#pragma once

#include "UI/UIElement.h"
#include "UI/UIManagerRef.h"

#include <cstdint>

namespace GameEngine
{
class Button;
class Label;
class UIManager;
}

namespace GameEngine::TripoStudio
{
/// Settings > Tripo Studio: whether the editor is signed in to Tripo Studio, with Sign in,
/// Cancel and Sign out, from TripoStudioSettings/TripoStudioSettingsPage.uxml. The page reads
/// the connection's status at the UI's periodic refresh.
class TripoStudioSettingsPage final : public UIElement
{
public:
    TripoStudioSettingsPage();
    ~TripoStudioSettingsPage() override;

protected:
    void OnOwnerManagerChanged(UIManager* owner) override;

private:
    bool Build(UIManager& ui);
    void Refresh();
    void StopRefresh();

    Label* m_State = nullptr;
    Label* m_Note = nullptr;
    Button* m_SignIn = nullptr;
    Button* m_Cancel = nullptr;
    Button* m_SignOut = nullptr;
    bool m_Built = false;
    /// The status version on screen; 0 before the first refresh.
    uint64_t m_ShownVersion = 0;
    UIManagerRef m_RefreshManager;
    uint64_t m_RefreshToken = 0;
};
} // namespace GameEngine::TripoStudio
