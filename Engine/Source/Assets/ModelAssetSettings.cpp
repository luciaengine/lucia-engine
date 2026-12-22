#include "Assets/ModelAssetSettings.h"

#include "Assets/AssetManager.h"
#include "Assets/AssetRegistry.h"
#include "Scene/SceneValue.h"
#include "Types/ParseNumber.h"

namespace GameEngine {

const char* ModelAssetSettings::RigKindToMeta(ModelRigKind kind)
{
    switch (kind)
    {
    case ModelRigKind::Humanoid:    return "humanoid";
    case ModelRigKind::NotHumanoid: return "none";
    default:                        return "auto";
    }
}

bool ModelAssetSettings::ParseRigKindMeta(const std::string& value, ModelRigKind& out)
{
    if (value == "humanoid")
    {
        out = ModelRigKind::Humanoid;
        return true;
    }
    if (value == "none" || value == "notHumanoid" || value == "generic")
    {
        out = ModelRigKind::NotHumanoid;
        return true;
    }
    if (value == "auto" || value.empty())
    {
        out = ModelRigKind::Auto;
        return true;
    }
    return false;
}

const char* ModelAssetSettings::UnwrapModeToMeta(ModelUVUnwrapMode mode)
{
    switch (mode)
    {
    case ModelUVUnwrapMode::Auto: return "auto";
    case ModelUVUnwrapMode::UV0:  return "uv0";
    case ModelUVUnwrapMode::UV1:  return "uv1";
    default:                      return "off";
    }
}

bool ModelAssetSettings::ParseUnwrapModeMeta(const std::string& value, ModelUVUnwrapMode& out)
{
    if (value == "auto")
    {
        out = ModelUVUnwrapMode::Auto;
        return true;
    }
    if (value == "uv0")
    {
        out = ModelUVUnwrapMode::UV0;
        return true;
    }
    if (value == "uv1")
    {
        out = ModelUVUnwrapMode::UV1;
        return true;
    }
    if (value == "off" || value.empty())
    {
        out = ModelUVUnwrapMode::Off;
        return true;
    }
    return false;
}

ModelAssetSettings ModelAssetSettings::Load(const AssetRegistry& registry,
                                            const std::filesystem::path& assetPath)
{
    ModelAssetSettings settings;
    if (assetPath.empty())
        return settings;
    std::string value;
    if (registry.TryGetMetaValue(assetPath, kRigKindKey, value))
        ParseRigKindMeta(value, settings.RigKind);
    if (registry.TryGetMetaValue(assetPath, kModelCutLeafGeometryMetaKey, value))
        settings.CutLeafGeometry = value == "true";
    if (registry.TryGetMetaValue(assetPath, kFlipUVsKey, value))
        settings.FlipUVs = value == "true" || value == "1";
    if (registry.TryGetMetaValue(assetPath, kUnwrapUVsKey, value))
        ParseUnwrapModeMeta(value, settings.UnwrapUVs);
    if (registry.TryGetMetaValue(assetPath, kUnwrapResolutionKey, value))
    {
        if (const auto resolution = ParseUnsigned(value);
            resolution && *resolution >= kMinUnwrapResolution && *resolution <= kMaxUnwrapResolution)
        {
            settings.UnwrapResolution = static_cast<uint32>(*resolution);
        }
    }
    if (registry.TryGetMetaValue(assetPath, kUnwrapMarginPixelsKey, value))
    {
        if (const auto margin = ParseUnsigned(value); margin && *margin <= kMaxUnwrapMarginPixels)
            settings.UnwrapMarginPixels = static_cast<uint32>(*margin);
    }
    if (registry.TryGetMetaValue(assetPath, kImpostorKey, value))
        settings.Impostor = value == "true";
    if (registry.TryGetMetaValue(assetPath, kModelImpostorScreenHeightMetaKey, value))
    {
        if (const auto percent = ParseUnsigned(value); percent && *percent <= kMaxImpostorScreenHeightPercent)
            settings.ImpostorScreenHeightPercent = static_cast<uint32>(*percent);
    }
    value.clear();
    if (!registry.TryGetMetaValue(assetPath, kHumanoidRigKey, value))
        return settings;
    Scene::SceneValue rigRef;
    if (Scene::ParseValue(value, rigRef) && rigRef.Kind == Scene::SceneValueKind::AssetRef &&
        !Scene::AssetRefGuid(rigRef).empty())
    {
        settings.EditedHumanoidRig = GUID(std::string(Scene::AssetRefGuid(rigRef)));
        settings.EditedHumanoidRigPath = std::string(Scene::AssetRefPath(rigRef));
    }
    if (settings.EditedHumanoidRig.IsNull())
        settings.UnreadableHumanoidRigValue = value;
    return settings;
}
ModelAssetSettings LoadModelAssetSettings(AssetManager* assetManager,
                                          const std::filesystem::path& assetPath)
{
    if (!assetManager || assetPath.empty())
        return {};
    return ModelAssetSettings::Load(assetManager->GetRegistry(), assetPath);
}

} // namespace GameEngine
