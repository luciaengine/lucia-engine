#include <gtest/gtest.h>

#include "Assets/AssetManager.h"
#include "Assets/MaterialAsset.h"
#include "Engine/Build/AssetCollector.h"
#include "Engine/Build/GameConfig.h"
#include "Engine/Build/VirtualMaterialPackageCook.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/VirtualMaterial/VirtualMaterialAssetCook.h"
#include "Engine/Rendering/VirtualMaterial/VirtualMaterialProjectSettings.h"
#include "Engine/Rendering/VirtualMaterial/VirtualMaterialRenderFeature.h"
#include "FileSystem/SharedFileRead.h"
#include "PageStreaming/VirtualMaterial/VirtualMaterialCooker.h"
#include "PageStreaming/VirtualMaterial/VirtualMaterialTypes.h"
#include "ProceduralMaterial/MaterialGraphPresets.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Materials/MaterialBuildService.h"
#include "Rendering/Materials/MaterialDocument.h"
#include "Rendering/Materials/Shader/ShaderVariantKey.h"
#include "Rendering/ShaderCache/ShaderPackageIO.h"
#include "StagedTestPaths.h"
#include "TestDeviceHelper.h"
#include "TestTempDir.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace
{
namespace fs = std::filesystem;
using namespace GameEngine;
using namespace GameEngine::Engine::Renderer;
using namespace GameEngine::Rendering;

std::vector<uint8_t> MakeSolidRgbaTga(uint16_t width, uint16_t height, uint8_t r, uint8_t g,
                                      uint8_t b, uint8_t a)
{
    std::vector<uint8_t> bytes(18, 0);
    bytes[2] = 2;
    bytes[12] = static_cast<uint8_t>(width & 0xffu);
    bytes[13] = static_cast<uint8_t>(width >> 8u);
    bytes[14] = static_cast<uint8_t>(height & 0xffu);
    bytes[15] = static_cast<uint8_t>(height >> 8u);
    bytes[16] = 32;
    bytes[17] = 0x28;
    bytes.reserve(18 + static_cast<size_t>(width) * height * 4u);
    for (uint32_t i = 0; i < static_cast<uint32_t>(width) * height; ++i)
    {
        bytes.push_back(b);
        bytes.push_back(g);
        bytes.push_back(r);
        bytes.push_back(a);
    }
    return bytes;
}

void WriteBytesFile(const fs::path& path, const std::vector<uint8_t>& bytes)
{
    std::error_code ec;
    fs::create_directories(path.parent_path(), ec);
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    ASSERT_TRUE(out.is_open()) << "Failed to open " << path.string();
    out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    ASSERT_TRUE(out.good()) << "Failed writing " << path.string();
}

void WriteTextFile(const fs::path& path, const std::string& text)
{
    std::error_code ec;
    fs::create_directories(path.parent_path(), ec);
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    ASSERT_TRUE(out.is_open()) << "Failed to open " << path.string();
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
    ASSERT_TRUE(out.good()) << "Failed writing " << path.string();
}

const DescriptorBindingMeta* FindSet0Binding(const ShaderMeta& meta, uint32_t bindingIndex)
{
    for (const DescriptorSetMeta& set : meta.Sets)
    {
        if (set.Set != 0u)
            continue;
        for (const DescriptorBindingMeta& binding : set.Bindings)
        {
            if (binding.Binding == bindingIndex)
                return &binding;
        }
    }
    return nullptr;
}

} // namespace

TEST(VirtualMaterialEcosystemTests, VirtualMaterialProjectSettingsRoundTripAndApplyToFeature)
{
    TestUtils::ScopedTempDir temp{TestUtils::MakeUniqueTempDirectory("vmat_settings")};

    VirtualMaterialProjectSettings settings{};
    settings.PoolBudgetMB = 128u;
    settings.Encoding = PageStreaming::VirtualMaterialEncoding::Rgba8;
    settings.SharePoolPerWorld = false;
    settings.MipBias = -0.5f;
    settings.MipFadeDurationSeconds = 0.25f;
    settings.DebugMode = VirtualMaterialDebugMode::PageBorders;

    nlohmann::json rendering = nlohmann::json::object();
    settings.WriteTo(rendering);
    const VirtualMaterialProjectSettings parsed = VirtualMaterialProjectSettings::ReadFrom(rendering);
    EXPECT_EQ(parsed, settings);

    GameConfig cfg{};
    cfg.virtualMaterials = settings;
    const fs::path cfgPath = temp.Path() / "game.config";
    ASSERT_TRUE(SaveGameConfig(cfgPath, cfg));
    const GameConfig reloadedCfg = LoadGameConfig(cfgPath);
    EXPECT_EQ(reloadedCfg.virtualMaterials, settings);

    std::unique_ptr<IDevice> device = CreateVulkanDeviceFast();
    if (!device)
        GTEST_SKIP() << "Vulkan device unavailable";

    RenderServices services{};
    ASSERT_TRUE(services.Initialize(device.get()));
    const fs::path fakeAssets = temp.Path() / "Assets";
    std::error_code ec;
    fs::create_directories(fakeAssets, ec);

    settings.ApplyTo(services, fakeAssets);

    const auto* vm = services.GetFeature<VirtualMaterialRenderFeature>();
    ASSERT_NE(vm, nullptr);
    EXPECT_EQ(vm->DefaultBudget().MaterialTextureBudgetBytes,
              settings.ToPoolBudget().MaterialTextureBudgetBytes);
    EXPECT_FALSE(vm->DefaultWorldPoolSharing());
    EXPECT_EQ(vm->DefaultDebugMode(), VirtualMaterialDebugMode::PageBorders);
    EXPECT_FLOAT_EQ(vm->DefaultMipBias(), -0.5f);
    EXPECT_FLOAT_EQ(vm->DefaultMipFadeDurationSeconds(), 0.25f);

    services.Shutdown();
}

TEST(VirtualMaterialEcosystemTests, StageVirtualMaterialBundleCooksCreatesAndReusesVmatInBuildOutput)
{
    TestUtils::ScopedTempDir temp{TestUtils::MakeUniqueTempDirectory("vmat_pkg_cook")};
    const fs::path sourceRoot = temp.Path() / "Project";
    const fs::path assetsRoot = sourceRoot / "Assets";
    const fs::path contentRoot = temp.Path() / "PackageContent";

    const GUID texGuid = GUID::Derive(GUID::Null(), "vmat-ecosystem-albedo");
    const GUID matGuid = GUID::Derive(GUID::Null(), "vmat-ecosystem-mat");
    const fs::path texPath = assetsRoot / "Textures" / "bricks_albedo.tga";
    const fs::path matPath = assetsRoot / "Materials" / "bricks.material";

    WriteBytesFile(texPath, MakeSolidRgbaTga(8, 8, 190, 95, 70, 255));

    MaterialDocument matDoc{};
    matDoc.materialName = "Bricks";
    matDoc.lightingModel = "StandardPBR";
    matDoc.virtualMaterialBundle = "Materials/bricks.vmat";
    matDoc.virtualMaterialBundleId = 77u;
    matDoc.textures["albedoMap"] = texGuid.ToString();
    matDoc.texturePaths["albedoMap"] = "Textures/bricks_albedo.tga";
    WriteTextFile(matPath, SerializeMaterialDocument(matDoc).dump(2));

    AssetManager manager;
    ASSERT_TRUE(manager.Initialize());

    AssetManifest manifest;
    manifest.entries.push_back({texGuid, AssetType::Texture, texPath,
                                fs::path("Assets") / "Textures" / "bricks_albedo.tga", 0, "project"});
    manifest.entries.push_back({matGuid, AssetType::Material, matPath,
                                fs::path("Assets") / "Materials" / "bricks.material", 0, "project"});

    VirtualMaterialPackageCookStats firstStats{};
    std::string cookError;
    ASSERT_TRUE(StageVirtualMaterialBundleCooks(contentRoot, manifest, manager.GetRegistry(),
                                               {}, firstStats, cookError))
        << cookError;
    EXPECT_EQ(firstStats.MaterialsChecked, 1u);
    EXPECT_EQ(firstStats.BundlesCooked, 1u);
    EXPECT_EQ(firstStats.BundlesReused, 0u);

    const fs::path stagedVmat = contentRoot / "Assets" / "Materials" / "bricks.vmat";
    EXPECT_TRUE(fs::exists(stagedVmat));

    PageStreaming::VirtualMaterialBundleHeader header{};
    std::string headerErr;
    ASSERT_TRUE(PageStreaming::ReadVirtualMaterialBundleHeaderFromFile(stagedVmat, header, headerErr))
        << headerErr;
    EXPECT_EQ(header.BundleId, 77u);
    EXPECT_EQ(header.BaseWidth, 8u);
    EXPECT_EQ(header.BaseHeight, 8u);

    VirtualMaterialPackageCookStats secondStats{};
    ASSERT_TRUE(StageVirtualMaterialBundleCooks(contentRoot, manifest, manager.GetRegistry(),
                                               {}, secondStats, cookError))
        << cookError;
    EXPECT_EQ(secondStats.MaterialsChecked, 1u);
    EXPECT_EQ(secondStats.BundlesCooked, 0u);
    EXPECT_EQ(secondStats.BundlesReused, 1u);

    // Flipping virtualMaterialWrapMode to Repeat invalidates cache and re-cooks .vmat with Repeat.
    matDoc.virtualMaterialWrapMode = MaterialVirtualWrapMode::Repeat;
    WriteTextFile(matPath, SerializeMaterialDocument(matDoc).dump(2));
    VirtualMaterialPackageCookStats thirdStats{};
    ASSERT_TRUE(StageVirtualMaterialBundleCooks(contentRoot, manifest, manager.GetRegistry(),
                                               {}, thirdStats, cookError))
        << cookError;
    EXPECT_EQ(thirdStats.BundlesCooked, 1u);
    PageStreaming::VirtualMaterialBundleHeader repeatHeader{};
    ASSERT_TRUE(
        PageStreaming::ReadVirtualMaterialBundleHeaderFromFile(stagedVmat, repeatHeader, headerErr))
        << headerErr;
    EXPECT_EQ(repeatHeader.WrapMode, PageStreaming::VirtualMaterialWrapMode::Repeat);

    manager.Shutdown();
}

TEST(VirtualMaterialEcosystemTests, StandardPbrExtendedVariantCompilesWithVirtualMaterialTextures)
{
    TestUtils::ScopedTempDir temp{TestUtils::MakeUniqueTempDirectory("vmat_pbr_ext")};

    MaterialDocument doc{};
    doc.materialName = "StandardPbrExtendedVmProbe";
    doc.lightingModel = "StandardPBR";
    doc.surfaceShader = "Surfaces/standard_pbr_extended.glsl";

    MaterialBuildContext ctx{};
    ctx.AdapterShaderDir = TestPaths::StagedRenderingShadersDir();
    ctx.CacheRoot = temp.Path() / "Cache";

    const fs::path materialPath =
        TestPaths::StagedEngineAssetsDir() / "Materials" / "StandardPbrExtendedVmProbe.material";
    const MaterialKeyword keywords = MaterialKeyword::ForwardPlus | MaterialKeyword::Shadows |
                                     MaterialKeyword::VirtualMaterialTextures;
    const MaterialBuildResult result = BuildMaterialToShaderPackage(
        doc, materialPath, "StandardPbrExtendedVmProbe", ctx, ShaderSourceKind::SpirV, keywords);

    for (const auto& e : result.errors)
    {
        if (e.find("shaderc is not available") != std::string::npos)
            GTEST_SKIP() << "shaderc not built into this target";
    }
    for (const auto& e : result.errors)
        ADD_FAILURE() << "Build error: " << e;

    ASSERT_TRUE(result.success);
    ASSERT_NE(result.package, nullptr);
    EXPECT_FALSE(result.package->stageBytes.at("fs").empty());

    const ShaderMeta& meta = result.package->meta;
    const DescriptorBindingMeta* b73 = FindSet0Binding(meta, 73u);
    const DescriptorBindingMeta* b74 = FindSet0Binding(meta, 74u);
    const DescriptorBindingMeta* b75 = FindSet0Binding(meta, 75u);
    const DescriptorBindingMeta* b76 = FindSet0Binding(meta, 76u);
    const DescriptorBindingMeta* b77 = FindSet0Binding(meta, 77u);
    ASSERT_NE(b73, nullptr);
    ASSERT_NE(b74, nullptr);
    ASSERT_NE(b75, nullptr);
    ASSERT_NE(b76, nullptr);
    ASSERT_NE(b77, nullptr);
    EXPECT_EQ(b73->Name, "VirtualMaterialPageTableBuffer");
    EXPECT_EQ(b74->Name, "ge_virtualMaterialColorPoolTex");
    EXPECT_EQ(b75->Name, "ge_virtualMaterialNormalPoolTex");
    EXPECT_EQ(b76->Name, "ge_virtualMaterialOrmPoolTex");
    EXPECT_EQ(b77->Name, "ge_virtualMaterialSampler");
}

TEST(VirtualMaterialEcosystemTests, DdgiHwTraceShaderCompilesWithVirtualMaterialBindings)
{
    const fs::path shaderPkg = TestPaths::StagedRoot() / "Shaders" / "ddgi_trace_hw.shaderpkg";
    ASSERT_TRUE(fs::exists(shaderPkg)) << "Missing staged shader package: " << shaderPkg.string();

    ShaderPackage pkg{};
    std::string err;
    ASSERT_TRUE(LoadShaderPkg(shaderPkg.string(), ShaderSourceKind::SpirV, pkg, &err)) << err;
    ASSERT_TRUE(pkg.stageBytes.find("cs") != pkg.stageBytes.end());
    EXPECT_FALSE(pkg.stageBytes.at("cs").empty());

    const DescriptorBindingMeta* b20 = FindSet0Binding(pkg.meta, 20u);
    const DescriptorBindingMeta* b21 = FindSet0Binding(pkg.meta, 21u);
    const DescriptorBindingMeta* b22 = FindSet0Binding(pkg.meta, 22u);
    const DescriptorBindingMeta* b23 = FindSet0Binding(pkg.meta, 23u);
    const DescriptorBindingMeta* b24 = FindSet0Binding(pkg.meta, 24u);
    ASSERT_NE(b20, nullptr);
    ASSERT_NE(b21, nullptr);
    ASSERT_NE(b22, nullptr);
    ASSERT_NE(b23, nullptr);
    ASSERT_NE(b24, nullptr);
    EXPECT_EQ(b20->Name, "VirtualMaterialPageTableBuffer");
    EXPECT_EQ(b21->Name, "ge_virtualMaterialColorPoolTex");
    EXPECT_EQ(b22->Name, "ge_virtualMaterialNormalPoolTex");
    EXPECT_EQ(b23->Name, "ge_virtualMaterialOrmPoolTex");
    EXPECT_EQ(b24->Name, "ge_virtualMaterialSampler");
}

TEST(VirtualMaterialEcosystemTests, CookVirtualMaterialBundleDirectlyFromProceduralGraph)
{
    TestUtils::ScopedTempDir temp{TestUtils::MakeUniqueTempDirectory("vmat_proc_direct")};
    const fs::path graphPath = temp.Path() / "brick_wall.matgraph.json";
    const fs::path vmatPath = temp.Path() / "out" / "brick_wall.vmat";

    const ProceduralMaterial::MaterialGraphDocument graphDoc =
        ProceduralMaterial::BuildProceduralMaterialPreset(
            ProceduralMaterial::ProceduralMaterialPreset::BrickWall, 128u, 7u);
    WriteTextFile(graphPath, ProceduralMaterial::SerializeMaterialGraphJson(graphDoc));

    VirtualMaterialProceduralCookRequest req{};
    req.BundleId = 91u;
    req.GraphJsonPath = graphPath;
    req.OutputVmatPath = vmatPath;
    req.Encoding = PageStreaming::VirtualMaterialEncoding::Bc7Bc5;
    req.WrapMode = PageStreaming::VirtualMaterialWrapMode::Repeat;
    req.FallbackToRgba8 = true;
    req.Parallel = true;

    std::string err;
    ASSERT_TRUE(CookVirtualMaterialBundleFromProceduralGraphFile(req, err)) << err;
    ASSERT_TRUE(fs::exists(vmatPath));

    // Confirm zero intermediate PNG files were written anywhere inside the temp output directory.
    for (const auto& entry : fs::recursive_directory_iterator(temp.Path()))
    {
        EXPECT_NE(entry.path().extension(), ".png") << entry.path().string();
    }

    PageStreaming::VirtualMaterialBundleHeader hdr{};
    ASSERT_TRUE(PageStreaming::ReadVirtualMaterialBundleHeaderFromFile(vmatPath, hdr, err)) << err;
    EXPECT_EQ(hdr.BundleId, 91u);
    EXPECT_EQ(hdr.BaseWidth, 128u);
    EXPECT_EQ(hdr.BaseHeight, 128u);
    EXPECT_EQ(hdr.WrapMode, PageStreaming::VirtualMaterialWrapMode::Repeat);
    EXPECT_GE(hdr.MipCount, 1u);
    EXPECT_GE(hdr.Directory.size(), 1u);
}

TEST(VirtualMaterialEcosystemTests, StageVirtualMaterialBundleCooksSupportsProceduralGraphWithoutPngs)
{
    TestUtils::ScopedTempDir temp{TestUtils::MakeUniqueTempDirectory("vmat_proc_pkg")};
    const fs::path sourceRoot = temp.Path() / "Project";
    const fs::path assetsRoot = sourceRoot / "Assets";
    const fs::path contentRoot = temp.Path() / "PackageContent";

    const fs::path graphPath = assetsRoot / "Materials" / "Procedural" / "cobble.matgraph.json";
    const fs::path matPath = assetsRoot / "Materials" / "cobble.material";
    const GUID matGuid = GUID::Derive(GUID::Null(), "vmat-proc-mat");

    const ProceduralMaterial::MaterialGraphDocument graph64 =
        ProceduralMaterial::BuildProceduralMaterialPreset(
            ProceduralMaterial::ProceduralMaterialPreset::Cobblestone, 64u, 11u);
    WriteTextFile(graphPath, ProceduralMaterial::SerializeMaterialGraphJson(graph64));

    MaterialDocument defaultDoc{};
    EXPECT_FALSE(SerializeMaterialDocument(defaultDoc).contains("proceduralMaterialGraph"));

    MaterialDocument matDoc{};
    matDoc.materialName = "ProceduralCobble";
    matDoc.lightingModel = "StandardPBR";
    matDoc.proceduralMaterialGraph = "Materials/Procedural/cobble.matgraph.json";
    matDoc.virtualMaterialBundle = "Materials/cobble.vmat";
    matDoc.virtualMaterialBundleId = 88u;
    matDoc.virtualMaterialWrapMode = MaterialVirtualWrapMode::Repeat;
    const nlohmann::json serializedMat = SerializeMaterialDocument(matDoc);
    EXPECT_EQ(serializedMat.value("proceduralMaterialGraph", ""),
              "Materials/Procedural/cobble.matgraph.json");
    WriteTextFile(matPath, serializedMat.dump(2));

    ByteBuffer matRaw;
    ASSERT_TRUE(ReadFileBytesShared(matPath, matRaw));
    MaterialAsset parsedAsset(matGuid, matPath);
    ASSERT_TRUE(parsedAsset.LoadFromData(matRaw));
    EXPECT_EQ(parsedAsset.GetDocument().proceduralMaterialGraph,
              "Materials/Procedural/cobble.matgraph.json");

    AssetManager manager;
    ASSERT_TRUE(manager.Initialize());

    AssetManifest manifest;
    manifest.entries.push_back({matGuid, AssetType::Material, matPath,
                                fs::path("Assets") / "Materials" / "cobble.material", 0, "project"});

    VirtualMaterialPackageCookStats firstStats{};
    std::string cookError;
    ASSERT_TRUE(StageVirtualMaterialBundleCooks(contentRoot, manifest, manager.GetRegistry(), {},
                                                firstStats, cookError))
        << cookError;
    EXPECT_EQ(firstStats.MaterialsChecked, 1u);
    EXPECT_EQ(firstStats.BundlesCooked, 1u);
    EXPECT_EQ(firstStats.BundlesReused, 0u);

    const fs::path stagedVmat = contentRoot / "Assets" / "Materials" / "cobble.vmat";
    ASSERT_TRUE(fs::exists(stagedVmat));

    PageStreaming::VirtualMaterialBundleHeader hdr64{};
    std::string hdrErr;
    ASSERT_TRUE(PageStreaming::ReadVirtualMaterialBundleHeaderFromFile(stagedVmat, hdr64, hdrErr))
        << hdrErr;
    EXPECT_EQ(hdr64.BundleId, 88u);
    EXPECT_EQ(hdr64.BaseWidth, 64u);
    EXPECT_EQ(hdr64.BaseHeight, 64u);
    EXPECT_EQ(hdr64.WrapMode, PageStreaming::VirtualMaterialWrapMode::Repeat);

    VirtualMaterialPackageCookStats secondStats{};
    ASSERT_TRUE(StageVirtualMaterialBundleCooks(contentRoot, manifest, manager.GetRegistry(), {},
                                                secondStats, cookError))
        << cookError;
    EXPECT_EQ(secondStats.BundlesCooked, 0u);
    EXPECT_EQ(secondStats.BundlesReused, 1u);

    // Updating the procedural graph invalidates the staged cache and re-cooks directly at the new size.
    const ProceduralMaterial::MaterialGraphDocument graph128 =
        ProceduralMaterial::BuildProceduralMaterialPreset(
            ProceduralMaterial::ProceduralMaterialPreset::Cobblestone, 128u, 11u);
    WriteTextFile(graphPath, ProceduralMaterial::SerializeMaterialGraphJson(graph128));
    std::error_code ec;
    fs::last_write_time(graphPath, fs::last_write_time(stagedVmat) + std::chrono::seconds(2), ec);

    VirtualMaterialPackageCookStats thirdStats{};
    ASSERT_TRUE(StageVirtualMaterialBundleCooks(contentRoot, manifest, manager.GetRegistry(), {},
                                                thirdStats, cookError))
        << cookError;
    EXPECT_EQ(thirdStats.BundlesCooked, 1u);

    PageStreaming::VirtualMaterialBundleHeader hdr128{};
    ASSERT_TRUE(PageStreaming::ReadVirtualMaterialBundleHeaderFromFile(stagedVmat, hdr128, hdrErr))
        << hdrErr;
    EXPECT_EQ(hdr128.BaseWidth, 128u);
    EXPECT_EQ(hdr128.BaseHeight, 128u);

    manager.Shutdown();
}
