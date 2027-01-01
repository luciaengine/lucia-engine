#include "CreatorProjectPages.h"

#include "AiAssistantPanelService.h"
#include "AssetCore/GUID.h"
#include "Core/Engine.h"
#include "CreatorSessionService.h"
#include "DebugServer/DebugServerReply.h"
#include "Editor/Registries/DebugRequestGateRegistry.h"
#include "Editor/Registries/EditorPanelRegistry.h"
#include "Input/KeyCodes.h"
#include "Types/StringUtils.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/TextField.h"
#include "UI/StyleUtil.h"

#include <algorithm>
#include <cstdio>

namespace GameEngine::CreatorSession
{
namespace
{
std::string Seat(int player)
{
    return player == 0 ? "Keyboard & mouse" : "Controller " + std::to_string(player);
}

void Set(Label& label, const std::string& value)
{
    if (label.GetText() != value)
        label.SetText(value);
}
} // namespace

bool CreatorProjectPages::BindTeam()
{
    m_PlayerChoice = Find<Dropdown>("TeamSeat"_sid);
    m_Parameter = Find<Dropdown>("TeamParameter"_sid);
    m_PlayerName = Find<TextField>("TeamName"_sid);
    m_Note = Find<TextField>("TeamDirection"_sid);
    m_TeamStatus = Find<Label>("TeamStatus"_sid);
    m_Reading = Find<Label>("TeamValue"_sid);
    m_Connection = Find<Label>("TeamConnection"_sid);
    m_Count = Find<Label>("TeamCount"_sid);
    m_Help = Find<Label>("TeamHelp"_sid);
    m_Players = Find<Label>("TeamPlayers"_sid);
    m_Link = Find<Button>("TeamLink"_sid);
    m_Down = Find<Button>("TeamDecrease"_sid);
    m_Up = Find<Button>("TeamIncrease"_sid);
    if (!m_PlayerChoice || !m_Parameter || !m_PlayerName || !m_Note || !m_TeamStatus || !m_Reading ||
        !m_Connection || !m_Count || !m_Help || !m_Players || !m_Link || !m_Down || !m_Up ||
        !m_Root.FindById("TeamPadRow"_sid))
        return false;

    std::vector<Dropdown::Option> players;
    for (int i = 0; i <= Input::kMaxGamepads; ++i)
        players.push_back({std::to_string(i), Seat(i), ""});
    m_PlayerChoice->SetOptions(players, m_Player);
    m_PlayerChoice->SetOnValueChanged([this](const std::string&) { ReadPlayer(); SwitchPlayer(); });
    m_Parameter->SetOnValueChanged([this](const std::string&) {
        m_Local[m_Player].Parameter = std::max(m_Parameter->GetSelectedIndex(), 0);
    });
    m_PlayerName->SetPlaceholder("Your name");
    m_Note->SetPlaceholder("What would you like to change?");
    Connect("TeamLink"_sid, [this] { LinkController(); });
    Connect("TeamDecrease"_sid, [this] { Steer(m_Player, -1); });
    Connect("TeamIncrease"_sid, [this] { Steer(m_Player, 1); });
    Connect("TeamPin"_sid, [this] { Note(m_Player, false); });
    Connect("TeamDraft"_sid, [this] { Note(m_Player, true); });
    m_Generation.reset();
    SwitchPlayer();
    return true;
}

void CreatorProjectPages::ReleaseControllers()
{
    for (int i = 0; i < Input::kMaxGamepads; ++i)
    {
        if (!m_Controllers.Joined(i))
            continue;
        if (auto* game = EngineCore::GetInstance().GetRuntimeInput())
            m_Controllers.ReleaseAll(*game);
        break;
    }
}

void CreatorProjectPages::ResetTeam()
{
    ReleaseControllers();
    for (auto& player : m_Local)
        player = {};
    m_Generation.reset();
    m_Controls.clear();
    m_PlayerChoice->SetSelectedIndexWithoutNotify(0);
    SwitchPlayer();
}

void CreatorProjectPages::ReadPlayer()
{
    auto& local = m_Local[m_Player];
    local.Name = m_PlayerName->GetValue();
    local.Note = m_Note->GetValue();
}

void CreatorProjectPages::SwitchPlayer()
{
    m_Player = std::clamp(m_PlayerChoice->GetSelectedIndex(), 0, Input::kMaxGamepads);
    const auto& local = m_Local[m_Player];
    m_PlayerName->SetValueWithoutNotify(local.Name);
    m_Note->SetValueWithoutNotify(local.Note);
    if (!m_Controls.empty())
        m_Parameter->SetSelectedIndexWithoutNotify(local.Parameter);
    UIUtil::SetClassPresent(*m_Root.FindById("TeamPadRow"_sid), "hidden", m_Player == 0);
    m_Help->SetText(m_Player == 0
        ? "Click − or +, or focus one and use the arrow keys."
        : "Use the D-pad to select and adjust. A saves a note. B returns to play. Keep Team open to tune.");
    m_TeamStatus->SetText("");
}

std::string CreatorProjectPages::PlayerName(int player) const
{
    const auto name = TrimWhitespaceView(m_Local[player].Name);
    if (name.empty() || name.size() > 64 || name.find_first_of("\r\n\t") != std::string_view::npos)
        return Seat(player);
    return std::string(name) + " (" + Seat(player) + ")";
}

void CreatorProjectPages::LinkController()
{
    if (m_Player == 0 || Editor::DebugInputScope::Active())
        return;
    auto& engine = EngineCore::GetInstance();
    auto* editor = engine.GetInputSystem();
    auto* game = engine.GetRuntimeInput();
    if (!game || !editor || !CreatorSessionService::Get().Live().Playing())
        return;
    const int slot = m_Player - 1;
    if (m_Controllers.Joined(slot))
        m_Controllers.Release(*game, slot);
    else if (!m_Controllers.Join(*editor, *game, slot))
        m_TeamStatus->SetText("Connect the controller before joining.");
}

void CreatorProjectPages::ShowPlayers()
{
    auto& service = CreatorSessionService::Get();
    auto& engine = EngineCore::GetInstance();
    auto* editor = engine.GetInputSystem();
    auto* game = engine.GetRuntimeInput();
    const bool playing = game && editor && editor != game && service.Live().Playing();
    if (!playing)
        ReleaseControllers();
    else
        m_Controllers.Poll(*editor, *game, [this](int slot, Input::GamepadButton button) {
            OnButton(slot + 1, button);
        });

    if (m_Player != 0)
    {
        const int slot = m_Player - 1;
        const bool joined = m_Controllers.Joined(slot);
        const bool connected = editor && editor->IsGamepadConnected(slot);
        const char* action = joined ? "Return to game" : "Use for tuning";
        if (action != m_Link->GetText())
            m_Link->SetText(action);
        m_Link->SetEnabled(playing && connected);
        Set(*m_Connection, !connected ? "Disconnected" : !playing ? "Enter Play" : joined ? "Tuning" : "In game");
    }
    int joined = 0;
    std::string roster;
    for (int i = 1; i <= Input::kMaxGamepads; ++i)
    {
        if (!m_Controllers.Joined(i - 1))
            continue;
        if (++joined > 1)
            roster += '\n';
        roster += PlayerName(i) + "  ·  " + CurrentValue(i);
    }
    Set(*m_Players, roster);
    UIUtil::SetClassPresent(*m_Players, "hidden", roster.empty());
    Set(*m_Count, joined ? std::to_string(joined) + " tuning" : "This device");
}

void CreatorProjectPages::UpdateTeam()
{
    auto& service = CreatorSessionService::Get();
    if (m_Generation != service.Tuning().Generation())
    {
        // Moving the selection never transfers another player's input to a new object.
        ReleaseControllers();
        m_Generation = service.Tuning().Generation();
        m_Controls = service.Live().Controls();
        std::vector<Dropdown::Option> choices;
        for (const auto& key : m_Controls)
            choices.push_back({key.KeyId, key.Label, key.ComponentName});
        for (auto& player : m_Local)
            player.Parameter = 0;
        SetChoices(*m_Parameter, std::move(choices), {}, 0, "Enter Play and select an object");
    }
    ShowPlayers();
    const bool ready = !m_Controls.empty();
    m_Up->SetEnabled(ready);
    m_Down->SetEnabled(ready);
    Set(*m_Reading, ready ? CurrentValue(m_Player) : "No live value");
    UIUtil::SetClassPresent(*m_TeamStatus, "hidden", m_TeamStatus->GetText().empty());
}

std::string CreatorProjectPages::CurrentValue(int player) const
{
    if (m_Controls.empty())
        return {};
    const auto& key = m_Controls[m_Local[player].Parameter];
    const auto value = CreatorSessionService::Get().Live().ValueFor(key.KeyId);
    if (!value)
        return {};
    char number[32]{};
    std::snprintf(number, sizeof(number), "%.5g", static_cast<double>(*value));
    return key.Label + "  " + number + (key.Unit.empty() ? "" : " " + key.Unit);
}

void CreatorProjectPages::Steer(int player, int step)
{
    auto& service = CreatorSessionService::Get();
    auto& live = service.Live();
    if (m_Controls.empty() || !live.Playing() || m_Generation != service.Tuning().Generation())
        return;
    const auto& key = m_Controls[m_Local[player].Parameter];
    const auto current = live.ValueFor(key.KeyId);
    const auto binding = live.BindingFor(key.KeyId);
    ReadPlayer();
    const auto name = PlayerName(player);
    const auto gesture = GUID::Generate().ToCompactString();
    if (!current || binding.empty() ||
        !live.Sample(key.KeyId, binding, gesture, *current + step * key.Step, true, false, name))
        return m_TeamStatus->SetText("The target changed or someone is editing it. Check the selection.");
    m_TeamStatus->SetText(name + "  ·  " + CurrentValue(player));
}

void CreatorProjectPages::HandleKey(UIEvent& event)
{
    if (!m_Ready || m_Page != Page::Team || event.Mods || (event.Target != m_Down && event.Target != m_Up))
        return;
    if (event.Key == Input::kKeyCode_Left || event.Key == Input::kKeyCode_Right)
    {
        Steer(m_Player, event.Key == Input::kKeyCode_Left ? -1 : 1);
        event.Stop();
    }
}

void CreatorProjectPages::OnButton(int player, Input::GamepadButton button)
{
    using Input::GamepadButton;
    if (button == GamepadButton::A)
        return Note(player, false);
    if (button == GamepadButton::DpadLeft || button == GamepadButton::DpadRight)
        return Steer(player, button == GamepadButton::DpadLeft ? -1 : 1);
    if (m_Controls.empty() || (button != GamepadButton::DpadUp && button != GamepadButton::DpadDown))
        return;
    const int count = static_cast<int>(m_Controls.size());
    auto& selected = m_Local[player].Parameter;
    selected = (selected + count + (button == GamepadButton::DpadUp ? -1 : 1)) % count;
    if (player == m_Player)
        m_Parameter->SetSelectedIndexWithoutNotify(selected);
}

void CreatorProjectPages::Note(int player, bool draft)
{
    ReadPlayer();
    const auto author = PlayerName(player);
    const auto value = CurrentValue(player);
    std::string note(TrimWhitespaceView(m_Local[player].Note));
    if (note.empty() && value.empty())
        return m_TeamStatus->SetText("Describe the change or select a live value.");
    if (!value.empty())
        note = (note.empty() ? "Review this setting." : note) + "  [" + value + "]";
    if (draft)
    {
        AiAssistantPanelService::Prefill(author + " suggests " + note, CreatorSessionService::Get().BoundProjectRoot(),
                                         {}, {author, player ? "Controller" : "Keyboard", {}});
        Editor::EditorPanelRegistry::Get().OpenPanel("AIAssistant");
        return m_TeamStatus->SetText("Review the draft in AI Assistant. Add pictures, a clip or dictation before sending.");
    }
    nlohmann::json result;
    CreatorSessionService::Get().HandleCommand("creator_submit_playtest_feedback",
        {{"note", note}, {"author", author}, {"tags", {"local"}}, {"severity", "feel"}}, result);
    if (Editor::IsRefusal(result))
        return m_TeamStatus->SetText(Editor::RefusalReason(result));
    m_Local[player].Note.clear();
    if (player == m_Player)
        m_Note->SetValueWithoutNotify("");
    m_TeamStatus->SetText("Saved a note from " + author + ".");
}
} // namespace GameEngine::CreatorSession
