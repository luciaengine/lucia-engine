#pragma once

#include "Assets/ModelAsset.h"
#include "Mathematics/Geometry.h"
#include "Mathematics/Vector3.h"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace GameEngine::ProcThreeTree
{

inline constexpr const char* kPackageAlias = "procthreetree";
inline constexpr const char* kPluginId = "com.lucia.procthreetree";

struct CatalogEntry
{
    int32_t Id = 0;
    std::string Name;
    std::string Alias;
    std::string BotanicalName;
    std::string Kind;
    std::string Type;
    bool IsTree = false;
    bool IsCard = false;
    std::vector<std::string> Regions;
    std::vector<std::string> Habitats;
    std::vector<std::string> Traits;
    std::vector<std::string> Tags;
    std::vector<std::string> Variants;
};

struct CatalogCollectionInfo
{
    std::string Id;
    std::string Label;
    std::string Group;
    uint32_t Count = 0;
};

struct CatalogMeta
{
    uint32_t Total = 0;
    std::vector<std::string> Kinds;
    std::vector<CatalogCollectionInfo> Collections;
    std::vector<std::string> HangingPlants;
    std::vector<std::string> GrassPresets;
    std::vector<std::string> ShaderPresets;
};

struct CatalogFilterQuery
{
    std::string Search;
    std::string Kind;
    std::string Variant;
    std::string Category;
    std::string Sort = "default";
    std::vector<std::string> Tags;
    std::vector<std::string> Favourites;
    bool OnlyFavourites = false;
    uint32_t Offset = 0;
    uint32_t Limit = 0;
};

struct CatalogFilterResult
{
    uint32_t Total = 0;
    std::vector<CatalogEntry> Items;
};

struct InspectorOption
{
    std::string Value;
    std::string Label;
};

struct InspectorField
{
    std::string Type; // "slider", "int", "choice", "color", "toggle", "info"
    std::string Key;
    std::string Label;
    std::string Unit;
    std::string StringValue;
    double NumberValue = 0.0;
    double Min = 0.0;
    double Max = 1.0;
    double Step = 0.01;
    double Scale = 1.0;
    bool BoolValue = false;
    std::vector<InspectorOption> Options;
};

struct InspectorSection
{
    std::string Id;
    std::string Title;
    bool Open = true;
    std::vector<InspectorField> Fields;
};

struct InspectorTab
{
    std::string Id;
    std::string Label;
    std::vector<InspectorSection> Sections;
};

struct InspectorDescriptor
{
    int32_t CatalogId = -1;
    std::string Species;
    std::string BotanicalName;
    std::string Kind;
    int32_t Seed = 334;
    bool IsCard = false;
    bool IsRock = false;
    bool IsNature = false;
    bool IsRigid = false;
    bool HasPhenology = false;
    bool HasCutWood = false;
    bool HasShaderGraph = false;
    std::string RecipeJson;
    std::vector<InspectorTab> Tabs;
};

struct GeneratedMip
{
    uint32_t Width = 0;
    uint32_t Height = 0;
    std::vector<uint8_t> Data; // RGBA8
};

struct GeneratedTexture
{
    std::string Name;
    uint32_t Width = 0;
    uint32_t Height = 0;
    bool Srgb = false;
    bool Repeat = false;
    std::vector<GeneratedMip> Mips;
};

struct GeneratedTextureSet
{
    GeneratedTexture Albedo;
    GeneratedTexture Normal;
    GeneratedTexture Orm;     // R=AO, G=Roughness, B=Metallic, A=Height
    GeneratedTexture Scatter; // Leaf translucency / soil wet albedo / water crest scatter

    bool HasData() const { return !Albedo.Mips.empty() && Albedo.Width > 0 && Albedo.Height > 0; }
};

struct MaterialParams
{
    float LeafTransmission = 1.0f;
    float UndersideMix = 0.0f;
    std::array<float, 3> UnderColour = {1.0f, 1.0f, 1.0f};
    float BarkDepth = 0.011f;
    float AlphaCutoff = 0.43f;
    float LeafOpacity = 1.0f;
    bool BothFaces = false;
    bool IsRock = false;
    bool IsNature = false;
    bool IsRigid = false;
    bool IsCard = false;
    bool IsMineral = false;
    bool DisableLeafFlutter = false;
    float MineralClarity = 0.0f;
    float MineralPages = 0.0f;
    float MineralFacets = 0.0f;
    bool HasVertexColorsWood = false;
    bool HasVertexColorsFoliage = false;
    bool HasCutWood = false;
    float Height = 10.0f;
    bool Unlit = false;
    bool PixelArt = false;
    bool FixedBase = false;
    bool CustomPalette = false;
    // 0 = apply undersideMix to all backfaces; 1 = skip on petal tiles (v >= 0.5);
    // 2 = closeup tree mesh (skip on petal tiles v >= 0.5 && u >= 0.5).
    float PetalUvMode = 0.0f;
};

struct CapsuleCollider
{
    std::string Part; // "trunk" or "branch"
    Mathematics::Vector3 Start{0.0f, 0.0f, 0.0f};
    Mathematics::Vector3 End{0.0f, 1.0f, 0.0f};
    float Radius = 0.1f;
};

struct GenerationStats
{
    uint32_t Leaves = 0;
    uint32_t WoodVertices = 0;
    uint32_t WoodTriangles = 0;
    uint32_t FoliageVertices = 0;
    uint32_t FoliageTriangles = 0;
    uint32_t TotalTriangles = 0;
    uint32_t LodCount = 0;
};

struct GenerationOptions
{
    bool GenerateLODs = true;
    std::string LodProfile = "balanced";
    bool GenerateColliders = true;
    std::string ColliderMode = "trunk";
    bool GenerateMaps = true;
    bool AnimatePlantCycle = false;
};

/// Vertex attribute packing used by ProcThreeTree shaders:
///   Wood:    UV0 = bark UV, UV1 = joint.xy, Color0 = (joint.z, youngSkin, rootPin, 1.0)
///            (When the upstream mesh has vertex colors, e.g. rocks/nature, Color0 holds RGBA vertex color.)
///   Foliage: UV0 = leaf UV, UV1 = _wind.xy (base-to-tip weight, phase),
///            Color0 = RGBA vertex color when present (flowers/fruit/epiphytes), else (_wind.z, _wind.w, 0, 1).
struct GeneratedAsset
{
    std::string Species;
    std::string Kind;
    std::string RecipeJson;
    Mesh Wood;
    Mesh CutWood;
    Mesh Foliage;
    Mesh Combined;
    Mathematics::BoundingBox Bounds{};
    GeneratedTextureSet BarkMaps;
    GeneratedTextureSet LeafMaps;
    GeneratedTextureSet CutMaps;
    std::vector<CapsuleCollider> Colliders;
    MaterialParams MatParams;
    GenerationStats Stats;
    std::string Backend;
    bool PbrFinished = false;
};

struct DescribeResult
{
    std::string Species;
    std::string RecipeJson;
    std::vector<std::string> Interpretation;
};

struct ForestPlacement
{
    std::string Species;
    int32_t Seed = 0;
    std::string Variant;
    Mathematics::Vector3 Position{0.0f, 0.0f, 0.0f};
    float RotationY = 0.0f;
    float Scale = 1.0f;
    std::string RecipeJson;
};

struct ForestPlanResult
{
    int32_t Seed = 734;
    std::vector<ForestPlacement> Placements;
};

struct ShaderPresetInfo
{
    std::string Id;
    std::string Name;
    std::string GraphJson;
};

struct HangingPlantAsset
{
    Mesh Foliage;
    GeneratedTextureSet LeafMaps;
    Mathematics::BoundingBox Bounds{};
    uint32_t Leaves = 0;
    uint32_t Flowers = 0;
    uint32_t Triangles = 0;
};

struct GrassTileAsset
{
    Mesh Ground;
    Mesh Foliage;
    GeneratedTextureSet GroundMaps;
    Mathematics::BoundingBox Bounds{};
    uint32_t Blades = 0;
    uint32_t Triangles = 0;
};

struct ExportResult
{
    std::string Format;
    std::string Text;
    std::string Mtl;
    GeneratedTextureSet BarkMaps;
    GeneratedTextureSet LeafMaps;
};

} // namespace GameEngine::ProcThreeTree
