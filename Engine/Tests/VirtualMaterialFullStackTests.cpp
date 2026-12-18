#include <gtest/gtest.h>

#include "Assets/AssetManager.h"
#include "Assets/MaterialAsset.h"
#include "Engine/Rendering/AntiAliasingProjectSettings.h"
#include "Engine/Rendering/DDGIMaterialMapAtlas.h"
#include "Engine/Rendering/Material.h"
#include "Engine/Rendering/MaterialRegistry.h"
#include "Engine/Rendering/MaterialSystem.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/VirtualMaterial/VirtualMaterialAssetCook.h"
#include "Engine/Rendering/VirtualMaterial/VirtualMaterialBatchCook.h"
#include "Engine/Rendering/VirtualMaterial/VirtualMaterialProjectSettings.h"
#include "Engine/Rendering/VirtualMaterial/VirtualMaterialRenderFeature.h"
#include "Engine/Settings/PlayerSettings.h"
#include "Engine/Settings/PlayerSettingsHost.h"
#include "JobSystem/WorkStealingThreadPool.h"
#include "PageStreaming/VirtualMaterial/VirtualMaterialCooker.h"
#include "PageStreaming/VirtualMaterial/VirtualMaterialResidency.h"
#include "PageStreaming/VirtualMaterial/VirtualMaterialTypes.h"
#include "ProceduralMaterial/MaterialGraphPresets.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Materials/MaterialBuildService.h"
#include "Rendering/Materials/MaterialDocument.h"
#include "Rendering/Materials/Shader/ShaderVariantKey.h"
#include "Rendering/ShaderCache/ShaderPackageIO.h"
#include "Rendering/ShaderGraph/SgGraphCompiler.h"
#include "Rendering/ShaderGraph/SgNodeReflector.h"
#include "StagedTestPaths.h"
#include "TestDeviceHelper.h"
#include "TestTempDir.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

namespace
{
namespace fs = std::filesystem;
using namespace GameEngine;
using namespace GameEngine::Engine::Renderer;
using namespace GameEngine::PageStreaming;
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

CookedVirtualMaterialBundle CookSolidBundle(uint32_t bundleId, uint32_t width, uint32_t height,
                                            uint8_t r, uint8_t g, uint8_t b,
                                            VirtualMaterialEncoding encoding = VirtualMaterialEncoding::Rgba8)
{
    const size_t pixelCount = static_cast<size_t>(width) * height;
    std::vector<uint8_t> color(pixelCount * 4u, 255u);
    std::vector<uint8_t> normal(pixelCount * 4u, 0u);
    std::vector<uint8_t> orm(pixelCount * 4u, 0u);
    for (size_t i = 0; i < pixelCount; ++i)
    {
        color[i * 4u + 0u] = r;
        color[i * 4u + 1u] = g;
        color[i * 4u + 2u] = b;
        color[i * 4u + 3u] = 255u;

        normal[i * 4u + 0u] = 128u;
        normal[i * 4u + 1u] = 128u;
        normal[i * 4u + 2u] = 255u;
        normal[i * 4u + 3u] = 255u;

        orm[i * 4u + 0u] = 255u; // AO
        orm[i * 4u + 1u] = 140u; // Roughness
        orm[i * 4u + 2u] = 32u;  // Metallic
        orm[i * 4u + 3u] = 255u;
    }

    VirtualMaterialCookInput input{};
    input.BundleId = bundleId;
    input.Width = width;
    input.Height = height;
    input.ColorRgba8 = color;
    input.NormalRgba8 = normal;
    input.OrmRgba8 = orm;
    input.Encoding = encoding;
    input.WrapMode = VirtualMaterialWrapMode::Repeat;
    input.Parallel = false;

    CookedVirtualMaterialBundle cooked{};
    std::string err;
    EXPECT_TRUE(CookVirtualMaterialBundle(input, cooked, err)) << err;
    return cooked;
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

void ExpectSurfaceVmBindings(const ShaderMeta& meta)
{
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

void ExpectPathTraceVmBindings(const ShaderMeta& meta)
{
    const DescriptorBindingMeta* b40 = FindSet0Binding(meta, 40u);
    const DescriptorBindingMeta* b41 = FindSet0Binding(meta, 41u);
    const DescriptorBindingMeta* b42 = FindSet0Binding(meta, 42u);
    const DescriptorBindingMeta* b43 = FindSet0Binding(meta, 43u);
    const DescriptorBindingMeta* b44 = FindSet0Binding(meta, 44u);
    ASSERT_NE(b40, nullptr);
    ASSERT_NE(b41, nullptr);
    ASSERT_NE(b42, nullptr);
    ASSERT_NE(b43, nullptr);
    ASSERT_NE(b44, nullptr);
    EXPECT_EQ(b40->Name, "VirtualMaterialPageTableBuffer");
    EXPECT_EQ(b41->Name, "ge_virtualMaterialColorPoolTex");
    EXPECT_EQ(b42->Name, "ge_virtualMaterialNormalPoolTex");
    EXPECT_EQ(b43->Name, "ge_virtualMaterialOrmPoolTex");
    EXPECT_EQ(b44->Name, "ge_virtualMaterialSampler");
}

} // namespace

TEST(VirtualMaterialFullStackTests, JobSystemWiringAttachesAndDetachesCleanly)
{
    JobSystem::WorkStealingThreadPool pool(2u);
    VirtualMaterialRenderFeature feature;

    feature.SetJobSystem(&pool);
    EXPECT_EQ(feature.JobSystem(), &pool);

    feature.WaitForPendingFetches();
    feature.SetJobSystem(nullptr);
    EXPECT_EQ(feature.JobSystem(), nullptr);
}

TEST(VirtualMaterialFullStackTests, ReloadBundleFromFileUpdatesHeaderAndRefreshesPages)
{
    std::unique_ptr<IDevice> device = CreateVulkanDeviceFast();
    if (!device)
        GTEST_SKIP() << "Vulkan device unavailable";

    TestUtils::ScopedTempDir temp{TestUtils::MakeUniqueTempDirectory("vmat_hot_reload")};
    const fs::path vmatPath = temp.Path() / "live_brick.vmat";

    const CookedVirtualMaterialBundle initialBundle = CookSolidBundle(401u, 64u, 64u, 200u, 40u, 40u);
    WriteBytesFile(vmatPath, SerializeVirtualMaterialBundle(initialBundle));

    VirtualMaterialRenderFeature feature;
    feature.Initialize(device.get());

    const ViewId viewId{11u};
    VirtualMaterialPoolBudget budget{};
    budget.Encoding = VirtualMaterialEncoding::Rgba8;
    budget.MaterialTextureBudgetBytes = 32ull * 1024ull * 1024ull;
    ASSERT_TRUE(feature.ConfigureView(viewId, budget, 16u, 0u));

    uint32_t admittedId = 0u;
    ASSERT_TRUE(feature.AdmitBundleFromFile(viewId, vmatPath, 0u, &admittedId));
    EXPECT_EQ(admittedId, 401u);

    const VirtualMaterialResidencyManager* residencyBefore = feature.ViewResidency(viewId);
    ASSERT_NE(residencyBefore, nullptr);
    std::vector<uint32_t> wordsBefore;
    ASSERT_TRUE(residencyBefore->PageTables().PackBundleTableWords(401u, wordsBefore));
    ASSERT_GE(wordsBefore.size(), 8u);
    EXPECT_EQ(wordsBefore[4u], 64u);
    EXPECT_EQ(wordsBefore[5u], 64u);

    // Overwrite on disk with higher resolution bundle and reload live.
    const CookedVirtualMaterialBundle updatedBundle = CookSolidBundle(401u, 128u, 128u, 40u, 80u, 220u);
    WriteBytesFile(vmatPath, SerializeVirtualMaterialBundle(updatedBundle));

    EXPECT_EQ(feature.ReloadBundleFromFile(vmatPath), 1u);

    const VirtualMaterialResidencyManager* residencyAfter = feature.ViewResidency(viewId);
    ASSERT_NE(residencyAfter, nullptr);
    std::vector<uint32_t> wordsAfter;
    ASSERT_TRUE(residencyAfter->PageTables().PackBundleTableWords(401u, wordsAfter));
    ASSERT_GE(wordsAfter.size(), 8u);
    EXPECT_EQ(wordsAfter[4u], 128u);
    EXPECT_EQ(wordsAfter[5u], 128u);
}

TEST(VirtualMaterialFullStackTests, CookProjectVirtualMaterialBundlesCooksReusesAndReloads)
{
    TestUtils::ScopedTempDir temp{TestUtils::MakeUniqueTempDirectory("vmat_batch_cook")};
    const fs::path projectRoot = temp.Path() / "Project";
    const fs::path assetsRoot = projectRoot / "Assets";

    // Procedural graph material
    const fs::path graphPath = assetsRoot / "Materials" / "Procedural" / "cobble.matgraph.json";
    const ProceduralMaterial::MaterialGraphDocument graphDoc =
        ProceduralMaterial::BuildProceduralMaterialPreset(
            ProceduralMaterial::ProceduralMaterialPreset::Cobblestone, 64u, 3u);
    WriteTextFile(graphPath, ProceduralMaterial::SerializeMaterialGraphJson(graphDoc));

    MaterialDocument procMat{};
    procMat.materialName = "ProceduralCobble";
    procMat.lightingModel = "StandardPBR";
    procMat.proceduralMaterialGraph = "Materials/Procedural/cobble.matgraph.json";
    procMat.virtualMaterialBundle = "Materials/cobble.vmat";
    procMat.virtualMaterialBundleId = 501u;
    WriteTextFile(assetsRoot / "Materials" / "cobble.material",
                  SerializeMaterialDocument(procMat).dump(2));

    // Texture-slotted material
    const fs::path albedoPath = assetsRoot / "Textures" / "bricks_albedo.tga";
    WriteBytesFile(albedoPath, MakeSolidRgbaTga(16, 16, 180, 90, 60, 255));
    MaterialDocument texMat{};
    texMat.materialName = "Bricks";
    texMat.lightingModel = "StandardPBR";
    texMat.textures["albedoMap"] = "Textures/bricks_albedo.tga";
    texMat.virtualMaterialBundle = "Materials/bricks.vmat";
    texMat.virtualMaterialBundleId = 502u;
    WriteTextFile(assetsRoot / "Materials" / "bricks.material",
                  SerializeMaterialDocument(texMat).dump(2));

    AssetManager manager;
    ASSERT_TRUE(manager.Initialize());

    const VirtualMaterialBatchCookStats first =
        CookProjectVirtualMaterialBundles(projectRoot, manager.GetRegistry(), nullptr, false);
    EXPECT_EQ(first.MaterialsScanned, 2u);
    EXPECT_EQ(first.BundlesCooked, 2u);
    EXPECT_EQ(first.BundlesReused, 0u);
    EXPECT_EQ(first.BundlesFailed, 0u);
    EXPECT_TRUE(first.Errors.empty());
    EXPECT_TRUE(fs::exists(assetsRoot / "Materials" / "cobble.vmat"));
    EXPECT_TRUE(fs::exists(assetsRoot / "Materials" / "bricks.vmat"));

    const VirtualMaterialBatchCookStats second =
        CookProjectVirtualMaterialBundles(projectRoot, manager.GetRegistry(), nullptr, false);
    EXPECT_EQ(second.MaterialsScanned, 2u);
    EXPECT_EQ(second.BundlesCooked, 0u);
    EXPECT_EQ(second.BundlesReused, 2u);
    EXPECT_EQ(second.BundlesFailed, 0u);

    std::unique_ptr<IDevice> device = CreateVulkanDeviceFast();
    if (device)
    {
        RenderServices services{};
        ASSERT_TRUE(services.Initialize(device.get()));
        auto& vm = services.EnsureFeature<VirtualMaterialRenderFeature>();
        const ViewId viewId{1u};
        VirtualMaterialPoolBudget budget{};
        budget.Encoding = VirtualMaterialEncoding::Rgba8;
        ASSERT_TRUE(vm.ConfigureView(viewId, budget, 16u, 0u));
        ASSERT_TRUE(vm.AdmitBundleFromFile(viewId, assetsRoot / "Materials" / "bricks.vmat"));

        const VirtualMaterialBatchCookStats forced =
            CookProjectVirtualMaterialBundles(projectRoot, manager.GetRegistry(), &services, true);
        EXPECT_EQ(forced.MaterialsScanned, 2u);
        EXPECT_EQ(forced.BundlesCooked, 2u);
        EXPECT_GE(forced.BundlesReloaded, 1u);
        services.Shutdown();
    }

    manager.Shutdown();
}

TEST(VirtualMaterialFullStackTests, PlayerSettingsVirtualMaterialQualityAppliesLiveToFeature)
{
    RenderServices renderer;
    VirtualMaterialProjectSettings initialProject{};
    initialProject.PoolBudgetMB = 128u;
    initialProject.Encoding = VirtualMaterialEncoding::Rgba8;
    initialProject.SharePoolPerWorld = false;
    initialProject.MipBias = 0.0f;
    initialProject.MipFadeDurationSeconds = 0.25f;
    initialProject.DebugMode = VirtualMaterialDebugMode::PageBorders;
    initialProject.ApplyTo(renderer);

    const auto* vm = renderer.GetFeature<VirtualMaterialRenderFeature>();
    ASSERT_NE(vm, nullptr);
    ASSERT_EQ(vm->DefaultBudget().Encoding, VirtualMaterialEncoding::Rgba8);
    ASSERT_FALSE(vm->DefaultWorldPoolSharing());
    ASSERT_EQ(vm->DefaultDebugMode(), VirtualMaterialDebugMode::PageBorders);
    ASSERT_FLOAT_EQ(vm->DefaultMipFadeDurationSeconds(), 0.25f);

    Settings::PlayerSettings settings;
    const Settings::PlayerQualitySettings shipped =
        Settings::PlayerSettingsHost::QualityFromProjectSettings(
            Rendering::AntiAliasingProjectSettings{}, 10.0f, {4u, false}, &initialProject);
    Settings::PlayerSettingsHost::SetShippedValues(settings, shipped, {}, {4u, false});
    Settings::PlayerSettingsHost::SetTargets(
        settings, [&renderer]() { return Settings::PlayerSettingsTargets{{&renderer}}; });

    ASSERT_TRUE(settings.ChoosePreset(0u)); // Low preset
    settings.Apply();

    EXPECT_EQ(vm->DefaultBudget().MaterialTextureBudgetBytes, 32ull * 1024ull * 1024ull);
    EXPECT_FLOAT_EQ(vm->DefaultMipBias(), 1.0f);
    EXPECT_EQ(vm->DefaultBudget().Encoding, VirtualMaterialEncoding::Rgba8);
    EXPECT_FALSE(vm->DefaultWorldPoolSharing());
    EXPECT_EQ(vm->DefaultDebugMode(), VirtualMaterialDebugMode::PageBorders);
    EXPECT_FLOAT_EQ(vm->DefaultMipFadeDurationSeconds(), 0.25f);

    Settings::PlayerQualitySettings custom = settings.GetQuality();
    custom.VirtualMaterialPoolBudgetMB = 256u;
    custom.VirtualMaterialMipBias = -0.5f;
    settings.SetQuality(custom);
    settings.Apply();

    EXPECT_EQ(vm->DefaultBudget().MaterialTextureBudgetBytes, 256ull * 1024ull * 1024ull);
    EXPECT_FLOAT_EQ(vm->DefaultMipBias(), -0.5f);

    Settings::PlayerSettingsHost::SetTargets(settings, {});
}

TEST(VirtualMaterialFullStackTests, StandardPbrParallaxUv1CrossfadeAndStandardSurfaceCompileWithVm)
{
    TestUtils::ScopedTempDir temp{TestUtils::MakeUniqueTempDirectory("vmat_surface_variants")};
    MaterialBuildContext ctx{};
    ctx.AdapterShaderDir = TestPaths::StagedRenderingShadersDir();
    ctx.CacheRoot = temp.Path() / "Cache";

    const fs::path dummyMatPath =
        TestPaths::StagedEngineAssetsDir() / "Materials" / "VirtualMaterialVariantProbe.material";

    {
        MaterialDocument doc{};
        doc.materialName = "StandardPbrParallaxVm";
        doc.lightingModel = "StandardPBR";
        doc.surfaceShader = "Surfaces/standard_pbr.glsl";

        const MaterialKeyword keywords = MaterialKeyword::ForwardPlus | MaterialKeyword::Parallax |
                                         MaterialKeyword::VirtualMaterialTextures;
        const VertexAttributeFlags attrs =
            VertexAttributeFlags::HasUV0 | VertexAttributeFlags::HasTangent;
        const MaterialBuildResult result = BuildMaterialToShaderPackage(
            doc, dummyMatPath, "StandardPbrParallaxVm", ctx, ShaderSourceKind::SpirV, keywords, attrs);

        for (const auto& e : result.errors)
        {
            if (e.find("shaderc is not available") != std::string::npos)
                GTEST_SKIP() << "shaderc not built into this target";
            ADD_FAILURE() << "Parallax build error: " << e;
        }
        ASSERT_TRUE(result.success);
        ASSERT_NE(result.package, nullptr);
        ExpectSurfaceVmBindings(result.package->meta);
    }

    {
        MaterialDocument doc{};
        doc.materialName = "StandardPbrUv1CrossfadeVm";
        doc.lightingModel = "StandardPBR";
        doc.surfaceShader = "Surfaces/standard_pbr.glsl";

        const MaterialKeyword keywords = MaterialKeyword::ForwardPlus | MaterialKeyword::UV1Crossfade |
                                         MaterialKeyword::VirtualMaterialTextures;
        const VertexAttributeFlags attrs = VertexAttributeFlags::HasUV0 | VertexAttributeFlags::HasUV1 |
                                           VertexAttributeFlags::HasColor | VertexAttributeFlags::HasTangent;
        const MaterialBuildResult result = BuildMaterialToShaderPackage(
            doc, dummyMatPath, "StandardPbrUv1CrossfadeVm", ctx, ShaderSourceKind::SpirV, keywords, attrs);

        for (const auto& e : result.errors)
            ADD_FAILURE() << "UV1Crossfade build error: " << e;
        ASSERT_TRUE(result.success);
        ASSERT_NE(result.package, nullptr);
        ExpectSurfaceVmBindings(result.package->meta);
    }

    {
        MaterialDocument doc{};
        doc.materialName = "StandardSurfaceVm";
        doc.lightingModel = "StandardPBR";
        doc.surfaceShader = "Surfaces/standard_surface.glsl";

        const MaterialKeyword keywords =
            MaterialKeyword::ForwardPlus | MaterialKeyword::VirtualMaterialTextures;
        const VertexAttributeFlags attrs =
            VertexAttributeFlags::HasUV0 | VertexAttributeFlags::HasTangent;
        const MaterialBuildResult result = BuildMaterialToShaderPackage(
            doc, dummyMatPath, "StandardSurfaceVm", ctx, ShaderSourceKind::SpirV, keywords, attrs);

        for (const auto& e : result.errors)
            ADD_FAILURE() << "standard_surface build error: " << e;
        ASSERT_TRUE(result.success);
        ASSERT_NE(result.package, nullptr);
        ExpectSurfaceVmBindings(result.package->meta);
    }
}

TEST(VirtualMaterialFullStackTests, PathTraceShadersReflectVirtualMaterialBindings)
{
    for (const char* pkgName : {"path_trace.shaderpkg", "path_trace_wf_diffuse.shaderpkg"})
    {
        const fs::path shaderPkg = TestPaths::StagedRoot() / "Shaders" / pkgName;
        ASSERT_TRUE(fs::exists(shaderPkg)) << "Missing staged shader package: " << shaderPkg.string();

        ShaderPackage pkg{};
        std::string err;
        ASSERT_TRUE(LoadShaderPkg(shaderPkg.string(), ShaderSourceKind::SpirV, pkg, &err))
            << pkgName << ": " << err;
        ASSERT_TRUE(pkg.stageBytes.find("cs") != pkg.stageBytes.end()) << pkgName;
        EXPECT_FALSE(pkg.stageBytes.at("cs").empty()) << pkgName;
        ExpectPathTraceVmBindings(pkg.meta);
    }
}

TEST(VirtualMaterialFullStackTests, PathTraceHitVariantsRetainTheSharedMaterialResourceBindings)
{
    for (const char* name : {"path_trace.shaderpkg", "path_trace_wf_diffuse.shaderpkg",
                            "path_trace_wf_glossy.shaderpkg", "path_trace_wf_delta.shaderpkg"})
    {
        SCOPED_TRACE(name);
        const auto packagePath = TestPaths::StagedRoot() / "Shaders" / name;
        ShaderPackage package;
        std::string error;
        ASSERT_TRUE(LoadShaderPkg(packagePath.string(), ShaderSourceKind::SpirV, package, &error)) << error;
        ASSERT_TRUE(package.stageBytes.contains("cs"));
        EXPECT_FALSE(package.stageBytes.at("cs").empty());
        const auto* materials = FindSet0Binding(package.meta, 3u);
        const auto* geometry = FindSet0Binding(package.meta, 4u);
        const auto* flags = FindSet0Binding(package.meta, 19u);
        ASSERT_NE(materials, nullptr);
        ASSERT_NE(geometry, nullptr);
        ASSERT_NE(flags, nullptr);
        EXPECT_EQ(materials->Name, "PTMaterialBuffer");
        EXPECT_EQ(geometry->Name, "PTMeshGeometryBuffer");
        EXPECT_EQ(flags->Name, "PTMaterialFlagsBuffer");
    }
}

TEST(VirtualMaterialFullStackTests, ShaderGraphVirtualMaterialSampleNodeCompilesAndChecksStage)
{
    const auto library = ShaderGraph::SgNodeReflector::BuildIndex({}, {});

    ShaderGraph::SgGraphDocument doc;
    doc.GraphName = "VirtualMaterialGraph";
    doc.Nodes.push_back({"vm", "VirtualMaterialSample", 0.f, 0.f, {}});
    doc.Nodes.push_back({"out", "SurfaceOutput", 240.f, 0.f, {}});
    doc.Edges.push_back({"vm", "Color", "out", "BaseColor"});
    doc.Edges.push_back({"vm", "Normal", "out", "Normal"});
    doc.Edges.push_back({"vm", "Roughness", "out", "Roughness"});
    doc.Edges.push_back({"vm", "Metallic", "out", "Metallic"});
    doc.Edges.push_back({"vm", "AO", "out", "AO"});

    const ShaderGraph::SgCompileResult result = ShaderGraph::SgGraphCompiler::Compile(doc, library);
    ASSERT_TRUE(result.Success) << (result.Errors.empty() ? "" : result.Errors.front().Message);
    EXPECT_NE(result.Body.find("GE_VIRTUAL_MATERIAL_TEXTURES"), std::string::npos);
    EXPECT_NE(result.Body.find("GE_VirtualMaterialSampleByBundleId"), std::string::npos);
    EXPECT_NE(std::find(result.VariantDefines.begin(), result.VariantDefines.end(), "HAS_TANGENT"),
              result.VariantDefines.end());

    // Vertex stage must reject fragment-only VirtualMaterialSample.
    ShaderGraph::SgGraphDocument badVertexDoc;
    badVertexDoc.GraphName = "BadVertexVmGraph";
    badVertexDoc.Nodes.push_back({"vm", "VirtualMaterialSample", 0.f, 0.f, {}});
    badVertexDoc.Nodes.push_back({"out", "SurfaceOutput", 240.f, 0.f, {}});
    badVertexDoc.Nodes.push_back({"vout", "VertexOutput", 240.f, 160.f, {}});
    badVertexDoc.Edges.push_back({"vm", "Normal", "vout", "PositionOffset"});

    const ShaderGraph::SgCompileResult badResult =
        ShaderGraph::SgGraphCompiler::Compile(badVertexDoc, library);
    EXPECT_FALSE(badResult.Success);
    EXPECT_FALSE(badResult.Errors.empty());
}

TEST(VirtualMaterialFullStackTests, DdgiMaterialMapAtlasDecodesVmatTailIntoAtlasLayer)
{
    std::unique_ptr<IDevice> device = CreateVulkanDeviceFast();
    if (!device)
        GTEST_SKIP() << "Vulkan device unavailable";

    TestUtils::ScopedTempDir temp{TestUtils::MakeUniqueTempDirectory("vmat_ddgi_tail_atlas")};
    const fs::path assetsRoot = temp.Path() / "Assets";

    const fs::path rgbaVmatPath = assetsRoot / "Materials" / "tail_rgba.vmat";
    WriteBytesFile(rgbaVmatPath,
                   SerializeVirtualMaterialBundle(CookSolidBundle(701u, 64u, 64u, 220u, 90u, 45u,
                                                                  VirtualMaterialEncoding::Rgba8)));

    RenderServices services{};
    ASSERT_TRUE(services.Initialize(device.get()));

    MaterialDocument matDoc = MaterialDocument::CreateDefaultPBR("VmatOnlyRgba");
    matDoc.virtualMaterialBundle = "Materials/tail_rgba.vmat";
    matDoc.virtualMaterialBundleId = 701u;
    Material* matRgba = services.Materials().Registry().Register(GUID::Generate(), matDoc);
    ASSERT_NE(matRgba, nullptr);
    Material::TestFactory::SetGpuSceneMaterialIndex(*matRgba, 0u);

    uint32_t expectedBlits = 2u;
    Material* matBc7 = nullptr;
    if (IsVirtualMaterialBc7Available())
    {
        const fs::path bc7VmatPath = assetsRoot / "Materials" / "tail_bc7.vmat";
        WriteBytesFile(bc7VmatPath,
                       SerializeVirtualMaterialBundle(
                           CookSolidBundle(702u, 64u, 64u, 45u, 180u, 210u,
                                           VirtualMaterialEncoding::Bc7Bc5)));
        MaterialDocument bc7Doc = MaterialDocument::CreateDefaultPBR("VmatOnlyBc7");
        bc7Doc.virtualMaterialBundle = "Materials/tail_bc7.vmat";
        bc7Doc.virtualMaterialBundleId = 702u;
        matBc7 = services.Materials().Registry().Register(GUID::Generate(), bc7Doc);
        ASSERT_NE(matBc7, nullptr);
        Material::TestFactory::SetGpuSceneMaterialIndex(*matBc7, 1u);
        expectedBlits = 4u;
    }

    DDGIMaterialMapAtlas atlas(device.get(), &services.Materials(), &services.Textures());
    atlas.SetAssetRoot(assetsRoot);
    atlas.Refresh();

    const DDGIMaterialMapAtlas::MaterialRecord recRgba = atlas.GetRecordForMaterialSlot(0u);
    EXPECT_GE(recRgba.AlbedoLayer, 0.0f);
    EXPECT_GE(recRgba.MetallicLayer, 0.0f);
    if (matBc7 != nullptr)
    {
        const DDGIMaterialMapAtlas::MaterialRecord recBc7 = atlas.GetRecordForMaterialSlot(1u);
        EXPECT_GE(recBc7.AlbedoLayer, 0.0f);
        EXPECT_GE(recBc7.MetallicLayer, 0.0f);
        EXPECT_NE(recBc7.AlbedoLayer, recRgba.AlbedoLayer);
    }
    EXPECT_GE(atlas.GetPendingBlits().size(), expectedBlits);

    services.Shutdown();
}
