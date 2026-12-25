#include "ModularAssembly.h"

#include <algorithm>
#include <cstddef>
#include <set>
#include <vector>

namespace GameEngine::ProcgenCities
{
namespace
{

IntVec3 DirectionOffset(CardinalDirection dir)
{
    switch (dir)
    {
    case CardinalDirection::PosX: return {1, 0, 0};
    case CardinalDirection::NegX: return {-1, 0, 0};
    case CardinalDirection::PosZ: return {0, 0, 1};
    case CardinalDirection::NegZ: return {0, 0, -1};
    case CardinalDirection::PosY: return {0, 1, 0};
    case CardinalDirection::NegY: return {0, -1, 0};
    }
    return {1, 0, 0};
}

CardinalDirection OppositeDirection(CardinalDirection dir)
{
    switch (dir)
    {
    case CardinalDirection::PosX: return CardinalDirection::NegX;
    case CardinalDirection::NegX: return CardinalDirection::PosX;
    case CardinalDirection::PosZ: return CardinalDirection::NegZ;
    case CardinalDirection::NegZ: return CardinalDirection::PosZ;
    case CardinalDirection::PosY: return CardinalDirection::NegY;
    case CardinalDirection::NegY: return CardinalDirection::PosY;
    }
    return CardinalDirection::NegX;
}

IntVec3 RotateY(const IntVec3& v, int steps)
{
    const int s = ((steps % 4) + 4) % 4;
    switch (s)
    {
    case 1: return {v.z, v.y, -v.x};
    case 2: return {-v.x, v.y, -v.z};
    case 3: return {-v.z, v.y, v.x};
    case 0:
    default: return v;
    }
}

CardinalDirection RotateDirY(CardinalDirection dir, int steps)
{
    if (dir == CardinalDirection::PosY || dir == CardinalDirection::NegY)
        return dir;
    const int s = ((steps % 4) + 4) % 4;
    CardinalDirection curr = dir;
    for (int i = 0; i < s; ++i)
    {
        switch (curr)
        {
        case CardinalDirection::PosX: curr = CardinalDirection::NegZ; break;
        case CardinalDirection::NegZ: curr = CardinalDirection::NegX; break;
        case CardinalDirection::NegX: curr = CardinalDirection::PosZ; break;
        case CardinalDirection::PosZ: curr = CardinalDirection::PosX; break;
        case CardinalDirection::PosY:
        case CardinalDirection::NegY:
        default: break;
        }
    }
    return curr;
}

IntVec3 AddVec(const IntVec3& a, const IntVec3& b)
{
    return {a.x + b.x, a.y + b.y, a.z + b.z};
}

IntVec3 SubVec(const IntVec3& a, const IntVec3& b)
{
    return {a.x - b.x, a.y - b.y, a.z - b.z};
}

bool AreTagsCompatible(SocketTag a, SocketTag b)
{
    if (a == b)
        return true;
    if (a == SocketTag::Core && (b == SocketTag::Bridge || b == SocketTag::Wall))
        return true;
    if (b == SocketTag::Core && (a == SocketTag::Bridge || a == SocketTag::Wall))
        return true;
    return false;
}

bool IsWithinBounds(const IntVec3& cell, const ModularAssemblyParams& params)
{
    return cell.x >= -params.BoundsHalfExtentX && cell.x <= params.BoundsHalfExtentX &&
           cell.y >= params.BoundsMinY && cell.y <= params.BoundsMaxY &&
           cell.z >= -params.BoundsHalfExtentZ && cell.z <= params.BoundsHalfExtentZ;
}

struct OpenSocket
{
    IntVec3 TargetOriginCell;
    CardinalDirection Outward = CardinalDirection::PosX;
    SocketTag Tag = SocketTag::Core;
    int Depth = 0;
};

struct CandidatePlacement
{
    std::uint32_t PieceIndex = 0;
    int RotationStepsY = 0;
    IntVec3 Origin;
    float Weight = 1.0f;
    std::vector<IntVec3> WorldVoxels;
};

} // namespace

std::vector<ModularPieceDef> BuildDefaultModularCatalog()
{
    std::vector<ModularPieceDef> catalog;

    // 1. CoreHall: central single-voxel hub.
    catalog.push_back({
        "CoreHall",
        3.0f,
        false,
        {{0, 0, 0}},
        {
            {{0, 0, 0}, CardinalDirection::PosX, SocketTag::Core},
            {{0, 0, 0}, CardinalDirection::NegX, SocketTag::Core},
            {{0, 0, 0}, CardinalDirection::PosZ, SocketTag::Core},
            {{0, 0, 0}, CardinalDirection::NegZ, SocketTag::Core},
            {{0, 0, 0}, CardinalDirection::PosY, SocketTag::Roof},
            {{0, 0, 0}, CardinalDirection::NegY, SocketTag::Core}
        }});

    // 2. WideGallery: two-voxel horizontal wing.
    catalog.push_back({
        "WideGallery",
        2.1f,
        false,
        {{0, 0, 0}, {1, 0, 0}},
        {
            {{0, 0, 0}, CardinalDirection::NegX, SocketTag::Core},
            {{1, 0, 0}, CardinalDirection::PosX, SocketTag::Core},
            {{0, 0, 0}, CardinalDirection::PosZ, SocketTag::Wall},
            {{1, 0, 0}, CardinalDirection::NegZ, SocketTag::Wall},
            {{0, 0, 0}, CardinalDirection::PosY, SocketTag::Roof}
        }});

    // 3. CornerWing: three-voxel L-shaped junction.
    catalog.push_back({
        "CornerWing",
        1.7f,
        false,
        {{0, 0, 0}, {1, 0, 0}, {0, 0, 1}},
        {
            {{0, 0, 0}, CardinalDirection::NegX, SocketTag::Core},
            {{0, 0, 0}, CardinalDirection::NegZ, SocketTag::Core},
            {{1, 0, 0}, CardinalDirection::PosX, SocketTag::Core},
            {{0, 0, 1}, CardinalDirection::PosZ, SocketTag::Core},
            {{0, 0, 0}, CardinalDirection::PosY, SocketTag::Roof}
        }});

    // 4. TowerShaft: vertical two-voxel tower block.
    catalog.push_back({
        "TowerShaft",
        1.8f,
        false,
        {{0, 0, 0}, {0, 1, 0}},
        {
            {{0, 0, 0}, CardinalDirection::NegY, SocketTag::Core},
            {{0, 0, 0}, CardinalDirection::PosX, SocketTag::Wall},
            {{0, 0, 0}, CardinalDirection::NegX, SocketTag::Wall},
            {{0, 1, 0}, CardinalDirection::PosY, SocketTag::Roof}
        }});

    // 5. BridgeSpan: horizontal connector module.
    catalog.push_back({
        "BridgeSpan",
        1.2f,
        false,
        {{0, 0, 0}, {1, 0, 0}},
        {
            {{0, 0, 0}, CardinalDirection::NegX, SocketTag::Bridge},
            {{1, 0, 0}, CardinalDirection::PosX, SocketTag::Bridge}
        }});

    // 6. SpireCap: single-voxel roof terminator.
    catalog.push_back({
        "SpireCap",
        2.4f,
        true,
        {{0, 0, 0}},
        {
            {{0, 0, 0}, CardinalDirection::NegY, SocketTag::Roof}
        }});

    return catalog;
}

ModularAssemblyResult AssembleModularStructure(
    const ModularAssemblyParams& rawParams,
    std::uint32_t seed,
    const std::vector<ModularPieceDef>& inputCatalog)
{
    ModularAssemblyParams params = rawParams;
    params.Sanitize();

    const std::vector<ModularPieceDef> defaultCatalog =
        inputCatalog.empty() ? BuildDefaultModularCatalog() : std::vector<ModularPieceDef>{};
    const std::vector<ModularPieceDef>& catalog = inputCatalog.empty() ? defaultCatalog : inputCatalog;

    ModularAssemblyResult result;
    if (catalog.empty())
        return result;

    DeterministicRng rng(seed ^ 0x7F4A7C15ull);
    std::set<IntVec3> occupied;
    std::vector<OpenSocket> frontier;

    auto placePiece = [&](std::uint32_t defIdx, const IntVec3& origin, int rotY, int depth) -> bool {
        const ModularPieceDef& def = catalog[defIdx];
        if (def.Voxels.empty())
            return false;

        std::vector<IntVec3> worldVoxels;
        worldVoxels.reserve(def.Voxels.size());
        for (const IntVec3& local : def.Voxels)
        {
            const IntVec3 world = AddVec(origin, RotateY(local, rotY));
            if (!IsWithinBounds(world, params) || occupied.count(world) > 0)
                return false;
            worldVoxels.push_back(world);
        }

        for (const IntVec3& world : worldVoxels)
            occupied.insert(world);

        PlacedModularPiece placed;
        placed.PieceDefIndex = defIdx;
        placed.Name = def.Name;
        placed.Origin = origin;
        placed.RotationStepsY = ((rotY % 4) + 4) % 4;
        placed.Depth = depth;
        placed.WorldVoxels = worldVoxels;
        result.Pieces.push_back(std::move(placed));

        if (!def.IsTerminator && depth < params.MaxDepth)
        {
            for (const PieceSocket& socket : def.Sockets)
            {
                const IntVec3 hostCell = AddVec(origin, RotateY(socket.LocalCell, rotY));
                const CardinalDirection worldDir = RotateDirY(socket.Outward, rotY);
                const IntVec3 target = AddVec(hostCell, DirectionOffset(worldDir));
                if (IsWithinBounds(target, params) && occupied.count(target) == 0)
                    frontier.push_back({target, worldDir, socket.Tag, depth + 1});
            }
        }
        return true;
    };

    // Place seed anchor piece near the lower center of the build volume.
    const IntVec3 rootOrigin{0, std::clamp(0, params.BoundsMinY, params.BoundsMaxY), 0};
    if (!placePiece(0u, rootOrigin, 0, 0))
    {
        result.CollisionFree = true;
        result.WithinBounds = true;
        return result;
    }

    // Recursive frontier expansion with weighted-random piece & orientation selection.
    while (!frontier.empty() && static_cast<int>(result.Pieces.size()) < params.MaxPieces)
    {
        const std::size_t pickIdx = static_cast<std::size_t>(rng.NextU64() % frontier.size());
        const OpenSocket socket = frontier[pickIdx];
        frontier.erase(frontier.begin() + static_cast<std::ptrdiff_t>(pickIdx));

        if (occupied.count(socket.TargetOriginCell) > 0 || !IsWithinBounds(socket.TargetOriginCell, params))
            continue;

        const bool preferTerminator =
            socket.Depth >= params.MaxDepth || rng.NextFloat01() < params.TerminationBias;
        const CardinalDirection requiredIncoming = OppositeDirection(socket.Outward);

        std::vector<CandidatePlacement> candidates;
        float totalWeight = 0.0f;

        for (std::uint32_t pi = 0; pi < static_cast<std::uint32_t>(catalog.size()); ++pi)
        {
            const ModularPieceDef& def = catalog[pi];
            if (def.Weight <= 0.0f || def.Voxels.empty())
                continue;

            const float effectiveWeight = def.Weight *
                (def.IsTerminator ? (preferTerminator ? 3.5f : 0.6f) : (preferTerminator ? 0.35f : 1.0f));

            for (int rot = 0; rot < 4; ++rot)
            {
                for (const PieceSocket& localSock : def.Sockets)
                {
                    if (RotateDirY(localSock.Outward, rot) != requiredIncoming)
                        continue;
                    if (!AreTagsCompatible(localSock.Tag, socket.Tag))
                        continue;

                    const IntVec3 origin = SubVec(socket.TargetOriginCell, RotateY(localSock.LocalCell, rot));
                    bool valid = true;
                    std::vector<IntVec3> worldVoxels;
                    worldVoxels.reserve(def.Voxels.size());
                    for (const IntVec3& local : def.Voxels)
                    {
                        const IntVec3 world = AddVec(origin, RotateY(local, rot));
                        if (!IsWithinBounds(world, params) || occupied.count(world) > 0)
                        {
                            valid = false;
                            break;
                        }
                        worldVoxels.push_back(world);
                    }
                    if (!valid)
                        continue;

                    candidates.push_back({pi, rot, origin, effectiveWeight, std::move(worldVoxels)});
                    totalWeight += effectiveWeight;
                    break; // One valid anchor per (piece, rotation) keeps weights balanced.
                }
            }
        }

        if (candidates.empty() || totalWeight <= 0.0f)
            continue;

        float roll = rng.Range(0.0f, totalWeight);
        std::size_t chosen = candidates.size() - 1;
        for (std::size_t i = 0; i < candidates.size(); ++i)
        {
            roll -= candidates[i].Weight;
            if (roll <= 0.0f)
            {
                chosen = i;
                break;
            }
        }

        const CandidatePlacement& pick = candidates[chosen];
        placePiece(pick.PieceIndex, pick.Origin, pick.RotationStepsY, socket.Depth);
    }

    // Re-validate final voxel occupancy and world bounds independently.
    std::set<IntVec3> verifySet;
    result.CollisionFree = true;
    result.WithinBounds = true;
    for (const PlacedModularPiece& piece : result.Pieces)
    {
        for (const IntVec3& v : piece.WorldVoxels)
        {
            if (!IsWithinBounds(v, params))
                result.WithinBounds = false;
            if (!verifySet.insert(v).second)
                result.CollisionFree = false;
        }
    }

    result.OccupiedVoxels.assign(verifySet.begin(), verifySet.end());
    return result;
}

} // namespace GameEngine::ProcgenCities
