#include "Scene/OfpaTileManifest.h"

#include "FileSystem/FileSystem.h"
#include "FileSystem/SharedFileRead.h"
#include "Types/Fnv1a.h"
#include "Types/StringUtils.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <set>

#include <nlohmann/json.hpp>

namespace GameEngine::Scene
{
namespace
{
using Mathematics::WorldPosition;

constexpr int kManifestFormatVersion = 1;
constexpr size_t kMaxManifestReadBytes = 64u * 1024u * 1024u;

bool IsFinitePoint(const WorldPosition& point, PartitionMode mode)
{
    if (!std::isfinite(point.X) || !std::isfinite(point.Z))
        return false;
    return mode == PartitionMode::Grid2D || std::isfinite(point.Y);
}

bool IsSafeRelativePath(std::string_view path)
{
    if (path.empty() || path.front() == '/' || path.back() == '/')
        return false;
    for (unsigned char ch : path)
    {
        if (ch < 0x20u || ch == '\\' || ch == ':')
            return false;
    }

    size_t pos = 0u;
    while (pos < path.size())
    {
        const size_t slash = path.find('/', pos);
        const size_t end = (slash == std::string_view::npos) ? path.size() : slash;
        const std::string_view segment = path.substr(pos, end - pos);
        if (segment.empty() || segment == "." || segment == "..")
            return false;
        if (slash == std::string_view::npos)
            break;
        pos = slash + 1u;
    }
    return true;
}

std::string FormatHex64(uint64_t value)
{
    char buffer[17] = {};
    std::snprintf(buffer, sizeof(buffer), "%016llx", static_cast<unsigned long long>(value));
    return std::string(buffer, 16u);
}

bool ParseHex64(std::string_view text, uint64_t& outValue)
{
    if (text.size() != 16u)
        return false;
    uint64_t parsed = 0u;
    const auto [ptr, ec] = std::from_chars(text.data(), text.data() + text.size(), parsed, 16);
    if (ec != std::errc{} || ptr != text.data() + text.size())
        return false;
    outValue = parsed;
    return true;
}

std::string FormatCellKey(const WorldCellCoord& cell)
{
    return std::to_string(cell.X) + "_" + std::to_string(cell.Y) + "_" + std::to_string(cell.Z);
}

const char* PartitionModeName(PartitionMode mode) noexcept
{
    return mode == PartitionMode::Grid3D ? "grid3d" : "grid2d";
}

std::optional<PartitionMode> ParsePartitionMode(std::string_view text) noexcept
{
    const std::string lower = ToLowerAscii(text);
    if (lower == "grid2d")
        return PartitionMode::Grid2D;
    if (lower == "grid3d")
        return PartitionMode::Grid3D;
    return std::nullopt;
}

nlohmann::json SerializeActorJson(const OfpaActorEntry& actor)
{
    return {
        {"guid", actor.ActorGuid.ToString()},
        {"name", actor.ActorName},
        {"path", actor.RelativePath},
        {"cell", {actor.Cell.X, actor.Cell.Y, actor.Cell.Z}},
        {"layer", StreamingLayerName(actor.Layer)},
        {"worldPos", {actor.WorldPos.X, actor.WorldPos.Y, actor.WorldPos.Z}},
        {"contentHash", FormatHex64(actor.ContentHash)},
        {"dirty", actor.Dirty},
    };
}

bool ParseActorJson(const nlohmann::json& node, OfpaActorEntry& outActor, std::string& outError)
{
    if (!node.is_object())
    {
        outError = "Actor entry must be a JSON object";
        return false;
    }
    const std::string guidStr = node.at("guid").get<std::string>();
    const GUID guid(guidStr);
    if (guid.IsNull())
    {
        outError = "Actor GUID is null or invalid: " + guidStr;
        return false;
    }
    const auto layerOpt = ParseStreamingLayer(node.at("layer").get<std::string>());
    if (!layerOpt.has_value())
    {
        outError = "Invalid streaming layer for actor " + guidStr;
        return false;
    }
    const auto& posNode = node.at("worldPos");
    if (!posNode.is_array() || posNode.size() != 3u)
    {
        outError = "Invalid worldPos for actor " + guidStr;
        return false;
    }
    const auto& cellNode = node.at("cell");
    if (!cellNode.is_array() || cellNode.size() != 3u)
    {
        outError = "Invalid cell coordinate for actor " + guidStr;
        return false;
    }
    uint64_t contentHash = 0u;
    if (node.contains("contentHash"))
    {
        const std::string hashText = node.at("contentHash").get<std::string>();
        if (!ParseHex64(hashText, contentHash))
        {
            outError = "Invalid contentHash for actor " + guidStr;
            return false;
        }
    }

    outActor = OfpaActorEntry{};
    outActor.ActorGuid = guid;
    outActor.ActorName = node.value("name", std::string{});
    outActor.RelativePath = node.at("path").get<std::string>();
    outActor.Cell = WorldCellCoord{
        cellNode[0].get<int64_t>(),
        cellNode[1].get<int64_t>(),
        cellNode[2].get<int64_t>(),
    };
    outActor.Layer = *layerOpt;
    outActor.WorldPos = WorldPosition{
        posNode[0].get<double>(),
        posNode[1].get<double>(),
        posNode[2].get<double>(),
    };
    outActor.ContentHash = contentHash;
    outActor.Dirty = node.value("dirty", false);
    return true;
}

void FoldActorDigest(uint64_t& hash, const OfpaActorEntry& actor)
{
    hash = Hashing::Fnv1a64Values(hash, actor.ActorGuid.GetData());
    hash = Hashing::Fnv1a64Value(hash, actor.Cell.X);
    hash = Hashing::Fnv1a64Value(hash, actor.Cell.Y);
    hash = Hashing::Fnv1a64Value(hash, actor.Cell.Z);
    const uint8_t layerByte = static_cast<uint8_t>(actor.Layer);
    hash = Hashing::Fnv1a64Value(hash, layerByte);
    hash = Hashing::Fnv1a64Value(hash, actor.ContentHash);
    const uint64_t pathLen = static_cast<uint64_t>(actor.RelativePath.size());
    hash = Hashing::Fnv1a64Value(hash, pathLen);
    hash = Hashing::Fnv1a64(actor.RelativePath, hash);
    const uint64_t nameLen = static_cast<uint64_t>(actor.ActorName.size());
    hash = Hashing::Fnv1a64Value(hash, nameLen);
    hash = Hashing::Fnv1a64(actor.ActorName, hash);
    hash = Hashing::Fnv1a64Value(hash, actor.WorldPos.X);
    hash = Hashing::Fnv1a64Value(hash, actor.WorldPos.Y);
    hash = Hashing::Fnv1a64Value(hash, actor.WorldPos.Z);
}
} // namespace

OfpaTileManifest::OfpaTileManifest(double cellSizeMeters, PartitionMode mode, std::string rootDir)
{
    std::string ignored;
    if (!Configure(cellSizeMeters, mode, std::move(rootDir), &ignored))
    {
        m_CellSizeMeters = 64.0;
        m_Mode = PartitionMode::Grid2D;
        m_RootDir = "Actors";
    }
}

bool OfpaTileManifest::Configure(double cellSizeMeters, PartitionMode mode, std::string rootDir, std::string* outError)
{
    auto fail = [outError](const char* msg) {
        if (outError)
            *outError = msg;
        return false;
    };
    if (!std::isfinite(cellSizeMeters) || !(cellSizeMeters > 0.0))
        return fail("OFPA cellSizeMeters must be finite and positive");
    if (!IsSafeRelativePath(rootDir))
        return fail("OFPA rootDir must be a safe relative path");

    m_CellSizeMeters = cellSizeMeters;
    m_Mode = mode;
    m_RootDir = std::move(rootDir);
    m_Actors.clear();
    m_Tiles.clear();
    m_LowerPathOwners.clear();
    return true;
}

WorldCellCoord OfpaTileManifest::NormalizeCell(const WorldCellCoord& cell) const noexcept
{
    return (m_Mode == PartitionMode::Grid2D) ? WorldCellCoord{cell.X, 0, cell.Z} : cell;
}

std::string OfpaTileManifest::BuildActorRelativePath(const WorldCellCoord& cell, const GUID& guid) const
{
    const WorldCellCoord normalized = NormalizeCell(cell);
    return m_RootDir + "/" + FormatCellKey(normalized) + "/" +
           ToLowerAscii(guid.ToCompactString()) + ".actor";
}

std::string OfpaTileManifest::BuildTileRelativePath(const WorldCellCoord& cell) const
{
    const WorldCellCoord normalized = NormalizeCell(cell);
    return m_RootDir + "/tiles/c_" + FormatCellKey(normalized) + ".tile.json";
}

void OfpaTileManifest::InsertGuidIntoTile(const WorldCellCoord& cell, const GUID& guid)
{
    auto& tile = m_Tiles[cell];
    auto it = std::lower_bound(tile.ActorGuids.begin(), tile.ActorGuids.end(), guid);
    if (it == tile.ActorGuids.end() || *it != guid)
        tile.ActorGuids.insert(it, guid);
    tile.Dirty = true;
}

void OfpaTileManifest::RemoveGuidFromTile(const WorldCellCoord& cell, const GUID& guid)
{
    auto tileIt = m_Tiles.find(cell);
    if (tileIt == m_Tiles.end())
        return;
    auto& guids = tileIt->second.ActorGuids;
    auto it = std::lower_bound(guids.begin(), guids.end(), guid);
    if (it != guids.end() && *it == guid)
    {
        guids.erase(it);
        tileIt->second.Dirty = true;
    }
    if (guids.empty() && !tileIt->second.Dirty)
        m_Tiles.erase(tileIt);
}

bool OfpaTileManifest::AssignActor(const OfpaActorEntry& entry, std::string* outError)
{
    auto fail = [outError](std::string msg) {
        if (outError)
            *outError = std::move(msg);
        return false;
    };

    if (entry.ActorGuid.IsNull())
        return fail("OFPA actor GUID must be non-null");
    if (!IsFinitePoint(entry.WorldPos, m_Mode))
        return fail("OFPA actor WorldPos must be finite");
    if (static_cast<size_t>(entry.Layer) >= kStreamingLayerCount)
        return fail("OFPA actor has invalid streaming layer");

    OfpaActorEntry stored = entry;
    stored.Cell = PositionToCell(stored.WorldPos, m_CellSizeMeters, m_Mode);
    if (stored.RelativePath.empty())
        stored.RelativePath = BuildActorRelativePath(stored.Cell, stored.ActorGuid);
    if (!IsSafeRelativePath(stored.RelativePath))
        return fail("OFPA actor path is not a safe relative path: " + stored.RelativePath);

    const std::string lowerPath = ToLowerAscii(stored.RelativePath);
    if (auto ownerIt = m_LowerPathOwners.find(lowerPath);
        ownerIt != m_LowerPathOwners.end() && ownerIt->second != stored.ActorGuid)
    {
        return fail("OFPA actor path collision: " + stored.RelativePath);
    }

    if (auto existingIt = m_Actors.find(stored.ActorGuid); existingIt != m_Actors.end())
    {
        const std::string oldLower = ToLowerAscii(existingIt->second.RelativePath);
        if (oldLower != lowerPath)
            m_LowerPathOwners.erase(oldLower);
        if (existingIt->second.Cell != stored.Cell)
            RemoveGuidFromTile(existingIt->second.Cell, stored.ActorGuid);
        existingIt->second = stored;
    }
    else
    {
        m_Actors.emplace(stored.ActorGuid, stored);
    }

    m_LowerPathOwners[lowerPath] = stored.ActorGuid;
    InsertGuidIntoTile(stored.Cell, stored.ActorGuid);
    return true;
}

bool OfpaTileManifest::RemoveActor(const GUID& guid)
{
    auto it = m_Actors.find(guid);
    if (it == m_Actors.end())
        return false;

    const WorldCellCoord cell = it->second.Cell;
    m_LowerPathOwners.erase(ToLowerAscii(it->second.RelativePath));
    m_Actors.erase(it);
    RemoveGuidFromTile(cell, guid);
    return true;
}

const OfpaActorEntry* OfpaTileManifest::FindActor(const GUID& guid) const
{
    auto it = m_Actors.find(guid);
    return (it != m_Actors.end()) ? &it->second : nullptr;
}

std::optional<WorldCellCoord> OfpaTileManifest::FindActorCell(const GUID& guid) const
{
    const OfpaActorEntry* actor = FindActor(guid);
    return actor ? std::optional<WorldCellCoord>(actor->Cell) : std::nullopt;
}

std::vector<OfpaActorEntry> OfpaTileManifest::GetActorsInCell(const WorldCellCoord& cell) const
{
    std::vector<OfpaActorEntry> result;
    const auto tileIt = m_Tiles.find(NormalizeCell(cell));
    if (tileIt == m_Tiles.end())
        return result;
    result.reserve(tileIt->second.ActorGuids.size());
    for (const GUID& guid : tileIt->second.ActorGuids)
    {
        if (auto actorIt = m_Actors.find(guid); actorIt != m_Actors.end())
            result.push_back(actorIt->second);
    }
    return result;
}

uint64_t OfpaTileManifest::ComputeTileDigest(const TileRecord& tile) const
{
    uint64_t hash = Hashing::kFnv1a64OffsetBasis;
    const uint64_t count = static_cast<uint64_t>(tile.ActorGuids.size());
    hash = Hashing::Fnv1a64Value(hash, count);
    for (const GUID& guid : tile.ActorGuids)
    {
        if (auto actorIt = m_Actors.find(guid); actorIt != m_Actors.end())
            FoldActorDigest(hash, actorIt->second);
    }
    return hash;
}

OfpaTileDescriptor OfpaTileManifest::BuildTileDescriptor(const WorldCellCoord& cell, const TileRecord& tile) const
{
    OfpaTileDescriptor desc{};
    desc.Cell = cell;
    desc.TileFilePath = BuildTileRelativePath(cell);
    desc.ActorGuids = tile.ActorGuids;
    desc.TileDigest = ComputeTileDigest(tile);
    desc.Dirty = tile.Dirty;
    return desc;
}

std::vector<OfpaTileDescriptor> OfpaTileManifest::GetAllTileDescriptors() const
{
    std::vector<OfpaTileDescriptor> result;
    result.reserve(m_Tiles.size());
    for (const auto& [cell, tile] : m_Tiles)
        result.push_back(BuildTileDescriptor(cell, tile));
    return result;
}

std::optional<OfpaTileDescriptor> OfpaTileManifest::GetTileDescriptor(const WorldCellCoord& cell) const
{
    const auto it = m_Tiles.find(NormalizeCell(cell));
    if (it == m_Tiles.end())
        return std::nullopt;
    return BuildTileDescriptor(it->first, it->second);
}

std::vector<OfpaTileDescriptor> OfpaTileManifest::GetDirtyTiles() const
{
    std::vector<OfpaTileDescriptor> result;
    for (const auto& [cell, tile] : m_Tiles)
    {
        if (tile.Dirty)
            result.push_back(BuildTileDescriptor(cell, tile));
    }
    return result;
}

std::vector<OfpaTileDescriptor> OfpaTileManifest::GetTilesForCells(std::span<const WorldCellCoord> cells) const
{
    std::set<WorldCellCoord> uniqueCells;
    for (const WorldCellCoord& cell : cells)
        uniqueCells.insert(NormalizeCell(cell));

    std::vector<OfpaTileDescriptor> result;
    for (const WorldCellCoord& cell : uniqueCells)
    {
        if (auto it = m_Tiles.find(cell); it != m_Tiles.end())
            result.push_back(BuildTileDescriptor(it->first, it->second));
    }
    return result;
}

void OfpaTileManifest::ClearDirtyFlag(const WorldCellCoord& cell)
{
    const WorldCellCoord normalized = NormalizeCell(cell);
    auto it = m_Tiles.find(normalized);
    if (it == m_Tiles.end())
        return;
    it->second.Dirty = false;
    for (const GUID& guid : it->second.ActorGuids)
    {
        if (auto actorIt = m_Actors.find(guid); actorIt != m_Actors.end())
            actorIt->second.Dirty = false;
    }
    if (it->second.ActorGuids.empty())
        m_Tiles.erase(it);
}

void OfpaTileManifest::ClearAllDirtyFlags()
{
    for (auto& [guid, actor] : m_Actors)
        actor.Dirty = false;
    for (auto it = m_Tiles.begin(); it != m_Tiles.end();)
    {
        it->second.Dirty = false;
        if (it->second.ActorGuids.empty())
            it = m_Tiles.erase(it);
        else
            ++it;
    }
}

uint64_t OfpaTileManifest::ComputeManifestDigest() const
{
    uint64_t hash = Hashing::kFnv1a64OffsetBasis;
    hash = Hashing::Fnv1a64Value(hash, m_CellSizeMeters);
    const uint8_t modeByte = static_cast<uint8_t>(m_Mode);
    hash = Hashing::Fnv1a64Value(hash, modeByte);
    hash = Hashing::Fnv1a64(m_RootDir, hash);
    const uint64_t actorCount = static_cast<uint64_t>(m_Actors.size());
    hash = Hashing::Fnv1a64Value(hash, actorCount);
    for (const auto& [guid, actor] : m_Actors)
        FoldActorDigest(hash, actor);
    return hash;
}

std::string OfpaTileManifest::SerializeJson() const
{
    nlohmann::json root;
    root["format"] = kManifestFormatVersion;
    root["cellSizeMeters"] = m_CellSizeMeters;
    root["mode"] = PartitionModeName(m_Mode);
    root["root"] = m_RootDir;
    root["manifestDigest"] = FormatHex64(ComputeManifestDigest());

    nlohmann::json tiles = nlohmann::json::array();
    for (const auto& [cell, tile] : m_Tiles)
    {
        if (tile.ActorGuids.empty() && !tile.Dirty)
            continue;
        nlohmann::json guidList = nlohmann::json::array();
        for (const GUID& guid : tile.ActorGuids)
            guidList.push_back(guid.ToString());
        tiles.push_back({
            {"cell", {cell.X, cell.Y, cell.Z}},
            {"tilePath", BuildTileRelativePath(cell)},
            {"tileDigest", FormatHex64(ComputeTileDigest(tile))},
            {"dirty", tile.Dirty},
            {"actors", std::move(guidList)},
        });
    }
    root["tiles"] = std::move(tiles);

    nlohmann::json actors = nlohmann::json::array();
    for (const auto& [guid, actor] : m_Actors)
        actors.push_back(SerializeActorJson(actor));
    root["actors"] = std::move(actors);

    return root.dump(2);
}

bool OfpaTileManifest::DeserializeJson(std::string_view jsonText, OfpaTileManifest& outManifest,
                                       std::string& outError)
{
    outError.clear();
    try
    {
        const nlohmann::json root = nlohmann::json::parse(jsonText.begin(), jsonText.end());
        if (!root.is_object() || root.at("format").get<int>() != kManifestFormatVersion)
        {
            outError = "Unsupported OFPA manifest format version";
            return false;
        }
        const auto modeOpt = ParsePartitionMode(root.at("mode").get<std::string>());
        if (!modeOpt.has_value())
        {
            outError = "Invalid OFPA partition mode";
            return false;
        }

        OfpaTileManifest parsed;
        if (!parsed.Configure(root.at("cellSizeMeters").get<double>(), *modeOpt,
                              root.at("root").get<std::string>(), &outError))
        {
            return false;
        }

        const auto& actors = root.at("actors");
        if (!actors.is_array())
        {
            outError = "OFPA actors field must be an array";
            return false;
        }

        std::set<GUID> seenGuids;
        for (const auto& node : actors)
        {
            OfpaActorEntry actor{};
            if (!ParseActorJson(node, actor, outError))
                return false;
            if (!seenGuids.insert(actor.ActorGuid).second)
            {
                outError = "Duplicate OFPA actor GUID: " + actor.ActorGuid.ToString();
                return false;
            }
            const WorldCellCoord expectedCell =
                PositionToCell(actor.WorldPos, parsed.m_CellSizeMeters, parsed.m_Mode);
            if (parsed.NormalizeCell(actor.Cell) != expectedCell)
            {
                outError = "OFPA actor cell mismatch for GUID " + actor.ActorGuid.ToString();
                return false;
            }
            if (!parsed.AssignActor(actor, &outError))
                return false;
        }

        // Preserve serialized dirty flags rather than leaving freshly loaded tiles dirty.
        parsed.ClearAllDirtyFlags();
        if (root.contains("tiles") && root.at("tiles").is_array())
        {
            for (const auto& tileNode : root.at("tiles"))
            {
                if (!tileNode.value("dirty", false))
                    continue;
                const auto& cellNode = tileNode.at("cell");
                if (cellNode.is_array() && cellNode.size() == 3u)
                {
                    const WorldCellCoord cell = parsed.NormalizeCell(WorldCellCoord{
                        cellNode[0].get<int64_t>(),
                        cellNode[1].get<int64_t>(),
                        cellNode[2].get<int64_t>(),
                    });
                    parsed.m_Tiles[cell].Dirty = true;
                }
            }
        }

        if (root.contains("manifestDigest"))
        {
            uint64_t expectedDigest = 0u;
            if (!ParseHex64(root.at("manifestDigest").get<std::string>(), expectedDigest))
            {
                outError = "Invalid OFPA manifestDigest";
                return false;
            }
            if (parsed.ComputeManifestDigest() != expectedDigest)
            {
                outError = "OFPA manifestDigest mismatch";
                return false;
            }
        }

        outManifest = std::move(parsed);
        return true;
    }
    catch (const nlohmann::json::exception& ex)
    {
        outError = ex.what();
        return false;
    }
}

bool OfpaTileManifest::SerializeTileJson(const WorldCellCoord& cell, std::string& outJson,
                                         std::string& outError) const
{
    outError.clear();
    const WorldCellCoord normalized = NormalizeCell(cell);
    const auto it = m_Tiles.find(normalized);
    if (it == m_Tiles.end())
    {
        outError = "OFPA tile not found";
        return false;
    }

    nlohmann::json actors = nlohmann::json::array();
    for (const GUID& guid : it->second.ActorGuids)
    {
        if (auto actorIt = m_Actors.find(guid); actorIt != m_Actors.end())
            actors.push_back(SerializeActorJson(actorIt->second));
    }

    nlohmann::json doc;
    doc["format"] = kManifestFormatVersion;
    doc["cellSizeMeters"] = m_CellSizeMeters;
    doc["mode"] = PartitionModeName(m_Mode);
    doc["cell"] = {normalized.X, normalized.Y, normalized.Z};
    doc["tilePath"] = BuildTileRelativePath(normalized);
    doc["tileDigest"] = FormatHex64(ComputeTileDigest(it->second));
    doc["actors"] = std::move(actors);
    outJson = doc.dump(2);
    return true;
}

bool OfpaTileManifest::ApplyTileJson(std::string_view tileJson, std::string& outError)
{
    outError.clear();
    try
    {
        const nlohmann::json doc = nlohmann::json::parse(tileJson.begin(), tileJson.end());
        if (!doc.is_object() || doc.at("format").get<int>() != kManifestFormatVersion)
        {
            outError = "Unsupported OFPA tile format version";
            return false;
        }
        const auto modeOpt = ParsePartitionMode(doc.at("mode").get<std::string>());
        if (!modeOpt.has_value() || *modeOpt != m_Mode)
        {
            outError = "OFPA tile partition mode does not match manifest";
            return false;
        }
        if (doc.at("cellSizeMeters").get<double>() != m_CellSizeMeters)
        {
            outError = "OFPA tile cell size does not match manifest";
            return false;
        }

        const auto& cellNode = doc.at("cell");
        if (!cellNode.is_array() || cellNode.size() != 3u)
        {
            outError = "Invalid OFPA tile cell coordinate";
            return false;
        }
        const WorldCellCoord targetCell = NormalizeCell(WorldCellCoord{
            cellNode[0].get<int64_t>(),
            cellNode[1].get<int64_t>(),
            cellNode[2].get<int64_t>(),
        });

        const auto& actorsNode = doc.at("actors");
        if (!actorsNode.is_array())
        {
            outError = "OFPA tile actors must be an array";
            return false;
        }

        std::vector<OfpaActorEntry> incoming;
        std::set<GUID> seenGuids;
        std::set<std::string> seenLowerPaths;
        incoming.reserve(actorsNode.size());

        for (const auto& node : actorsNode)
        {
            OfpaActorEntry actor{};
            if (!ParseActorJson(node, actor, outError))
                return false;
            if (!seenGuids.insert(actor.ActorGuid).second)
            {
                outError = "Duplicate GUID in OFPA tile: " + actor.ActorGuid.ToString();
                return false;
            }
            const WorldCellCoord expectedCell = PositionToCell(actor.WorldPos, m_CellSizeMeters, m_Mode);
            if (expectedCell != targetCell || NormalizeCell(actor.Cell) != targetCell)
            {
                outError = "Actor does not belong to target OFPA tile: " + actor.ActorGuid.ToString();
                return false;
            }
            if (!IsSafeRelativePath(actor.RelativePath))
            {
                outError = "Unsafe actor path in OFPA tile: " + actor.RelativePath;
                return false;
            }
            const std::string lowerPath = ToLowerAscii(actor.RelativePath);
            if (!seenLowerPaths.insert(lowerPath).second)
            {
                outError = "Duplicate actor path in OFPA tile: " + actor.RelativePath;
                return false;
            }
            if (auto ownerIt = m_LowerPathOwners.find(lowerPath); ownerIt != m_LowerPathOwners.end())
            {
                const auto existingActorIt = m_Actors.find(ownerIt->second);
                if (existingActorIt != m_Actors.end() &&
                    existingActorIt->second.Cell != targetCell &&
                    ownerIt->second != actor.ActorGuid)
                {
                    outError = "OFPA tile actor path collides with another tile: " + actor.RelativePath;
                    return false;
                }
            }
            incoming.push_back(std::move(actor));
        }

        if (doc.contains("tileDigest"))
        {
            uint64_t expectedDigest = 0u;
            if (!ParseHex64(doc.at("tileDigest").get<std::string>(), expectedDigest))
            {
                outError = "Invalid OFPA tileDigest";
                return false;
            }
            std::vector<OfpaActorEntry> sorted = incoming;
            std::sort(sorted.begin(), sorted.end(), [](const OfpaActorEntry& a, const OfpaActorEntry& b) {
                return a.ActorGuid < b.ActorGuid;
            });
            uint64_t actualDigest = Hashing::kFnv1a64OffsetBasis;
            actualDigest = Hashing::Fnv1a64Value(actualDigest, static_cast<uint64_t>(sorted.size()));
            for (const OfpaActorEntry& actor : sorted)
                FoldActorDigest(actualDigest, actor);
            if (actualDigest != expectedDigest)
            {
                outError = "OFPA tileDigest mismatch";
                return false;
            }
        }

        // Remove previous actors in this tile, then insert incoming actors cleanly.
        if (auto tileIt = m_Tiles.find(targetCell); tileIt != m_Tiles.end())
        {
            const std::vector<GUID> oldGuids = tileIt->second.ActorGuids;
            for (const GUID& oldGuid : oldGuids)
                RemoveActor(oldGuid);
        }
        for (const OfpaActorEntry& actor : incoming)
        {
            if (!AssignActor(actor, &outError))
                return false;
        }
        ClearDirtyFlag(targetCell);
        return true;
    }
    catch (const nlohmann::json::exception& ex)
    {
        outError = ex.what();
        return false;
    }
}

bool OfpaTileManifest::SaveToFile(const std::filesystem::path& path, std::string& outError) const
{
    outError.clear();
    const std::string payload = SerializeJson();
    if (!FileSystem::ReplaceFileContents(path, payload))
    {
        outError = "Failed to write OFPA manifest file";
        return false;
    }
    return true;
}

bool OfpaTileManifest::LoadFromFile(const std::filesystem::path& path, OfpaTileManifest& outManifest,
                                    std::string& outError)
{
    outError.clear();
    ByteBuffer bytes;
    if (!ReadFileBytesShared(path, bytes, kMaxManifestReadBytes) || bytes.Size() == 0u)
    {
        outError = "Failed to read OFPA manifest file";
        return false;
    }
    const std::string_view text(reinterpret_cast<const char*>(bytes.Data()), bytes.Size());
    return DeserializeJson(text, outManifest, outError);
}

} // namespace GameEngine::Scene
