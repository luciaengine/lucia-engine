#include "Components/Rendering/SurfaceAging.h"
#include "Components/Transform.h"
#include "ECS/ECS.h"
#include "ECS/ECSTemplates.h"
#include "Engine/Rendering/PrimitiveGenerator.h"
#include "LevelDesign/MeshOps.h"
#include "LevelDesign/PolyMesh.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Materials/MaterialBuildService.h"
#include "Rendering/Materials/MaterialDocument.h"
#include "Rendering/ShaderCache/ShaderPackageIO.h"
#include "SurfaceAging/GeometryAnalysis.h"
#include "SurfaceAging/MicroScatterGenerator.h"
#include "SurfaceAging/MossPlacementGenerator.h"
#include "SurfaceAging/PaintPeelGenerator.h"
#include "SurfaceAging/SurfaceAgingApi.h"
#include "SurfaceAging/SurfaceAgingPresets.h"
#include "SurfaceAging/SurfaceAgingToolsScriptApi.h"
#include "SurfaceAging/SurfaceMaskEvaluator.h"
#include "Terrain/Heightfield.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <limits>

namespace GameEngine::SurfaceAging
{
namespace
{

Terrain::HeightfieldData BuildRidgeAndValleyTerrain(uint32 res = 65u)
{
    Terrain::HeightfieldData hf(res, res, 0.5f);
    for (uint32 z = 0u; z < res; ++z)
    {
        const float32 v = static_cast<float32>(z) / static_cast<float32>(res - 1u);
        for (uint32 x = 0u; x < res; ++x)
        {
            const float32 u = static_cast<float32>(x) / static_cast<float32>(res - 1u);
            // Convex hill centered at (0.25, 0.5), concave gully centered at (0.75, 0.5).
            const float32 dRidgeSq = (u - 0.25f) * (u - 0.25f) + (v - 0.5f) * (v - 0.5f);
            const float32 dValleySq = (u - 0.75f) * (u - 0.75f) + (v - 0.5f) * (v - 0.5f);
            const float32 h = 0.5f + 0.35f * std::exp(-dRidgeSq / 0.012f) - 0.35f * std::exp(-dValleySq / 0.012f);
            hf.SetSample(x, z, h);
        }
    }
    return hf;
}

LevelDesign::PolyMesh BuildConcaveLBracket()
{
    // Two perpendicular quads meeting in an inward concave crease along X=0, Z=0.
    LevelDesign::PolyMesh poly;
    poly.Positions = {
        {0.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 1.0f}, {0.0f, 0.0f, 1.0f},
        {0.0f, 1.0f, 0.0f}, {0.0f, 1.0f, 1.0f},
    };
    // Floor facing +Y, wall facing +X -> interior corner at vertices 0 and 3 is concave.
    poly.Corners = {0, 3, 2, 1, 0, 4, 5, 3};
    poly.Faces = {
        {0u, 4u, 0u, 0u, {}},
        {4u, 4u, 0u, 0u, {}},
    };
    return poly;
}

} // namespace

TEST(SurfaceAgingGeometryTests, AnalyzesSplitVertexCubeConvexityAndLocalHeightNonDestructively)
{
    const Mesh cube = Engine::Renderer::PrimitiveGenerator::GenerateCube(0.5f);
    ASSERT_GT(cube.Vertices.size(), 8u); // Split-normal cube has 24 vertices.

    const AnalyzedMeshAttributes attrs = AnalyzeMeshSurface(cube);
    ASSERT_EQ(attrs.VertexCount, cube.Vertices.size());

    float32 maxConvex = 0.0f;
    float32 minHeight = 1.0f;
    float32 maxHeight = 0.0f;
    for (uint32 i = 0u; i < attrs.VertexCount; ++i)
    {
        maxConvex = std::max(maxConvex, attrs.Convexity[i]);
        minHeight = std::min(minHeight, attrs.LocalHeight[i]);
        maxHeight = std::max(maxHeight, attrs.LocalHeight[i]);
    }
    EXPECT_GT(maxConvex, 0.35f);
    EXPECT_NEAR(minHeight, 0.0f, 1.0e-3f);
    EXPECT_NEAR(maxHeight, 1.0f, 1.0e-3f);

    const Mesh overlay = BuildAnalyzedOverlayMesh(cube, attrs);
    ASSERT_EQ(overlay.Vertices.size(), cube.Vertices.size());
    ASSERT_EQ(overlay.Indices.size(), cube.Indices.size());
    ASSERT_TRUE(overlay.HasColor0());
    // Original vertex positions remain untouched.
    for (size_t i = 0u; i < cube.Vertices.size(); ++i)
    {
        EXPECT_FLOAT_EQ(overlay.Vertices[i].Position[0], cube.Vertices[i].Position[0]);
        EXPECT_FLOAT_EQ(overlay.Vertices[i].Position[1], cube.Vertices[i].Position[1]);
        EXPECT_FLOAT_EQ(overlay.Vertices[i].Position[2], cube.Vertices[i].Position[2]);
    }
}

TEST(SurfaceAgingGeometryTests, DetectsConcaveCavityOnPolyMesh)
{
    const LevelDesign::PolyMesh lBracket = BuildConcaveLBracket();
    const AnalyzedMeshAttributes attrs = AnalyzePolyMeshSurface(lBracket);
    ASSERT_FALSE(attrs.Empty());

    float32 maxCavity = 0.0f;
    float32 minCurvature = 1.0f;
    for (uint32 i = 0u; i < attrs.VertexCount; ++i)
    {
        maxCavity = std::max(maxCavity, attrs.Cavity[i]);
        minCurvature = std::min(minCurvature, attrs.SignedCurvature[i]);
    }
    EXPECT_GT(maxCavity, 0.35f);
    EXPECT_LT(minCurvature, -0.25f);
}

TEST(SurfaceAgingTerrainTests, MultiScaleCurvatureSeparatesConvexRidgesFromConcaveValleys)
{
    const Terrain::HeightfieldData hf = BuildRidgeAndValleyTerrain(65u);
    TerrainHeightfieldFrame frame{};
    frame.SizeX = 64.0f;
    frame.SizeZ = 64.0f;
    frame.HeightScale = 16.0f;

    const TerrainCurvatureSample ridge = SampleHeightfieldCurvature(hf, frame, 16.0f, 32.0f, 2.0f);
    const TerrainCurvatureSample valley = SampleHeightfieldCurvature(hf, frame, 48.0f, 32.0f, 2.0f);
    const TerrainCurvatureSample flat = SampleHeightfieldCurvature(hf, frame, 32.0f, 2.0f, 2.0f);

    EXPECT_GT(ridge.SignedCurvature, 0.25f);
    EXPECT_GT(ridge.Convexity, 0.25f);
    EXPECT_LT(valley.SignedCurvature, -0.25f);
    EXPECT_GT(valley.Cavity, 0.25f);
    EXPECT_NEAR(flat.SignedCurvature, 0.0f, 0.1f);

    const AnalyzedTerrainGrid grid = AnalyzeHeightfieldSurface(hf, frame, 2.0f, 32u);
    EXPECT_EQ(grid.Width, 32u);
    EXPECT_EQ(grid.Height, 32u);
}

TEST(SurfaceAgingMaskTests, OrientationAwarenessSeparatesTopSideAndUnderside)
{
    Components::SurfaceOrientationSettings orient{};
    orient.NoiseBreakup = 0.0f;

    const auto top = EvaluateOrientationWeights({0.0f, 1.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, {}, orient, 1u);
    const auto side = EvaluateOrientationWeights({1.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 0.0f}, {}, orient, 1u);
    const auto under = EvaluateOrientationWeights({0.0f, -1.0f, 0.0f}, {0.0f, -1.0f, 0.0f}, {}, orient, 1u);

    EXPECT_GT(top.Top, 0.9f);
    EXPECT_LT(top.Side, 0.1f);
    EXPECT_GT(side.Side, 0.9f);
    EXPECT_LT(side.Top, 0.1f);
    EXPECT_GT(under.Underside, 0.9f);
    EXPECT_LT(under.Top, 0.1f);

    // Dirt layer puts settled dust on Top and vertical streaks on Side.
    Components::SurfaceAging cfg{};
    cfg.Orientation.NoiseBreakup = 0.0f;
    cfg.Dirt.Enabled = true;
    cfg.Dirt.TopDustStrength = 1.0f;
    cfg.Dirt.SideStreakStrength = 1.0f;
    cfg.Dirt.GroundSplashStrength = 0.0f;

    SurfaceSampleInput topIn{};
    topIn.WorldPosition = {0.3f, 5.0f, 0.3f};
    topIn.WorldNormal = {0.0f, 1.0f, 0.0f};
    topIn.LocalNormal = topIn.WorldNormal;
    const auto topMasks = EvaluateSurfaceAgingMasks(cfg, topIn);

    SurfaceSampleInput sideIn = topIn;
    sideIn.WorldNormal = {1.0f, 0.0f, 0.0f};
    sideIn.LocalNormal = sideIn.WorldNormal;
    const auto sideMasks = EvaluateSurfaceAgingMasks(cfg, sideIn);

    EXPECT_GT(topMasks.TopDust, 0.25f);
    EXPECT_LT(topMasks.SideStreaks, 0.05f);
    EXPECT_LT(sideMasks.TopDust, 0.05f);
}

TEST(SurfaceAgingMaskTests, HeightMaskSupportsLocalWorldGroundProximityAndInvert)
{
    Components::SurfaceHeightMaskSettings h{};
    h.NoiseBreakup = 0.0f;
    h.Falloff = 0.05f;

    h.Mode = Components::SurfaceHeightMaskMode::ObjectLocal;
    h.MinHeight = 0.2f;
    h.MaxHeight = 0.8f;
    EXPECT_GT(EvaluateHeightMask(0.5f, 0.0f, {}, h, 1u), 0.95f);
    EXPECT_LT(EvaluateHeightMask(0.05f, 0.0f, {}, h, 1u), 0.05f);

    h.Invert = true;
    EXPECT_LT(EvaluateHeightMask(0.5f, 0.0f, {}, h, 1u), 0.05f);
    EXPECT_GT(EvaluateHeightMask(0.05f, 0.0f, {}, h, 1u), 0.95f);

    h.Invert = false;
    h.Mode = Components::SurfaceHeightMaskMode::GroundProximity;
    h.GroundHeight = 10.0f;
    h.MinHeight = 0.0f;
    h.MaxHeight = 1.0f;
    h.Falloff = 0.5f;
    EXPECT_GT(EvaluateHeightMask(0.0f, 10.2f, {}, h, 1u), 0.9f);
    EXPECT_LT(EvaluateHeightMask(0.0f, 12.5f, {}, h, 1u), 0.05f);
}

TEST(SurfaceAgingMaskTests, AllSixLayersAndDebugViewsProduceValidPbrOutputs)
{
    Components::SurfaceAging cfg{};
    ApplySurfaceAgingPreset(cfg, Components::SurfaceAgingPreset::WeatheredPaintedMetal);
    cfg.Moss.Enabled = true;
    cfg.Moss.Intensity = 0.7f;

    SurfaceSampleInput in{};
    in.WorldPosition = {0.4f, 0.25f, 0.6f};
    in.LocalPosition = in.WorldPosition;
    in.WorldNormal = {0.0f, 1.0f, 0.0f};
    in.LocalNormal = in.WorldNormal;
    in.SignedCurvature = 0.7f;
    in.Convexity = 0.7f;
    in.Cavity = 0.4f;
    in.LocalHeight01 = 0.2f;

    SurfaceAgingPbrSample base{};
    SurfaceAgingMaskSample masks{};
    const SurfaceAgingPbrSample aged = EvaluateSurfaceAgingPbr(cfg, in, base, nullptr, &masks);

    EXPECT_GT(masks.EdgeWear, 0.1f);
    EXPECT_GT(masks.Moss, 0.05f);
    EXPECT_GE(aged.Roughness, 0.04f);
    EXPECT_LE(aged.Roughness, 1.0f);
    EXPECT_GE(aged.AmbientOcclusion, 0.0f);
    EXPECT_LE(aged.AmbientOcclusion, 1.0f);

    for (uint8 dv = 0u; dv <= static_cast<uint8>(Components::SurfaceAgingDebugView::LocalBrushMask); ++dv)
    {
        const ColorLinear c = EvaluateDebugViewColor(static_cast<Components::SurfaceAgingDebugView>(dv),
                                                     masks, in.SignedCurvature);
        EXPECT_TRUE(std::isfinite(c.r) && std::isfinite(c.g) && std::isfinite(c.b));
    }
}

TEST(SurfaceAging3DTests, GeneratesCurledPaintPeelsMicroScatterAndMossTufts)
{
    const Mesh sphere = Engine::Renderer::PrimitiveGenerator::GenerateSphere(0.75f, 24u, 16u);
    const AnalyzedMeshAttributes attrs = AnalyzeMeshSurface(sphere);

    Components::SurfaceAging cfg{};
    ApplySurfaceAgingPreset(cfg, Components::SurfaceAgingPreset::AbandonedPlaster);
    cfg.DecayingPaint.Generate3DPeels = true;
    cfg.DecayingPaint.PeelDensity = 0.95f;
    cfg.DecayingPaint.PeelMaxFlakes = 120u;
    cfg.Moss.Enabled = true;
    cfg.Moss.Intensity = 0.85f;
    cfg.Moss.Spawn3DTufts = true;
    cfg.Moss.TuftDensity = 0.85f;
    cfg.Moss.Species = Components::SurfaceMossSpecies::Mixed;
    cfg.MicroScatter.Enabled = true;
    cfg.MicroScatter.Density = 0.85f;

    const auto peels = GeneratePaintPeelGeometry(sphere, attrs, cfg, Mathematics::Matrix4x4::Identity(), -0.75f);
    EXPECT_GT(peels.FlakeCount, 0u);
    EXPECT_LE(peels.FlakeCount, cfg.DecayingPaint.PeelMaxFlakes);
    EXPECT_FALSE(peels.FlakeMesh.Vertices.empty());
    EXPECT_FALSE(peels.FlakeMesh.Indices.empty());
    EXPECT_TRUE(peels.FlakeMesh.HasColor0());

    // Every 3D peel flake must be strictly anchored on the fC == 0 torn-paint contour, straddling
    // intact paint behind its root (-LocalPeelDir) and torn exposed substrate ahead (+LocalPeelDir).
    const float32 probeDist = std::clamp(cfg.DecayingPaint.PeelScale * 0.40f, 0.014f, 0.045f);
    for (const PaintPeelAnchor& anchor : peels.Anchors)
    {
        const OrientationMaskWeights orient = EvaluateOrientationWeights(
            anchor.LocalNormal, anchor.LocalNormal, anchor.WorldPosition, cfg.Orientation, cfg.Seed);
        // Approximate curvature on unit-ish sphere (0.75 radius): compute from closest mesh vertex.
        float32 bestDistSq = std::numeric_limits<float32>::max();
        float32 curv = 0.0f;
        float32 lh01 = 0.5f;
        for (size_t vi = 0; vi < sphere.Vertices.size(); ++vi)
        {
            const auto& v = sphere.Vertices[vi];
            const Mathematics::Vector3 vp(v.Position[0], v.Position[1], v.Position[2]);
            const float32 dSq = (vp - anchor.WorldPosition).LengthSquared();
            if (dSq < bestDistSq)
            {
                bestDistSq = dSq;
                curv = attrs.SignedCurvature[vi];
                lh01 = attrs.LocalHeight[vi];
            }
        }
        Components::SurfaceHeightMaskSettings hCfg = cfg.Height;
        hCfg.GroundHeight = -0.75f;
        const float32 hMask = EvaluateHeightMask(lh01, anchor.WorldPosition.y, anchor.WorldPosition, hCfg, cfg.Seed);
        const float32 fAtRoot = EvaluateSharedPaintDecayField(
            cfg, anchor.WorldPosition, curv, orient.Top, orient.Side, hMask, 0.0f);
        const float32 fIntact = EvaluateSharedPaintDecayField(
            cfg, anchor.WorldPosition - anchor.LocalPeelDir * probeDist, curv, orient.Top, orient.Side, hMask, 0.0f);
        const float32 fTorn = EvaluateSharedPaintDecayField(
            cfg, anchor.WorldPosition + anchor.LocalPeelDir * probeDist, curv, orient.Top, orient.Side, hMask, 0.0f);
        EXPECT_NEAR(fAtRoot, 0.0f, 0.035f);
        EXPECT_GT(fIntact, 0.0f);
        EXPECT_LT(fTorn, 0.0f);
    }

    // Verify every micro-scatter archetype builds valid 3D geometry.
    for (uint32 k = 0u; k < kMicroScatterKindCount; ++k)
    {
        const Mesh archetype = BuildMicroScatterArchetypeMesh(static_cast<MicroScatterKind>(k), 7u);
        EXPECT_FALSE(archetype.Vertices.empty());
        EXPECT_FALSE(archetype.Indices.empty());
    }

    const auto scatter =
        GenerateMeshMicroScatter(sphere, attrs, cfg, Mathematics::Matrix4x4::Identity(), -0.75f, peels.Anchors);
    EXPECT_GT(scatter.size(), 0u);

    const auto tufts = GenerateMeshMossTufts(sphere, attrs, cfg, Mathematics::Matrix4x4::Identity(), -0.75f);
    EXPECT_GT(tufts.size(), 0u);
}

TEST(SurfaceAgingTerrainTests, GeneratesCurvatureDrivenTerrainScatterAndMoss)
{
    const Terrain::HeightfieldData hf = BuildRidgeAndValleyTerrain(65u);
    TerrainHeightfieldFrame frame{};
    frame.SizeX = 64.0f;
    frame.SizeZ = 64.0f;
    frame.HeightScale = 16.0f;

    Components::SurfaceAging cfg{};
    ApplySurfaceAgingPreset(cfg, Components::SurfaceAgingPreset::MuddyTerrainDebris);

    const auto scatter = GenerateTerrainMicroScatter(hf, frame, cfg, {48.0f, 0.0f, 32.0f}, 18.0f);
    EXPECT_GT(scatter.size(), 0u);

    const auto tufts = GenerateTerrainMossTufts(hf, frame, cfg, {48.0f, 0.0f, 32.0f}, 18.0f);
    EXPECT_GT(tufts.size(), 0u);
}

TEST(SurfaceAgingApiTests, LocalBrushMaskBoostEraseAndScriptApiWorkOnEcsWorld)
{
    ECS::World world;
    const ECS::EntityHandle entity = world.CreateEntity();
    world.AddComponentImmediate(entity, Components::Transform{});
    world.AddComponentImmediate(entity, Components::WorldTransform{});

    ASSERT_TRUE(Script::ApplyPreset(world, entity, Script::AgingPreset::AgedConcreteMoss));
    EXPECT_TRUE(world.HasComponent<Components::SurfaceAging>(entity));
    ASSERT_TRUE(Script::SetDebugView(world, entity, Script::AgingDebugView::Curvature));
    EXPECT_EQ(world.GetComponent<Components::SurfaceAging>(entity)->DebugView,
              Components::SurfaceAgingDebugView::Curvature);

    const auto before = Script::QueryMasks(world, entity, {0.0f, 0.1f, 0.0f}, {0.0f, 1.0f, 0.0f}, 0.0f, 0.1f);
    ASSERT_TRUE(Script::PaintMaskStroke(world, entity, {0.0f, 0.1f, 0.0f}, 1.0f, 1.0f,
                                        Script::AgingBrushMode::Boost,
                                        Script::AgingMaskLayer::Global));
    const auto boosted = Script::QueryMasks(world, entity, {0.0f, 0.1f, 0.0f}, {0.0f, 1.0f, 0.0f}, 0.0f, 0.1f);
    EXPECT_GT(boosted.LocalBrushDelta, before.LocalBrushDelta);

    ASSERT_TRUE(Script::ClearBrushMask(world, entity));
    ASSERT_TRUE(Script::PaintMaskStroke(world, entity, {0.0f, 0.1f, 0.0f}, 1.0f, 1.0f,
                                        Script::AgingBrushMode::Erase,
                                        Script::AgingMaskLayer::Global));
    const auto erased = Script::QueryMasks(world, entity, {0.0f, 0.1f, 0.0f}, {0.0f, 1.0f, 0.0f}, 0.0f, 0.1f);
    EXPECT_LT(erased.LocalBrushDelta, 0.0f);
}

TEST(SurfaceAgingShaderTests, SurfaceAgingAndFlakeShadersCompileToSpirV)
{
    const std::filesystem::path shaderDir = GE_RENDERING_SHADER_DIR;
    const std::filesystem::path tempRoot =
        std::filesystem::temp_directory_path() / ("ge_surface_aging_shader_test_" + GUID::Generate().ToString());
    std::error_code ec;
    std::filesystem::create_directories(tempRoot, ec);

    Rendering::MaterialBuildContext ctx{};
    ctx.AdapterShaderDir = shaderDir;
    ctx.CacheRoot = tempRoot / "Cache";

    // 1. Main non-destructive 6-layer PBR surface aging shader
    {
        // Regression guard: surface_aging.glsl must evaluate in world space (matching CPU 3D peels)
        // and use per-pixel tangent finite differences rather than 2x2 quad dFdx/dFdy normal derivatives.
        std::ifstream shaderStream(shaderDir / "Surfaces/surface_aging.glsl");
        ASSERT_TRUE(shaderStream.is_open());
        const std::string shaderSource((std::istreambuf_iterator<char>(shaderStream)),
                                       std::istreambuf_iterator<char>());
        EXPECT_NE(shaderSource.find("sIn.positionWS"), std::string::npos);
        EXPECT_EQ(shaderSource.find("positionRelWS"), std::string::npos);
        EXPECT_EQ(shaderSource.find("dFdx("), std::string::npos);
        EXPECT_EQ(shaderSource.find("dFdy("), std::string::npos);

        MaterialDocument doc = MaterialDocument::CreateDefaultPBR("SurfaceAgingOverlay");
        doc.surfaceShader = "Surfaces/surface_aging.glsl";
        doc.textures["albedoMap"] = "";
        doc.textures["normalMap"] = "";
        doc.textures["metallicRoughnessMap"] = "";
        doc.textures["aoMap"] = "";
        doc.textures["mossAlbedoMap"] = "";

        const auto res = Rendering::BuildMaterialToShaderPackage(
            doc, tempRoot / "overlay.material", "SurfaceAgingOverlay", ctx,
            Rendering::ShaderSourceKind::SpirV,
            Rendering::MaterialKeyword::Instanced | Rendering::MaterialKeyword::ForwardPlus);
        for (const auto& err : res.errors)
            ADD_FAILURE() << "surface_aging.glsl error: " << err;
        ASSERT_TRUE(res.success);
        ASSERT_NE(res.package, nullptr);
        EXPECT_FALSE(res.package->stageBytes.at("vs").empty());
        EXPECT_FALSE(res.package->stageBytes.at("fs").empty());
    }

    // 2. Double-sided 3D curled paint-peel flake shader
    {
        MaterialDocument doc = MaterialDocument::CreateDefaultPBR("SurfaceAgingPaintPeels");
        doc.surfaceShader = "Surfaces/surface_aging_flake.glsl";
        doc.doubleSided = true;
        doc.alphaMode = MaterialAlphaMode::Mask;

        const auto res = Rendering::BuildMaterialToShaderPackage(
            doc, tempRoot / "flake.material", "SurfaceAgingPaintPeels", ctx,
            Rendering::ShaderSourceKind::SpirV,
            Rendering::MaterialKeyword::Instanced | Rendering::MaterialKeyword::ForwardPlus);
        for (const auto& err : res.errors)
            ADD_FAILURE() << "surface_aging_flake.glsl error: " << err;
        ASSERT_TRUE(res.success);
        ASSERT_NE(res.package, nullptr);
        EXPECT_FALSE(res.package->stageBytes.at("vs").empty());
        EXPECT_FALSE(res.package->stageBytes.at("fs").empty());
    }

    std::filesystem::remove_all(tempRoot, ec);
}

} // namespace GameEngine::SurfaceAging
