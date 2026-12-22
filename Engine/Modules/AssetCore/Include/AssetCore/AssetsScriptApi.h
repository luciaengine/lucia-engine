#pragma once

// The Assets script API: runtime path-to-GUID lookup, asset metadata checks, async on-demand
// loading, residency polling, and unloading. Every marked declaration is generated into the
// C# class Assets; a native script calls the same functions.

#include "AssetCore/GUID.h"

#include <cstdint>
#include <string>
#include <string_view>

namespace GameEngine
{
class AssetManager;
} // namespace GameEngine

namespace GameEngine::Assets::Script
{

/// Current residency state of an asset in the asset manager.
// @ge-script
enum class AssetLoadStatus : std::uint8_t
{
    /// The GUID is not registered in the asset registry.
    NotFound = 0,
    /// The asset is registered but not loaded in memory.
    Unloaded = 1,
    /// A load request for the asset is currently in flight.
    Loading = 2,
    /// The asset is loaded and resident in memory.
    Loaded = 3,
    /// The most recent load request could not load the asset.
    Failed = 4,
};

/// Resolves a project-relative asset path to its registered GUID, or AssetGuid.None when missing.
// @ge-script @ge-context @ge-engine-thread
GUID ResolvePath(AssetManager& assets, std::string_view assetPath);

/// Returns the registered project-relative path for assetGuid, or empty text when unknown.
// @ge-script @ge-context @ge-engine-thread
std::string GetPath(AssetManager& assets, GUID assetGuid);

/// True when assetGuid exists in the asset registry.
// @ge-script @ge-context @ge-engine-thread
bool Exists(AssetManager& assets, GUID assetGuid);

/// Starts loading assetGuid asynchronously if registered and not yet resident. Returns false when
/// the GUID is unknown or cannot be loaded.
// @ge-script @ge-context
bool RequestLoad(AssetManager& assets, GUID assetGuid);

/// Returns the current residency status of assetGuid.
// @ge-script @ge-context @ge-engine-thread
AssetLoadStatus GetStatus(AssetManager& assets, GUID assetGuid);

/// True when assetGuid is currently resident in memory.
// @ge-script @ge-context @ge-engine-thread
bool IsLoaded(AssetManager& assets, GUID assetGuid);

/// Starts unloading assetGuid asynchronously (canceling any in-flight load first). Returns false
/// when the GUID is not registered.
// @ge-script @ge-context
bool Unload(AssetManager& assets, GUID assetGuid);

} // namespace GameEngine::Assets::Script
