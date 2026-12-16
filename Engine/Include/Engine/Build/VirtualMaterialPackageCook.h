#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>

namespace GameEngine
{
class AssetRegistry;
struct AssetManifest;

struct VirtualMaterialPackageCookStats
{
    uint32_t MaterialsChecked = 0;
    uint32_t BundlesCooked = 0;
    uint32_t BundlesReused = 0;
};

/// Cooks `.vmat` virtual material bundles referenced by `.material` assets in `manifest` into
/// `contentRoot`, reusing valid up-to-date `.vmat` files on disk when source textures have not
/// changed. Returns false on I/O, cook failure, or cancellation with `error` populated.
bool StageVirtualMaterialBundleCooks(const std::filesystem::path& contentRoot,
                                     const AssetManifest& manifest,
                                     const AssetRegistry& registry,
                                     const std::function<bool()>& cancelRequested,
                                     VirtualMaterialPackageCookStats& stats,
                                     std::string& error);
} // namespace GameEngine
