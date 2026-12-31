#include "TileMap/TileMapAssetCreation.h"

#include "Assets/AssetManager.h"
#include "Assets/AssetRegistry.h"
#include "ECS/World.h"
#include "EditorChangeNotifications.h"
#include "FileSystem/FileSystem.h"
#include "TileMap/TileLayer/TileLayerCommands.h"
#include "TileMap/TileLayer/TileLayerEdits.h"
#include "TileMap/TileMapAsset.h"
#include "TileMap/TileMapData.h"
#include "TileMap/TileMapLayerData.h"
#include "TileMapECS/TileMapRuntimeStore.h"
#include "UndoRedo/UndoRedoService.h"

#include <fstream>
#include <memory>
#include <system_error>

namespace GameEngine::Editor
{
namespace
{
constexpr const char* kNewTileMapStem = "Untitled";
constexpr const char* kNewTileMapExtension = ".tilemap";
constexpr const char* kDefaultLayerName = "Layer 1";
// A fresh map's cell size in world units. 1 keeps cell coordinates and world
// coordinates interchangeable, which is the least surprising starting point.
constexpr float32 kDefaultCellSize = 1.0f;
constexpr int32 kMaxUntitledSuffix = 1000;
} // namespace

bool CreateTileMapAssetInDirectory(AssetManager& assets, const std::filesystem::path& directory,
                                   const GUID& initialTileSetGuid, std::filesystem::path& outPath,
                                   GUID& outGuid, std::string& outError)
{
    outPath.clear();
    outGuid = GUID{};
    outError.clear();

    if (directory.empty())
    {
        outError = "Open a project before creating a tilemap.";
        return false;
    }

    std::filesystem::path path = directory / (std::string(kNewTileMapStem) + kNewTileMapExtension);
    for (int32 suffix = 1; std::filesystem::exists(path) && suffix < kMaxUntitledSuffix; ++suffix)
    {
        path = directory / (std::string(kNewTileMapStem) + std::to_string(suffix) + kNewTileMapExtension);
    }

    TileMap::TileMapAsset asset(GUID{}, path);
    asset.Data().CellWidth = kDefaultCellSize;
    asset.Data().CellHeight = kDefaultCellSize;
    const uint32 layerId = asset.Data().AddLayer(kDefaultLayerName, TileMap::TileMapLayerType::Tiles);
    if (!initialTileSetGuid.IsNull())
    {
        if (TileMap::TileMapLayerData* layer = asset.Data().FindLayer(layerId))
            layer->TileSetGuid = initialTileSetGuid;
    }

    Vector<uint8> bytes;
    if (!asset.SaveToData(bytes))
    {
        outError = "Failed to serialize the new tilemap.";
        return false;
    }

    const std::filesystem::path temporary = FileSystem::MakeTemporarySiblingPath(path);
    std::ofstream output(temporary, std::ios::binary | std::ios::trunc);
    output.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    output.close();
    if (!output.good())
    {
        std::error_code removeError;
        std::filesystem::remove(temporary, removeError);
        outError = "Failed to write the new tilemap.";
        return false;
    }
    if (!FileSystem::PublishFile(temporary, path))
    {
        outError = "Failed to write the new tilemap.";
        return false;
    }

    if (!assets.GetRegistry().RegisterAsset(path))
    {
        outError = "Created the tilemap but could not register it.";
        return false;
    }
    const GUID guid = assets.ResolveAssetGuid(path);
    if (guid.IsNull())
    {
        outError = "Created the tilemap but its GUID did not resolve.";
        return false;
    }

    outPath = path;
    outGuid = guid;
    return true;
}

ECS::EntityHandle CreateTileMapEntityInScene(ECS::World& world, AssetManager& assets,
                                             const std::filesystem::path& directory,
                                             const GUID& initialTileSetGuid, UndoRedoService* undo,
                                             EditorChangeNotifications* notifications,
                                             std::filesystem::path& outPath, GUID& outMapGuid,
                                             uint32& outLayerId, std::string& outError)
{
    outLayerId = 0;
    if (!CreateTileMapAssetInDirectory(assets, directory, initialTileSetGuid, outPath, outMapGuid, outError))
        return ECS::EntityHandle{};

    uint32 firstLayerId = 1;
    TileMapECS::TileMapRuntimeStore* store = TileMapECS::TileMapRuntimeStore::TryGet();
    if (store != nullptr)
    {
        if (store->LoadMapFromFile(outMapGuid, outPath))
        {
            if (const TileMap::TileMapData* data = store->GetMap(outMapGuid);
                data != nullptr && !data->Layers().empty())
            {
                firstLayerId = data->Layers().front().Id;
            }
        }
    }

    const ECS::EntityHandle entity =
        TileLayerEdits::CreateLayerEntity(world, outMapGuid, firstLayerId, outPath.stem().string(), {});
    if (!entity.IsValid())
    {
        outError = "Created the tilemap asset but could not add a Tile Map Layer entity to the scene.";
        return ECS::EntityHandle{};
    }

    if (store != nullptr)
        store->MarkStructuralChange(outMapGuid);

    if (undo != nullptr && store != nullptr)
    {
        TileLayerEdits::LayerRestoreData restore;
        if (TileLayerEdits::CaptureLayerForRestore(world, *store, outMapGuid, firstLayerId, restore))
        {
            undo->CommitAlreadyApplied(
                std::make_unique<TileLayerExistenceCommand>("Create Tilemap", /*createsOnDo*/ true, std::move(restore)));
        }
    }

    if (notifications != nullptr)
        NotifyWorldStructure(notifications, &world);

    outLayerId = firstLayerId;
    return entity;
}

} // namespace GameEngine::Editor
