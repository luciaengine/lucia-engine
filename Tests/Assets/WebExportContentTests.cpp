// What a Web export ships from a project. The export script stages exactly the list the
// engine writes (StageWebExportContent), which is the desktop export's collection: the walk
// from the configured scenes plus the shippable-content filter, so a project's C# and C++
// sources and its Editor/ folders never reach a published web build (#2858); and its scenes
// ship as the desktop export ships them, without their editor-only components.

#include "Assets/AssetManager.h"
#include "Assets/AssetRegistry.h"
#include "Assets/RuntimeHumanoidProfile.h"
#include "Engine/Build/BuildPipeline.h"
#include "Engine/Build/MaterialVariantCookTool.h"
#include "Engine/GameUI/GameUIHost.h"
#include "TestTempDir.h"
#include "WebExportContent.h"

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <set>
#include <string>
#include <vector>

using namespace GameEngine;
namespace fs = std::filesystem;

namespace
{

void WriteTextFile(const fs::path& path, const std::string& text)
{
    fs::create_directories(path.parent_path());
    std::ofstream out(path, std::ios::binary);
    out << text;
}

} // namespace

TEST(WebExportContent, OnlyWhatTheScenesReachShipsWithoutSourcesEditorFoldersOrEditorOnlyComponents)
{
    const TestUtils::ScopedTempDir root{TestUtils::MakeUniqueTempDirectory("ge_web_export_content")};
    const fs::path projectAssets = root.Path() / "project" / "Assets";
    const fs::path editorAssets = root.Path() / "editor" / "Assets";
    WriteTextFile(projectAssets / "Textures" / "Rock.png", "PNGDATA");
    WriteTextFile(projectAssets / "Textures" / "Unused.png", "PNGDATA");
    WriteTextFile(projectAssets / "Scenes" / "Main.scene",
                  "[scene name=\"Main\" version=1]\n"
                  "[resource id=\"rock\" path=\"Textures/Rock.png\"]\n"
                  "\n"
                  "[entity id=\"e_1\"]\n"
                  "MeshRenderer.material = #rock\n"
                  "\n"
                  "[entity id=\"plan\"]\n"
                  "Markup.description = \"the team's private plan\"\n");
    WriteTextFile(projectAssets / "Scripts" / "Player.cs", "class Player {}");
    WriteTextFile(projectAssets / "Scripts" / "Native" / "AI.cpp", "int Think();");
    WriteTextFile(projectAssets / "Editor" / "MyTool.cs", "class MyTool {}");
    WriteTextFile(editorAssets / GameUIHost::kDefaultFontPath, "TTFDATA");
    WriteTextFile(editorAssets / kRuntimeHumanoidProfilePath, "{}");

    AssetManager assets;
    ASSERT_TRUE(assets.Initialize(projectAssets, nullptr, root.Path() / "project" / "AssetDatabase.assetdb",
                                  root.Path() / "project" / ".Cache" / "AssetDatabase"));
    AssetSourceDesc editorSource{};
    editorSource.Alias = std::string(kAssetSourceAliasEditor);
    editorSource.Root = editorAssets;
    editorSource.RegisterFileWatcher = false;
    ASSERT_TRUE(assets.RegisterSource(editorSource));
    assets.WaitForStartupScan(std::string(kAssetSourceAliasEditor));
    assets.WaitForStartupScan();

    BuildSettings settings;
    settings.scenes = {"Scenes/Main.scene"};
    const fs::path scratch = root.Path() / "scratch";
    std::vector<std::string> warnings;
    DesktopMaterialCookInputs cookInputs;
    std::string error;
    ASSERT_TRUE(StageWebExportContent(assets, settings, projectAssets, scratch, cookInputs, warnings, error)) << error;
    assets.Shutdown();

    std::ifstream in(scratch / kWebExportContentListName, std::ios::binary);
    const nlohmann::json list = nlohmann::json::parse(in);
    std::set<std::string> staged;
    fs::path sceneSource;
    for (const nlohmann::json& file : list.at("files"))
    {
        const fs::path source(file.at("source").get<std::string>());
        EXPECT_TRUE(fs::is_regular_file(source));
        staged.insert(file.at("path").get<std::string>());
        if (file.at("path") == "Assets/Scenes/Main.scene")
            sceneSource = source;
    }
    const std::set<std::string> expected = {
        "Assets/Scenes/Main.scene",
        "Assets/Textures/Rock.png",
        std::string("Assets/") + GameUIHost::kDefaultFontPath,
        std::string("Assets/") + kRuntimeHumanoidProfilePath,
    };
    EXPECT_EQ(staged, expected);

    // The scene ships stripped, not as authored: the mark-up's note stays in the project.
    std::ifstream sceneIn(sceneSource, std::ios::binary);
    const std::string shipped((std::istreambuf_iterator<char>(sceneIn)), std::istreambuf_iterator<char>());
    EXPECT_NE(shipped.find("MeshRenderer.material"), std::string::npos) << shipped;
    EXPECT_EQ(shipped.find("the team's private plan"), std::string::npos) << shipped;
}

TEST(WebExportContent, AnAlwaysFolderShipsAndANeverChainFailsTheExport)
{
    const TestUtils::ScopedTempDir root{TestUtils::MakeUniqueTempDirectory("ge_web_export_ship_rules")};
    const fs::path projectAssets = root.Path() / "project" / "Assets";
    const fs::path editorAssets = root.Path() / "editor" / "Assets";
    WriteTextFile(projectAssets / "Textures" / "Rock.png", "PNGDATA");
    WriteTextFile(projectAssets / "Scenes" / "Main.scene",
                  "[scene name=\"Main\" version=1]\n"
                  "[resource id=\"rock\" path=\"Textures/Rock.png\"]\n"
                  "\n"
                  "[entity id=\"e_1\"]\n"
                  "MeshRenderer.material = #rock\n");
    WriteTextFile(projectAssets / "Data" / "units.json", "{}");
    WriteTextFile(editorAssets / GameUIHost::kDefaultFontPath, "TTFDATA");
    WriteTextFile(editorAssets / kRuntimeHumanoidProfilePath, "{}");

    AssetManager assets;
    ASSERT_TRUE(assets.Initialize(projectAssets, nullptr, root.Path() / "project" / "AssetDatabase.assetdb",
                                  root.Path() / "project" / ".Cache" / "AssetDatabase"));
    AssetSourceDesc editorSource{};
    editorSource.Alias = std::string(kAssetSourceAliasEditor);
    editorSource.Root = editorAssets;
    editorSource.RegisterFileWatcher = false;
    ASSERT_TRUE(assets.RegisterSource(editorSource));
    assets.WaitForStartupScan(std::string(kAssetSourceAliasEditor));
    assets.WaitForStartupScan();
    ASSERT_TRUE(assets.GetRegistry().SetSourceFolderShipRule(kAssetSourceAliasProject, "Data", "always"));

    BuildSettings settings;
    settings.scenes = {"Scenes/Main.scene"};
    const fs::path scratch = root.Path() / "scratch";
    std::vector<std::string> warnings;
    DesktopMaterialCookInputs cookInputs;
    std::string error;
    ASSERT_TRUE(StageWebExportContent(assets, settings, projectAssets, scratch, cookInputs, warnings, error)) << error;
    std::set<std::string> staged;
    {
        std::ifstream in(scratch / kWebExportContentListName, std::ios::binary);
        const nlohmann::json list = nlohmann::json::parse(in);
        for (const nlohmann::json& file : list.at("files"))
            staged.insert(file.at("path").get<std::string>());
    }
    EXPECT_EQ(staged.count("Assets/Data/units.json"), 1u) << testing::PrintToString(staged);

    ASSERT_TRUE(assets.GetRegistry().SetSourceFolderShipRule(kAssetSourceAliasProject, "Textures", "never"));
    EXPECT_FALSE(StageWebExportContent(assets, settings, projectAssets, scratch, cookInputs, warnings, error));
    EXPECT_EQ(error, "Textures/Rock.png is set to Never ship (from its folder Textures/), but a shipped asset "
                     "uses it: Scenes/Main.scene → Textures/Rock.png. Remove the reference, or change the rule.");
    assets.Shutdown();
}

TEST(WebExportContent, AStandWhoseArchiveIsNotValidStopsTheExport)
{
    const TestUtils::ScopedTempDir root{TestUtils::MakeUniqueTempDirectory("ge_web_export_forest")};
    const fs::path projectAssets = root.Path() / "project" / "Assets";
    const fs::path editorAssets = root.Path() / "editor" / "Assets";
    WriteTextFile(projectAssets / "Forests" / "Broken.geforest", "not a forest");
    WriteTextFile(editorAssets / GameUIHost::kDefaultFontPath, "TTFDATA");
    WriteTextFile(editorAssets / kRuntimeHumanoidProfilePath, "{}");

    AssetManager assets;
    ASSERT_TRUE(assets.Initialize(projectAssets, nullptr, root.Path() / "project" / "AssetDatabase.assetdb",
                                  root.Path() / "project" / ".Cache" / "AssetDatabase"));
    AssetSourceDesc editorSource{};
    editorSource.Alias = std::string(kAssetSourceAliasEditor);
    editorSource.Root = editorAssets;
    editorSource.RegisterFileWatcher = false;
    ASSERT_TRUE(assets.RegisterSource(editorSource));
    assets.WaitForStartupScan(std::string(kAssetSourceAliasEditor));
    assets.WaitForStartupScan();
    const GUID archive = assets.GetRegistry().GetAssetGUID(projectAssets / "Forests" / "Broken.geforest");
    ASSERT_FALSE(archive.IsNull());
    WriteTextFile(projectAssets / "Scenes" / "Forest.scene",
                  "[scene name=\"Forest\" version=1]\n\n[entity id=\"e_stand\"]\n"
                  "ForestStand.Archive = \"" + archive.ToString() + "\"\n");
    ASSERT_TRUE(assets.GetRegistry().RegisterAsset(projectAssets / "Scenes" / "Forest.scene"));

    BuildSettings settings;
    settings.scenes = {"Scenes/Forest.scene"};
    std::vector<std::string> warnings;
    DesktopMaterialCookInputs cookInputs;
    std::string error;
    EXPECT_FALSE(StageWebExportContent(assets, settings, projectAssets, root.Path() / "scratch", cookInputs, warnings, error));
    EXPECT_NE(error.find("Scene 'Scenes/Forest.scene', entity 'e_stand': the Forest Stand archive "
                         "'Forests/Broken.geforest' is not valid"),
              std::string::npos)
        << error;
    assets.Shutdown();
}

TEST(WebExportContent, PublishesTheShippedModelsPhysicalDocumentsAndMeshLayouts)
{
    const TestUtils::ScopedTempDir root{TestUtils::MakeUniqueTempDirectory("ge_web_imported_material_cook")};
    const fs::path projectAssets = root.Path() / "project" / "Assets";
    const fs::path editorAssets = root.Path() / "editor" / "Assets";
    WriteTextFile(projectAssets / "Models" / "Lit.gltf", R"gltf({
        "asset":{"version":"2.0"},
        "scene":0, "scenes":[{"nodes":[0]}], "nodes":[{"mesh":0}],
        "extensionsUsed":["KHR_materials_sheen","KHR_materials_clearcoat","KHR_texture_transform"],
        "materials":[{"name":"Fabric","extensions":{
            "KHR_materials_sheen":{"sheenColorFactor":[1,0.5,0.25],"sheenRoughnessFactor":0.4,
                "sheenColorTexture":{"index":0,"texCoord":1}},
            "KHR_materials_clearcoat":{"clearcoatFactor":1,"clearcoatNormalTexture":{"index":1,"texCoord":1,
                "extensions":{"KHR_texture_transform":{"offset":[0.25,0.5]}}}}
        }}],
        "images":[{"uri":"data:image/png;base64,AA=="},{"uri":"data:image/png;base64,AA=="}],
        "textures":[{"source":0},{"source":1}],
        "meshes":[{"primitives":[{"attributes":{"POSITION":0,"TEXCOORD_0":1,"TEXCOORD_1":1},
                                   "indices":2,"material":0}]}],
        "buffers":[{"byteLength":66,"uri":"data:application/octet-stream;base64,AAAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAAAAAAAAgD8AAAAAAAAAAAAAAAAAAIA/AAAAAAAAAAAAAIA/AAABAAIA"}],
        "bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":36},
                       {"buffer":0,"byteOffset":36,"byteLength":24},
                       {"buffer":0,"byteOffset":60,"byteLength":6}],
        "accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3","min":[0,0,0],"max":[1,1,0]},
                     {"bufferView":1,"componentType":5126,"count":3,"type":"VEC2"},
                     {"bufferView":2,"componentType":5123,"count":3,"type":"SCALAR"}]
    })gltf");
    WriteTextFile(projectAssets / "Scenes" / "Main.scene",
                  "[scene name=\"Main\" version=1]\n"
                  "[resource id=\"fabric\" path=\"Models/Lit.gltf\"]\n"
                  "[entity id=\"fabric_entity\"]\n"
                  "MeshRenderer.meshAsset = #fabric\n");
    WriteTextFile(editorAssets / GameUIHost::kDefaultFontPath, "TTFDATA");
    WriteTextFile(editorAssets / kRuntimeHumanoidProfilePath, "{}");

    AssetManager assets;
    ASSERT_TRUE(assets.Initialize(projectAssets, nullptr, root.Path() / "project" / "AssetDatabase.assetdb",
                                  root.Path() / "project" / ".Cache" / "AssetDatabase"));
    AssetSourceDesc editorSource{};
    editorSource.Alias = std::string(kAssetSourceAliasEditor);
    editorSource.Root = editorAssets;
    editorSource.RegisterFileWatcher = false;
    ASSERT_TRUE(assets.RegisterSource(editorSource));
    assets.WaitForStartupScan(std::string(kAssetSourceAliasEditor));
    assets.WaitForStartupScan();

    BuildSettings settings;
    settings.projectRoot = projectAssets.parent_path();
    settings.scenes = {"Scenes/Main.scene"};
    const fs::path scratch = root.Path() / "scratch";
    fs::create_directories(scratch);
    DesktopMaterialCookInputs cookInputs;
    std::vector<std::string> warnings;
    std::string error;
    ASSERT_TRUE(StageWebExportContent(assets, settings, projectAssets, scratch, cookInputs, warnings, error)) << error;
    ASSERT_EQ(cookInputs.ImportedMaterials, scratch / "imported-materials.json");
    ASSERT_EQ(cookInputs.MeshLayouts, scratch / "mesh-layouts.txt");

    const auto documents = ReadImportedMaterialCookDocuments(cookInputs.ImportedMaterials, error);
    ASSERT_EQ(documents.size(), 1u) << error;
    EXPECT_TRUE(IsImportedPhysicalMaterialName(documents.front().Name));
    EXPECT_EQ(documents.front().Document.materialName, "Fabric");
    EXPECT_FLOAT_EQ(std::get<float>(documents.front().Document.properties.at("sheenRoughness")), 0.4f);
    const auto& transforms = documents.front().Document.textureTransforms;
    const auto sheen = transforms.find("gltfSheenColorMap");
    ASSERT_NE(sheen, transforms.end());
    EXPECT_FLOAT_EQ(sheen->second[3], 1.0f);
    const auto coatNormal = transforms.find("coatNormalMap");
    ASSERT_NE(coatNormal, transforms.end());
    EXPECT_FLOAT_EQ(coatNormal->second[2], 0.25f);
    EXPECT_FLOAT_EQ(coatNormal->second[3], 1.0f);
    EXPECT_FLOAT_EQ(coatNormal->second[6], 0.5f);
    const auto pairs = ReadMeshLayoutPairsFile(cookInputs.MeshLayouts, error);
    ASSERT_FALSE(pairs.empty()) << error;
    EXPECT_EQ(pairs.front().Material, documents.front().Name);

    const fs::path blockedScratch = root.Path() / "blocked";
    WriteTextFile(blockedScratch / "imported-materials.json" / "existing.file", "keep");
    DesktopMaterialCookInputs blockedInputs;
    EXPECT_FALSE(StageWebExportContent(assets, settings, projectAssets, blockedScratch, blockedInputs, warnings, error));
    EXPECT_NE(error.find("imported material documents"), std::string::npos) << error;
    assets.Shutdown();
}
