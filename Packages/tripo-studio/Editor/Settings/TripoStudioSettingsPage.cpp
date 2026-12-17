#include "Settings/TripoStudioSettingsPage.h"

#include "Connection/TripoConnection.h"

#include "Logger/Logger.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/Label.h"
#include "UI/UIEvents.h"
#include "UI/UIManager.h"

namespace GameEngine::TripoStudio
{
namespace
{
constexpr const char* kLayoutAssetPath = "tripo-studio:Editor/UI/controls/TripoStudioSettings/TripoStudioSettingsPage.uxml";
constexpr const char* kStyleAssetPath = "Editor/UI/controls/TripoStudioSettings/TripoStudioSettingsPage.css";
constexpr const char* kPackageAlias = "tripo-studio";
constexpr const char* kHiddenClass = "hidden";
constexpr const char* kErrorClass = "tripo-settings-note-error";

const char* StateText(TripoConnection::State state)
{
    switch (state)
    {
    case TripoConnection::State::Loading:
        return "Reading the saved sign-in…";
    case TripoConnection::State::SignedOut:
        return "Not signed in. The AI Assistant cannot use Tripo until you sign in.";
    case TripoConnection::State::SigningIn:
        return "Waiting for you to sign in on Tripo's page in your browser…";
    case TripoConnection::State::SignedIn:
        return "Signed in. The AI Assistant can create models with your Tripo Studio credits.";
    }
    return "";
}

void Show(UIElement* element, bool shown)
{
    if (shown)
        element->RemoveClass(kHiddenClass);
    else
        element->AddClass(kHiddenClass);
}
} // namespace

TripoStudioSettingsPage::TripoStudioSettingsPage()
{
    RequestSubtreeStyleAssetPath(kStyleAssetPath, kPackageAlias);
}

TripoStudioSettingsPage::~TripoStudioSettingsPage()
{
    StopRefresh();
}

void TripoStudioSettingsPage::OnOwnerManagerChanged(UIManager* owner)
{
    StopRefresh();
    if (!owner)
        return;
    if (!m_Built && !Build(*owner))
        return;
    m_RefreshManager = UIManagerRef(owner);
    m_RefreshToken = owner->RegisterPeriodicRefresh([this] { Refresh(); });
    TripoConnection::Get().EnsureLoaded();
    m_ShownVersion = 0;
    Refresh();
}

bool TripoStudioSettingsPage::Build(UIManager& ui)
{
    if (!ui.InstantiateLayoutChildrenFromAssetPath(this, kLayoutAssetPath))
    {
        Logger::Log::Error("Tripo Studio: {} did not instantiate; check that the package's assets are staged.",
                           kLayoutAssetPath);
        return false;
    }
    m_State = dynamic_cast<Label*>(FindById("TripoSettingsState"_sid));
    m_Note = dynamic_cast<Label*>(FindById("TripoSettingsNote"_sid));
    m_SignIn = dynamic_cast<Button*>(FindById("TripoSettingsSignIn"_sid));
    m_Cancel = dynamic_cast<Button*>(FindById("TripoSettingsCancel"_sid));
    m_SignOut = dynamic_cast<Button*>(FindById("TripoSettingsSignOut"_sid));
    if (!m_State || !m_Note || !m_SignIn || !m_Cancel || !m_SignOut)
    {
        Logger::Log::Error("Tripo Studio: {} is missing one of its controls.", kLayoutAssetPath);
        RemoveAllChildren();
        return false;
    }
    m_SignIn->SetTooltip("Opens Tripo's sign-in page in your browser. The editor keeps the sign-in in the "
                         "system's credential store, never in a file or the project.");
    m_Cancel->SetTooltip("Stops waiting for the browser.");
    m_SignOut->SetTooltip("Ends the sign-in at Tripo and deletes it from this computer.");
    m_SignIn->SetOnClick([](UIEvent&) { TripoConnection::Get().SignIn(); });
    m_Cancel->SetOnClick([](UIEvent&) { TripoConnection::Get().CancelSignIn(); });
    m_SignOut->SetOnClick([](UIEvent&) { TripoConnection::Get().SignOut(); });
    m_Built = true;
    return true;
}

void TripoStudioSettingsPage::Refresh()
{
    const TripoConnection::Status status = TripoConnection::Get().CurrentStatus();
    if (status.Version == m_ShownVersion && m_ShownVersion != 0)
        return;
    m_ShownVersion = status.Version == 0 ? 1 : status.Version;
    m_State->SetText(StateText(status.Current));
    m_Note->SetText(status.Message);
    Show(m_Note, !status.Message.empty());
    if (status.Current == TripoConnection::State::SignedIn)
        m_Note->RemoveClass(kErrorClass);
    else
        m_Note->AddClass(kErrorClass);
    Show(m_SignIn, status.Current == TripoConnection::State::SignedOut);
    Show(m_Cancel, status.Current == TripoConnection::State::SigningIn);
    Show(m_SignOut, status.Current == TripoConnection::State::SignedIn);
}

void TripoStudioSettingsPage::StopRefresh()
{
    if (UIManager* manager = m_RefreshManager.Get(); manager && m_RefreshToken != 0)
        manager->UnregisterPeriodicRefresh(m_RefreshToken);
    m_RefreshManager = UIManagerRef();
    m_RefreshToken = 0;
}
} // namespace GameEngine::TripoStudio
