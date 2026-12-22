#pragma once

// Per-asset ModelAsset import settings (kv on the source path), engine-side so
// ModelAsset::PostLoad can resolve them on a worker without an editor
// dependency. Mirrors LodAssetSettings.

#include "AssetCore/GUID.h"
#include "Assets/RuntimeAssetMetadata.h"
#include "Types/Types.h"

#include <filesystem>
#include <string>

namespace GameEngine {

class AssetRegistry;
class AssetManager;

// How HumanoidRig auto-import treats this model.
//   Auto         — name coverage plus four-legged rest-pose reject (default).
//   Humanoid     — run auto-import (same gates as Auto).
//   NotHumanoid  — never write a sidecar; delete leftover auto/empty files.
enum class ModelRigKind : uint8
{
    Auto = 0,
    Humanoid = 1,
    NotHumanoid = 2,
};

enum class ModelUVUnwrapMode : uint8
{
    Off = 0,
    Auto = 1,
    UV0 = 2,
    UV1 = 3,
};

struct ModelAssetSettings
{
    ModelRigKind RigKind = ModelRigKind::Auto;
    // Far away, the model draws a baked impostor card (docs/rendering/impostors.mdx). For trees,
    // large foliage and props seen from far; off for everything else.
    bool Impostor = false;
    bool CutLeafGeometry = false;
    bool FlipUVs = false;
    ModelUVUnwrapMode UnwrapUVs = ModelUVUnwrapMode::Off;
    uint32 UnwrapResolution = 1024;
    uint32 UnwrapMarginPixels = 4;
    static constexpr uint32 kMinUnwrapResolution = 64;
    static constexpr uint32 kMaxUnwrapResolution = 8192;
    static constexpr uint32 kMaxUnwrapMarginPixels = 64;
    // 0 uses the default for the view. Other values bound the card's screen height.
    uint32 ImpostorScreenHeightPercent = 0;
    static constexpr uint32 kMaxImpostorScreenHeightPercent = 100;

    // The edited humanoid rig file. The key stores an asset reference [path="..." guid="..."], as the model's
    // other keys that name a file do; the GUID finds the file. Null: the model works its rig out.
    GUID EditedHumanoidRig;
    std::string EditedHumanoidRigPath;
    // The key's value when it is set but is not an asset reference with a GUID; else empty. Load does not log:
    // the model's load reports it.
    std::string UnreadableHumanoidRigValue;
    static constexpr const char* kRigKindKey = kModelRigKindMetaKey;
    static constexpr const char* kImpostorKey = kModelImpostorMetaKey;
    static constexpr const char* kHumanoidRigKey = kModelHumanoidRigMetaKey;
    static constexpr const char* kFlipUVsKey = kModelFlipUVsMetaKey;
    static constexpr const char* kUnwrapUVsKey = kModelUnwrapUVsMetaKey;
    static constexpr const char* kUnwrapResolutionKey = kModelUnwrapResolutionMetaKey;
    static constexpr const char* kUnwrapMarginPixelsKey = kModelUnwrapMarginPixelsMetaKey;

    static ModelAssetSettings Load(const AssetRegistry& registry,
                                   const std::filesystem::path& assetPath);
    static const char* RigKindToMeta(ModelRigKind kind);
    static bool ParseRigKindMeta(const std::string& value, ModelRigKind& out);
    static const char* UnwrapModeToMeta(ModelUVUnwrapMode mode);
    static bool ParseUnwrapModeMeta(const std::string& value, ModelUVUnwrapMode& out);
};

ModelAssetSettings LoadModelAssetSettings(AssetManager* assetManager,
                                          const std::filesystem::path& assetPath);

} // namespace GameEngine
