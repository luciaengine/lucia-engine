#pragma once

#include "AssetCore/GUID.h"
#include "ECS/ECS.h"
#include "Types/Types.h"

#include <filesystem>
#include <string>

namespace GameEngine
{
class AssetManager;
namespace ECS
{
class World;
} // namespace ECS
namespace Editor
{
class EditorChangeNotifications;
class UndoRedoService;

/// Writes a deduplicated `Untitled*.tilemap` into `directory`, registers it, and resolves its GUID.
/// When `initialTileSetGuid` is non-null, Layer 1 starts bound to that tileset.
bool CreateTileMapAssetInDirectory(AssetManager& assets, const std::filesystem::path& directory,
                                   const GUID& initialTileSetGuid, std::filesystem::path& outPath,
                                   GUID& outGuid, std::string& outError);

/// Creates a `.tilemap` asset in `directory`, loads it into the runtime store when available,
/// spawns a `TileMapLayerRef` entity for Layer 1, and records undo/structure notifications.
ECS::EntityHandle CreateTileMapEntityInScene(ECS::World& world, AssetManager& assets,
                                             const std::filesystem::path& directory,
                                             const GUID& initialTileSetGuid, UndoRedoService* undo,
                                             EditorChangeNotifications* notifications,
                                             std::filesystem::path& outPath, GUID& outMapGuid,
                                             uint32& outLayerId, std::string& outError);

} // namespace Editor
} // namespace GameEngine
