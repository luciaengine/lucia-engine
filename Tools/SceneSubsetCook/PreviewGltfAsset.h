#pragma once

#include "Assets/ModelAsset.h"
#include "ScenePreviewRasterizer.h"

#include <filesystem>
#include <vector>

namespace GameEngine
{
class AssetManager;

namespace Tools
{

struct PreviewGltfMaterial
{
    ScenePreviewTextureOptions Texture;
    bool Unlit = false;
    bool HasAlbedo = false;
};

class PreviewGltfAsset
{
public:
    PreviewGltfAsset(const GUID& guid, const std::filesystem::path& path)
        : Model(guid, path)
    {
    }

    /// Bound every model read to the supplied root, including external glTF buffers and images.
    void Load(AssetManager& manager, const std::filesystem::path& root);
    ModelAsset Model;
    std::vector<PreviewGltfMaterial> Materials;
    std::string Error;
};

/// Resolve symlinks before accepting a regular file beneath the asset root.
std::filesystem::path PreviewPathWithinRoot(const std::filesystem::path& path, const std::filesystem::path& root);

} // namespace Tools
} // namespace GameEngine
