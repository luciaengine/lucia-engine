#pragma once

#include "Assets/ModelAsset.h"
#include "Components/Rendering/MorphTargetWeights.h"
#include "Mathematics/Matrix4x4.h"
#include "ScenePreviewRasterizer.h"

#include <filesystem>
#include <optional>
#include <vector>

namespace GameEngine
{
class AssetManager;
namespace Animation { class AnimationClipData; }

namespace Tools
{

struct PreviewGltfMaterial
{
    ScenePreviewTextureOptions Texture;
    bool Unlit = false;
    bool HasAlbedo = false;
};

struct ScenePreviewAnimation
{
    uint32 Clip = 0;
    float Seconds = 0.0f;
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
    void SampleAnimation(const ScenePreviewAnimation& animation);
    bool SampleMorph(const Mesh& mesh, Components::MorphTargetWeights& weights) const;
    std::optional<Mathematics::Matrix4x4> RigidMotion(const Mesh& mesh) const;
    ModelAsset Model;
    std::vector<float> SkinPalette;
    std::string AnimationWarning;
    float SampledSeconds = 0.0f;
    std::vector<PreviewGltfMaterial> Materials;
    std::string Error;

private:
    bool m_AnimationSampled = false;
    SharedPtr<const Animation::AnimationClipData> m_ClipData;
    std::vector<float> m_NodeWorldMatrices;
    std::vector<bool> m_AnimatedNodes;
};

/// Resolve symlinks before accepting a regular file beneath the asset root.
std::filesystem::path PreviewPathWithinRoot(const std::filesystem::path& path, const std::filesystem::path& root);

} // namespace Tools
} // namespace GameEngine
