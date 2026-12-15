#include "FoilPlugin.h"
#include "FoilProvider.h"

#include "AssetCore/GUID.h"
#include "Assets/AssetManager.h"
#include "Assets/HlodBaker.h"
#include "Assets/MeshUVUnwrap.h"
#include "Assets/ModelAsset.h"
#include "Assets/ModelAssetSettings.h"
#include "Assets/RuntimeAssetMetadata.h"
#include "PluginAPI/EnginePlugin.h"
#include "TestTempDir.h"

#include <gtest/gtest.h>

#include <cmath>
#include <filesystem>
#include <fstream>
#include <vector>

namespace
{
using namespace GameEngine;

Mesh MakeUnitCubeMesh(bool authoredUv0)
{
    Mesh mesh{};
    mesh.Name = "UnitCube";
    mesh.PrimitiveTopology = MeshPrimitiveTopology::Triangles;

    constexpr float kCorners[8][3] = {
        {-0.5f, -0.5f, -0.5f},
        { 0.5f, -0.5f, -0.5f},
        { 0.5f,  0.5f, -0.5f},
        {-0.5f,  0.5f, -0.5f},
        {-0.5f, -0.5f,  0.5f},
        { 0.5f, -0.5f,  0.5f},
        { 0.5f,  0.5f,  0.5f},
        {-0.5f,  0.5f,  0.5f},
    };
    for (int corner = 0; corner < 8; ++corner)
    {
        Vertex vertex{};
        vertex.Position[0] = kCorners[corner][0];
        vertex.Position[1] = kCorners[corner][1];
        vertex.Position[2] = kCorners[corner][2];
        vertex.Normal[2] = 1.0f;
        if (authoredUv0)
        {
            vertex.TexCoords[0] = (corner & 1) ? 1.0f : 0.0f;
            vertex.TexCoords[1] = (corner & 2) ? 1.0f : 0.0f;
        }
        mesh.Vertices.push_back(vertex);
    }
    mesh.Indices = {
        0, 2, 1, 0, 3, 2,
        4, 5, 6, 4, 6, 7,
        0, 1, 5, 0, 5, 4,
        1, 2, 6, 1, 6, 5,
        2, 3, 7, 2, 7, 6,
        3, 0, 4, 3, 4, 7,
    };
    return mesh;
}

std::string CubeObjWithoutUvs()
{
    return "o CubeNoUv\n"
           "v -0.5 -0.5 -0.5\n"
           "v 0.5 -0.5 -0.5\n"
           "v 0.5 0.5 -0.5\n"
           "v -0.5 0.5 -0.5\n"
           "v -0.5 -0.5 0.5\n"
           "v 0.5 -0.5 0.5\n"
           "v 0.5 0.5 0.5\n"
           "v -0.5 0.5 0.5\n"
           "f 1 3 2\n"
           "f 1 4 3\n"
           "f 5 6 7\n"
           "f 5 7 8\n"
           "f 1 2 6\n"
           "f 1 6 5\n"
           "f 2 3 7\n"
           "f 2 7 6\n"
           "f 3 4 8\n"
           "f 3 8 7\n"
           "f 4 1 5\n"
           "f 4 5 8\n";
}

std::string CubeObjWithUvs()
{
    return "o CubeWithUv\n"
           "v -0.5 -0.5 -0.5\n"
           "v 0.5 -0.5 -0.5\n"
           "v 0.5 0.5 -0.5\n"
           "v -0.5 0.5 -0.5\n"
           "v -0.5 -0.5 0.5\n"
           "v 0.5 -0.5 0.5\n"
           "v 0.5 0.5 0.5\n"
           "v -0.5 0.5 0.5\n"
           "vt 0.0 0.0\n"
           "vt 1.0 0.0\n"
           "vt 1.0 1.0\n"
           "vt 0.0 1.0\n"
           "f 1/1 3/3 2/2\n"
           "f 1/1 4/4 3/3\n"
           "f 5/1 6/2 7/3\n"
           "f 5/1 7/3 8/4\n"
           "f 1/1 2/2 6/3\n"
           "f 1/1 6/3 5/4\n"
           "f 2/1 3/2 7/3\n"
           "f 2/1 7/3 6/4\n"
           "f 3/1 4/2 8/3\n"
           "f 3/1 8/3 7/4\n"
           "f 4/1 1/2 5/3\n"
           "f 4/1 5/3 8/4\n";
}

struct ScopedFoilPluginRuntime
{
    ScopedFoilPluginRuntime()
    {
        GameEngine::Foil::RegisterFoilEnginePlugin();
        Plugins::EnginePluginContext context{};
        Plugins::EnginePluginRegistry::Get().OnRuntimeInitialized(context);
    }

    ~ScopedFoilPluginRuntime() { Plugins::EnginePluginRegistry::Get().OnRuntimeShutdown(); }
};

void ExpectUvsInUnitSquare(const Vector<Vertex>& vertices, bool checkUv0)
{
    ASSERT_FALSE(vertices.empty());
    for (const Vertex& vertex : vertices)
    {
        if (checkUv0)
        {
            EXPECT_TRUE(std::isfinite(vertex.TexCoords[0]));
            EXPECT_TRUE(std::isfinite(vertex.TexCoords[1]));
            EXPECT_GE(vertex.TexCoords[0], 0.0f);
            EXPECT_LE(vertex.TexCoords[0], 1.0f);
            EXPECT_GE(vertex.TexCoords[1], 0.0f);
            EXPECT_LE(vertex.TexCoords[1], 1.0f);
        }
    }
}

void ExpectFlatUvsInUnitSquare(const Vector<float>& coords, size_t vertexCount)
{
    ASSERT_EQ(coords.size(), vertexCount * 2u);
    for (const float coord : coords)
    {
        EXPECT_TRUE(std::isfinite(coord));
        EXPECT_GE(coord, 0.0f);
        EXPECT_LE(coord, 1.0f);
    }
}

} // namespace

TEST(FoilTests, ChannelResolutionPrefersUv0WhenMissingAndUv1WhenPresent)
{
    const Mesh plainMesh = MakeUnitCubeMesh(false);
    EXPECT_FALSE(MeshHasAuthoredUV0(plainMesh));
    EXPECT_EQ(ResolveUVUnwrapChannel(plainMesh, UVUnwrapChannel::Auto), UVUnwrapChannel::UV0);
    EXPECT_EQ(ResolveUVUnwrapChannel(plainMesh, UVUnwrapChannel::UV1), UVUnwrapChannel::UV1);

    const Mesh texturedMesh = MakeUnitCubeMesh(true);
    EXPECT_TRUE(MeshHasAuthoredUV0(texturedMesh));
    EXPECT_EQ(ResolveUVUnwrapChannel(texturedMesh, UVUnwrapChannel::Auto), UVUnwrapChannel::UV1);
    EXPECT_EQ(ResolveUVUnwrapChannel(texturedMesh, UVUnwrapChannel::UV0), UVUnwrapChannel::UV0);
}

TEST(FoilTests, ApplyRawUnwrapSplitsSeamsAndPreservesAttributesAndMorphs)
{
    Mesh mesh{};
    mesh.Name = "QuadWithStreams";
    mesh.PrimitiveTopology = MeshPrimitiveTopology::Triangles;
    mesh.Skinned = true;
    for (int corner = 0; corner < 4; ++corner)
    {
        Vertex vertex{};
        vertex.Position[0] = (corner == 1 || corner == 2) ? 1.0f : 0.0f;
        vertex.Position[1] = (corner >= 2) ? 1.0f : 0.0f;
        vertex.Normal[2] = 1.0f;
        vertex.TexCoords[0] = vertex.Position[0] * 0.5f;
        vertex.TexCoords[1] = vertex.Position[1] * 0.5f;
        mesh.Vertices.push_back(vertex);

        mesh.Color0.push_back(0.25f * static_cast<float>(corner + 1));
        mesh.Color0.push_back(0.5f);
        mesh.Color0.push_back(0.75f);
        mesh.Color0.push_back(1.0f);

        mesh.TexCoords1.push_back(0.1f * static_cast<float>(corner));
        mesh.TexCoords1.push_back(0.2f * static_cast<float>(corner));

        for (int slot = 0; slot < 4; ++slot)
        {
            mesh.Joints0.push_back(static_cast<uint16>(corner));
            mesh.Weights0.push_back(slot == 0 ? 1.0f : 0.0f);
        }
    }
    mesh.Indices = {0, 1, 2, 0, 2, 3};

    MorphTarget morph{};
    morph.Name = "ShiftCorner";
    morph.VertexIndices = {0u, 2u};
    morph.PositionDeltas = {0.0f, 0.0f, 1.0f, 0.0f, 1.0f, 0.0f};
    mesh.MorphTargets.push_back(morph);

    // Split vertex 0 and vertex 2 across the two triangles via distinct UV indices.
    UVUnwrapRawOutput raw{};
    raw.UVs = {
        0.1f, 0.1f, // 0: v0 in tri0
        0.4f, 0.1f, // 1: v1 in tri0
        0.4f, 0.4f, // 2: v2 in tri0
        0.6f, 0.6f, // 3: v0 in tri1
        0.9f, 0.9f, // 4: v2 in tri1
        0.6f, 0.9f, // 5: v3 in tri1
    };
    raw.FacePositions = {0, 1, 2, 0, 2, 3};
    raw.FaceUVs = {0, 1, 2, 3, 4, 5};

    std::string error;
    ASSERT_TRUE(ApplyRawUVUnwrapToMesh(mesh, raw, UVUnwrapChannel::UV0, true, &error)) << error;
    EXPECT_EQ(mesh.Vertices.size(), 6u);
    EXPECT_EQ(mesh.Indices.size(), 6u);
    EXPECT_TRUE(mesh.HasColor0());
    EXPECT_TRUE(mesh.HasTexCoords1());
    EXPECT_TRUE(mesh.IsSkinned());
    ASSERT_EQ(mesh.MorphTargets.size(), 1u);
    // Vertex 0 mapped to {0, 3}, vertex 2 mapped to {2, 4}.
    EXPECT_EQ(mesh.MorphTargets[0].VertexIndices.size(), 4u);
    ExpectUvsInUnitSquare(mesh.Vertices, true);
}

TEST(FoilTests, UnwrapRefusesWhenNoProviderIsRegistered)
{
    Plugins::EnginePluginRegistry::Get().OnRuntimeShutdown();
    EXPECT_FALSE(HasMeshUVUnwrapProvider());

    Mesh mesh = MakeUnitCubeMesh(false);
    UVUnwrapResult result;
    EXPECT_FALSE(UnwrapMeshUVs(mesh, {}, &result));
    EXPECT_FALSE(result.Error.empty());
}

TEST(FoilTests, UnwrapsCubeIntoUv0AndUv1ViaFoilPlugin)
{
#if !defined(GE_FOIL_HAS_RUST)
    GTEST_SKIP() << "Built without Cargo / Rust foil-ffi backend";
#else
    ScopedFoilPluginRuntime pluginGuard;
    ASSERT_TRUE(HasMeshUVUnwrapProvider());
    EXPECT_EQ(GetMeshUVUnwrapProviderName(), "foil");

    // Generated mesh without UV0 -> Auto writes UV0 and tangents.
    Mesh plainCube = MakeUnitCubeMesh(false);
    UVUnwrapResult uv0Result;
    ASSERT_TRUE(UnwrapMeshUVs(plainCube, {.Channel = UVUnwrapChannel::Auto}, &uv0Result)) << uv0Result.Error;
    EXPECT_EQ(uv0Result.WrittenChannel, UVUnwrapChannel::UV0);
    EXPECT_GE(uv0Result.ChartCount, 1u);
    EXPECT_TRUE(MeshHasAuthoredUV0(plainCube));
    ExpectUvsInUnitSquare(plainCube.Vertices, true);

    // Mesh with authored UV0 -> Auto writes UV1 while preserving existing UV0.
    Mesh texturedCube = MakeUnitCubeMesh(true);
    UVUnwrapResult uv1Result;
    ASSERT_TRUE(UnwrapMeshUVs(texturedCube, {.Channel = UVUnwrapChannel::Auto}, &uv1Result)) << uv1Result.Error;
    EXPECT_EQ(uv1Result.WrittenChannel, UVUnwrapChannel::UV1);
    EXPECT_GE(uv1Result.ChartCount, 1u);
    EXPECT_TRUE(texturedCube.HasTexCoords1());
    ExpectFlatUvsInUnitSquare(texturedCube.TexCoords1, texturedCube.Vertices.size());
#endif
}

TEST(FoilTests, ModelAssetPostLoadAppliesFoilUnwrapForGeneratedModels)
{
#if !defined(GE_FOIL_HAS_RUST)
    GTEST_SKIP() << "Built without Cargo / Rust foil-ffi backend";
#else
    ScopedFoilPluginRuntime pluginGuard;
    ASSERT_TRUE(HasMeshUVUnwrapProvider());

    TestUtils::ScopedTempDir temporary{TestUtils::MakeUniqueTempDirectory("foil_model_postload")};
    const std::filesystem::path root = temporary.Path() / "Assets";
    std::filesystem::create_directories(root);

    const std::filesystem::path noUvPath = root / "GeneratedNoUv.obj";
    {
        std::ofstream stream(noUvPath);
        stream << CubeObjWithoutUvs();
    }
    const std::filesystem::path withUvPath = root / "GeneratedWithUv.obj";
    {
        std::ofstream stream(withUvPath);
        stream << CubeObjWithUvs();
    }

    AssetManager assets;
    ASSERT_TRUE(assets.Initialize(root, nullptr, temporary.Path() / "AssetDatabase.assetdb",
                                  temporary.Path() / ".Cache"));
    assets.WaitForStartupScan();

    AssetRegistry& registry = assets.GetRegistry();
    ASSERT_TRUE(registry.SetMetaValue(noUvPath, kModelUnwrapUVsMetaKey,
                                      ModelAssetSettings::UnwrapModeToMeta(ModelUVUnwrapMode::Auto)));
    ASSERT_TRUE(registry.SetMetaValue(withUvPath, kModelUnwrapUVsMetaKey,
                                      ModelAssetSettings::UnwrapModeToMeta(ModelUVUnwrapMode::Auto)));

    AssetManager::ScopedThreadAssetManager loading(&assets);

    ModelAsset noUvModel(assets.ResolveAssetGuid(noUvPath), noUvPath);
    ASSERT_TRUE(noUvModel.Load()) << noUvModel.GetLoadFailure();
    noUvModel.PostLoad();
    ASSERT_EQ(noUvModel.GetMeshCount(), 1u);
    EXPECT_TRUE(MeshHasAuthoredUV0(noUvModel.GetMesh(0)));
    ExpectUvsInUnitSquare(noUvModel.GetMesh(0).Vertices, true);

    ModelAsset withUvModel(assets.ResolveAssetGuid(withUvPath), withUvPath);
    ASSERT_TRUE(withUvModel.Load()) << withUvModel.GetLoadFailure();
    withUvModel.PostLoad();
    ASSERT_EQ(withUvModel.GetMeshCount(), 1u);
    EXPECT_TRUE(MeshHasAuthoredUV0(withUvModel.GetMesh(0)));
    EXPECT_TRUE(withUvModel.GetMesh(0).HasTexCoords1());
    ExpectFlatUvsInUnitSquare(withUvModel.GetMesh(0).TexCoords1, withUvModel.GetMesh(0).Vertices.size());

    assets.Shutdown();
#endif
}

TEST(FoilTests, HlodBakeUsesFoilToUnwrapMergedProxyWithoutUvs)
{
#if !defined(GE_FOIL_HAS_RUST)
    GTEST_SKIP() << "Built without Cargo / Rust foil-ffi backend";
#else
    ScopedFoilPluginRuntime pluginGuard;
    ASSERT_TRUE(HasMeshUVUnwrapProvider());

    const Mesh sourceMesh = MakeUnitCubeMesh(false);
    ASSERT_FALSE(MeshHasAuthoredUV0(sourceMesh));

    const uint64 sourceHash = ComputeMeshContentHash(sourceMesh);
    std::vector<Hlod::MemberInput> members(2);
    std::vector<const Mesh*> geometries = {&sourceMesh, &sourceMesh};
    const GUID sharedMaterial = GUID::Generate();
    for (size_t memberIndex = 0; memberIndex < members.size(); ++memberIndex)
    {
        members[memberIndex].StableId = GUID::Derive(GUID::Null(), "foil/hlod/" + std::to_string(memberIndex));
        members[memberIndex].MeshContentHash = sourceHash;
        members[memberIndex].MaterialGuid = sharedMaterial;
        members[memberIndex].VertexCount = static_cast<uint32>(sourceMesh.Vertices.size());
        members[memberIndex].ChosenLod = 0u;
        members[memberIndex].CastsShadow = true;
        members[memberIndex].Position =
            Mathematics::WorldPosition{2.0f + static_cast<float>(memberIndex) * 2.0f, 1.0f, 1.0f};
        members[memberIndex].Basis = Mathematics::Matrix3x3::Identity();
        members[memberIndex].LocalBounds =
            Mathematics::BoundingBox{{0.0f, 0.0f, 0.0f}, {0.5f, 0.5f, 0.5f}};
        members[memberIndex].RenderLayers = Rendering::RenderLayerMask::Default();
    }

    Hlod::GridConfig config{};
    config.CellSize = 16.0f;
    config.MinMembers = 2u;
    Hlod::BakeStats stats{};
    const Hlod::HlodBakedScene baked = Hlod::BakeScene(members, geometries, config, &stats);
    ASSERT_EQ(baked.Clusters.size(), 1u)
        << "clusters=" << stats.ClusterCount << " admitted=" << stats.AdmittedCount
        << " tooFew=" << stats.SkippedTooFew << " hiInst=" << stats.SkippedHighInstancing
        << " overBudget=" << stats.SkippedOverBudget << " empty=" << stats.SkippedEmptyMerge;
    ASSERT_EQ(baked.Clusters[0].Submeshes.size(), 1u);

    Mesh proxyCheck{};
    proxyCheck.Vertices = baked.Clusters[0].Submeshes[0].Vertices;
    EXPECT_TRUE(MeshHasAuthoredUV0(proxyCheck));
    ExpectUvsInUnitSquare(proxyCheck.Vertices, true);
#endif
}
