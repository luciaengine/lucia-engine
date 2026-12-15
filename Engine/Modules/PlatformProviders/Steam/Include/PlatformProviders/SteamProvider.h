#pragma once

#include "Networking/SteamApiTable.h"
#include "PlatformServices/PlatformProviderV1.h"

#include <cstdint>

extern "C" {
const GE_PlatformProviderV1* GE_GetSteamPlatformProviderV1(void);
}

namespace GameEngine::PlatformProviders
{

// Installs or clears an optional mock SteamApiTable used when Initialize runs
// inside tests without a Steam runtime shared library on disk.
void SetSteamProviderTestTable(const Networking::SteamApiTable* table, uint32_t appId = 0);

} // namespace GameEngine::PlatformProviders
