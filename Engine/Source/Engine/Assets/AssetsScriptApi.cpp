#include "AssetCore/AssetsScriptApi.h"

#include "Assets/AssetManager.h"
#include "Assets/AssetRegistry.h"

namespace GameEngine::Assets::Script
{

GUID ResolvePath(AssetManager& assets, std::string_view assetPath)
{
    if (assetPath.empty())
        return GUID::Null();
    return assets.GetRegistry().ResolvePathTarget(assetPath);
}

std::string GetPath(AssetManager& assets, GUID assetGuid)
{
    if (assetGuid.IsNull())
        return {};
    AssetMetadata metadata{};
    if (!assets.GetRegistry().TryGetAssetMetadata(assetGuid, metadata))
        return {};
    return metadata.Path.generic_string();
}

bool Exists(AssetManager& assets, GUID assetGuid)
{
    if (assetGuid.IsNull())
        return false;
    AssetMetadata metadata{};
    return assets.GetRegistry().TryGetAssetMetadata(assetGuid, metadata);
}

bool RequestLoad(AssetManager& assets, GUID assetGuid)
{
    if (!Exists(assets, assetGuid))
        return false;
    const AssetRequestResult result = assets.GetAssetOrRequestLoad(assetGuid);
    return result.State != AssetRequestState::CannotLoad;
}

AssetLoadStatus GetStatus(AssetManager& assets, GUID assetGuid)
{
    if (assetGuid.IsNull() || !Exists(assets, assetGuid))
        return AssetLoadStatus::NotFound;
    if (assets.IsAssetLoaded(assetGuid))
        return AssetLoadStatus::Loaded;
    return AssetLoadStatus::Unloaded;
}

bool IsLoaded(AssetManager& assets, GUID assetGuid)
{
    return !assetGuid.IsNull() && assets.IsAssetLoaded(assetGuid);
}

bool Unload(AssetManager& assets, GUID assetGuid)
{
    if (!Exists(assets, assetGuid))
        return false;
    (void)assets.UnloadAssetAsync(assetGuid);
    return true;
}

} // namespace GameEngine::Assets::Script
