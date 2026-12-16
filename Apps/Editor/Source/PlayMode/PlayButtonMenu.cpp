#include "PlayMode/PlayButtonMenu.h"

#include "Editor/Settings/AudioEnabledSettings.h"
#include "NetworkingECS/NetworkWorldService.h"
#include "UI/EditorIcons.h"

#include <utility>

namespace GameEngine::Editor
{

namespace
{
/// Title of the checkable audio row in the Play button's context menu.
constexpr const char* kPlayButtonAudioEnabledItem = "Audio Enabled";
} // namespace

std::vector<ContextMenuManipulator::Item> PlayButtonMenuItems(
    Audio::AudioSystem* audio, std::function<void(bool enabled)> onAudioEnabledChanged)
{
    std::vector<ContextMenuManipulator::Item> items;
    items.push_back({.Path = kPlayButtonAudioEnabledItem,
                     .IconPath = AudioEnabledSettings::IsEnabled(audio) ? EditorIcons::kAudioEnabled : EditorIcons::kAudioMuted,
                     .OnActivate =
                         [audio, onChanged = std::move(onAudioEnabledChanged)]
                         {
                             const bool enabled = AudioEnabledSettings::Toggle(audio);
                             if (onChanged)
                                 onChanged(enabled);
                         },
                     .State = [audio]
                     { return ContextMenuManipulator::ItemState{.Checked = AudioEnabledSettings::IsEnabled(audio)}; }});

    auto addModeItem = [&items](const char* path, bool enabled, uint32 clients)
    {
        items.push_back({.Path = path,
                         .OnActivate =
                             [enabled, clients]
                         {
                             auto& pie = NetworkingECS::NetworkWorldService::GetPieSettings();
                             pie.Enabled = enabled;
                             if (enabled)
                                 pie.ClientCount = clients;
                         },
                         .State = [enabled, clients]
                         {
                             const auto& pie = NetworkingECS::NetworkWorldService::GetPieSettings();
                             const bool checked =
                                 enabled ? (pie.Enabled && pie.ClientCount == clients) : !pie.Enabled;
                             return ContextMenuManipulator::ItemState{.Checked = checked};
                         }});
    };

    addModeItem("Multiplayer PIE/Mode/Single Player", false, 1u);
    addModeItem("Multiplayer PIE/Mode/Host + 1 Client", true, 1u);
    addModeItem("Multiplayer PIE/Mode/Host + 2 Clients", true, 2u);
    addModeItem("Multiplayer PIE/Mode/Host + 3 Clients", true, 3u);
    addModeItem("Multiplayer PIE/Mode/Host + 4 Clients", true, 4u);

    auto addConditionerItem = [&items](const char* path, Networking::NetConditionerPreset preset)
    {
        items.push_back({.Path = path,
                         .OnActivate =
                             [preset]
                         {
                             NetworkingECS::NetworkWorldService::GetPieSettings().Conditioner = preset;
                         },
                         .State = [preset]
                         {
                             const bool checked =
                                 NetworkingECS::NetworkWorldService::GetPieSettings().Conditioner == preset;
                             return ContextMenuManipulator::ItemState{.Checked = checked};
                         }});
    };

    addConditionerItem("Multiplayer PIE/Conditioner/None", Networking::NetConditionerPreset::None);
    addConditionerItem("Multiplayer PIE/Conditioner/LAN", Networking::NetConditionerPreset::Lan);
    addConditionerItem("Multiplayer PIE/Conditioner/Broadband", Networking::NetConditionerPreset::Broadband);
    addConditionerItem("Multiplayer PIE/Conditioner/Good Wi-Fi", Networking::NetConditionerPreset::GoodWifi);
    addConditionerItem("Multiplayer PIE/Conditioner/Lossy Mobile", Networking::NetConditionerPreset::LossyMobile);
    addConditionerItem("Multiplayer PIE/Conditioner/High Latency", Networking::NetConditionerPreset::HighLatency);

    return items;
}

} // namespace GameEngine::Editor
