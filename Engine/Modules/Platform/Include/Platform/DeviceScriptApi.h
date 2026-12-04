#pragma once

#include <cstdint>

namespace GameEngine::Platform
{

/// The hardware model of the device running the Player.
// @ge-script
enum class DeviceModel : std::int32_t
{
    Unknown = 0,
    SteamDeck = 1,
    SteamMachine = 2,
};

namespace Script
{

/// Returns the hardware model from desktop Linux firmware data.
/// Returns Unknown when the model cannot be identified.
// @ge-script @ge-any-thread
DeviceModel GetModel();

} // namespace Script
} // namespace GameEngine::Platform
