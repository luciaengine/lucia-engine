#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace GameEngine
{
class AssetRegistry;
}

namespace GameEngine::Engine::Renderer
{
class RenderServices;

/// Summary returned by `CookProjectVirtualMaterialBundles`.
struct VirtualMaterialBatchCookStats
{
    uint32_t MaterialsScanned = 0;
    uint32_t BundlesCooked = 0;
    uint32_t BundlesReused = 0;
    uint32_t BundlesFailed = 0;
    uint32_t BundlesReloaded = 0;
    std::vector<std::string> Errors{};
};

/// Scans `<projectRoot>/Assets` for `.material` files referencing `virtualMaterialBundle`, cooks
/// missing or out-of-date `.vmat` bundles using the project's `VirtualMaterialProjectSettings`,
/// and reloads any updated bundles on `liveRenderServices` (when non-null).
VirtualMaterialBatchCookStats CookProjectVirtualMaterialBundles(
    const std::filesystem::path& projectRoot, const AssetRegistry& registry,
    RenderServices* liveRenderServices = nullptr, bool forceRecook = false);

} // namespace GameEngine::Engine::Renderer
