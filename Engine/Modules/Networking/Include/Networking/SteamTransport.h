// SteamNetworkingSockets INetTransport adapted from Falcon (MIT, Copyright (c) 2026 Tebarem,
// https://github.com/Tebarem/falcon).

#pragma once

#include "Networking/NetTransport.h"

#include <memory>

namespace GameEngine::Networking
{

class SteamClient;

// Implements INetTransport using ISteamNetworkingSockets:
//   p2p = true  -> `steam://<steamId64>[:virtualPort]` (SDR P2P)
//   p2p = false -> `steamip://<host>:<port>` (Steam Sockets UDP)
// Maps reliable channels 0..3 to ordered lanes 0..3 and datagrams to lane 4.
std::unique_ptr<INetTransport> CreateSteamTransport(SteamClient& client, bool p2p);

// Registers both `steam` and `steamip` schemes with RegisterNetTransport.
void RegisterSteamTransports(SteamClient& client);

} // namespace GameEngine::Networking
