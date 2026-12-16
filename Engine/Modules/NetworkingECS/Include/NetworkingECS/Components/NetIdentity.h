#pragma once

#include "Types/Types.h"

#include <cstdint>

namespace GameEngine::NetworkingECS
{

enum class NetAuthority : uint8
{
    ServerAuthoritative = 0,
    ClientPredicted = 1,
    LocalOnly = 2,
};

// Marks an ECS entity as network-replicated and binds it to an authoritative NetworkSession NetId.
struct NetIdentity
{
    uint64 NetId = 0ull;
    uint32 OwnerPeerId = 0u;
    uint32 ArchetypeHash = 0u;
    NetAuthority Authority = NetAuthority::ServerAuthoritative;
    bool AlwaysRelevant = false;
    bool IsLocallyOwned = false;
    bool RegisteredInSession = false;
};

} // namespace GameEngine::NetworkingECS
