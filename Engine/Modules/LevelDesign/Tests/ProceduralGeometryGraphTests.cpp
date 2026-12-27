#include "LevelDesign/ProceduralGeometryGraph.h"

#include <gtest/gtest.h>

#include <cmath>
#include <string>

namespace GameEngine::LevelDesign
{

namespace
{

ProceduralEvalResult EvaluateGrid(std::string_view seed, std::string_view step)
{
    const std::string graph = R"({
        "kind":"procedural_geometry",
        "nodes":[
            {"id":"grid","typeId":"GridPoints","parameters":{"columns":2,"rows":1,"seed":)" +
        std::string(seed) + R"(,"stepX":)" + std::string(step) + R"(}},
            {"id":"spawn","typeId":"MeshInstanceSpawner","parameters":{"meshes":["Models/Tree.glb"]}},
            {"id":"out","typeId":"GeometryOutput"}
        ],
        "links":[
            {"id":"a","sourceNodeId":"grid","sourcePinId":"out","targetNodeId":"spawn","targetPinId":"points"},
            {"id":"b","sourceNodeId":"spawn","sourcePinId":"out","targetNodeId":"out","targetPinId":"in"}
        ]
    })";
    return EvaluateProceduralGeometryGraphJson(graph);
}

TEST(ProceduralGeometryGraph, RetainsAllSeedBitsAndRejectsOutOfRangeParameters)
{
    const auto first = EvaluateGrid("16777216", "2");
    const auto next = EvaluateGrid("16777217", R"(" +2.5e0 ")");
    const auto text = EvaluateGrid(R"("16777217.0")", "2");
    const auto maximum = EvaluateGrid("4294967295", "2");
    const auto zero = EvaluateGrid("0", "2");
    for (const auto* result : {&first, &next, &text, &maximum, &zero})
    {
        ASSERT_TRUE(result->Success);
        ASSERT_EQ(result->Instances.size(), 2u);
    }
    EXPECT_NE(first.Instances.front().Seed, next.Instances.front().Seed);
    EXPECT_EQ(next.Instances.front().Seed, text.Instances.front().Seed);
    EXPECT_NE(maximum.Instances.front().Seed, zero.Instances.front().Seed);
    EXPECT_FLOAT_EQ(next.Instances.front().Position.x, -1.25f);

    for (const auto seed : {"-1", "4294967296", "1.5", R"("17junk")", R"("1e40")"})
    {
        const auto invalid = EvaluateGrid(seed, R"("12junk")");
        ASSERT_EQ(invalid.Instances.size(), 2u);
        EXPECT_EQ(invalid.Instances.front().Seed, zero.Instances.front().Seed) << seed;
        EXPECT_FLOAT_EQ(invalid.Instances.front().Position.x, -1.0f);
    }
    for (const auto step : {R"("nan")", R"("inf")", "1e90", R"("0x10")", "null"})
    {
        const auto invalid = EvaluateGrid("0", step);
        ASSERT_EQ(invalid.Instances.size(), 2u);
        EXPECT_FLOAT_EQ(invalid.Instances.front().Position.x, -1.0f) << step;
    }
}

TEST(ProceduralGeometryGraph, BoundsPrimitiveSubdivisionsWithoutLimitingSeeds)
{
    const auto planeFaces = [](std::string_view subdivisions) -> size_t {
        const std::string graph = R"({
            "kind":"procedural_geometry",
            "nodes":[
                {"id":"plane","typeId":"PrimitivePlane","parameters":{)" + std::string(subdivisions) + R"(}},
                {"id":"out","typeId":"GeometryOutput"}
            ],
            "links":[{"id":"a","sourceNodeId":"plane","sourcePinId":"out","targetNodeId":"out","targetPinId":"in"}]
        })";
        const auto result = EvaluateProceduralGeometryGraphJson(graph);
        EXPECT_TRUE(result.Success);
        return result.Meshes.empty() ? 0u : result.Meshes.front().Mesh.Faces.size();
    };
    EXPECT_EQ(planeFaces(R"("segsX":"1025","segsZ":2)"), 2050u);
    EXPECT_EQ(planeFaces(R"("segsX":1025,"segsZ":1024)"), 1u);
    EXPECT_EQ(planeFaces(R"("segsX":4294967295,"segsZ":"4294967295")"), 1u);
}

TEST(ProceduralGeometryGraph, UnavailableSurfacesStillConsumeTheSamplingBudget)
{
    ProceduralEvalContext context;
    context.MaxPointsPerNode = 2;
    context.SceneFootprints.resize(2);
    uint32 attempts = 0;
    context.SampleSurface = [&attempts](float32, float32) {
        ++attempts;
        ProceduralSurfaceSample sample;
        sample.Valid = false;
        return sample;
    };
    for (const auto sampler : {"CanopySampler", "TerrainSampler"})
    {
        attempts = 0;
        const std::string graph = R"({
            "kind":"procedural_geometry",
            "nodes":[
                {"id":"points","typeId":")" + std::string(sampler) + R"(","parameters":{"pointsPerCanopy":10}},
                {"id":"out","typeId":"GeometryOutput"}
            ],
            "links":[{"id":"a","sourceNodeId":"points","sourcePinId":"out","targetNodeId":"out","targetPinId":"in"}]
        })";
        const auto result = EvaluateProceduralGeometryGraphJson(graph, context);
        EXPECT_TRUE(result.Instances.empty());
        EXPECT_EQ(attempts, context.MaxPointsPerNode) << sampler;
    }
}

TEST(ProceduralGeometryGraph, GeometryScriptPrimitivesAndEditOpsStayUnbaked)
{
    const std::string graphJson = R"({
        "version": 2,
        "kind": "procedural_geometry",
        "nodes": [
            {
                "id": "n_box",
                "typeId": "PrimitiveBox",
                "parameters": { "sizeX": 2.0, "sizeY": 3.0, "sizeZ": 1.0 }
            },
            {
                "id": "n_extrude",
                "typeId": "ExtrudeFaces",
                "parameters": { "distance": 0.5, "faces": [0] }
            },
            {
                "id": "n_move",
                "typeId": "TransformMesh",
                "parameters": { "translationX": 1.0, "translationY": 2.0, "translationZ": 3.0 }
            },
            {
                "id": "n_mat",
                "typeId": "SetFaceMaterial",
                "parameters": { "materialSlot": 0, "materialPath": "Materials/M_Wall.material" }
            },
            {
                "id": "n_out",
                "typeId": "GeometryOutput",
                "parameters": {}
            }
        ],
        "links": [
            { "id": "l0", "sourceNodeId": "n_box", "sourcePinId": "out", "targetNodeId": "n_extrude", "targetPinId": "mesh" },
            { "id": "l1", "sourceNodeId": "n_extrude", "sourcePinId": "out", "targetNodeId": "n_move", "targetPinId": "mesh" },
            { "id": "l2", "sourceNodeId": "n_move", "sourcePinId": "out", "targetNodeId": "n_mat", "targetPinId": "mesh" },
            { "id": "l3", "sourceNodeId": "n_mat", "sourcePinId": "out", "targetNodeId": "n_out", "targetPinId": "in" }
        ]
    })";

    const ProceduralEvalResult result = EvaluateProceduralGeometryGraphJson(graphJson);
    EXPECT_TRUE(result.Success);
    ASSERT_EQ(result.Meshes.size(), 1u);
    EXPECT_FALSE(result.Meshes[0].Mesh.Empty());
    EXPECT_GT(result.Meshes[0].Mesh.Faces.size(), 6u);
    EXPECT_EQ(result.Meshes[0].MaterialPath, "Materials/M_Wall.material");
}

TEST(ProceduralGeometryGraph, SdfBooleanDifferenceExtractsClosedMesh)
{
    const std::string graphJson = R"({
        "version": 2,
        "kind": "procedural_geometry",
        "nodes": [
            { "id": "box", "typeId": "SdfBox", "parameters": { "halfExtentsX": 1.0, "halfExtentsY": 1.0, "halfExtentsZ": 1.0 } },
            { "id": "hole", "typeId": "SdfSphere", "parameters": { "radius": 0.65 } },
            { "id": "diff", "typeId": "SdfDifference", "parameters": {} },
            { "id": "mesh", "typeId": "SdfToMesh", "parameters": { "resolution": 20 } },
            { "id": "out", "typeId": "GeometryOutput", "parameters": {} }
        ],
        "links": [
            { "id": "l0", "sourceNodeId": "box", "sourcePinId": "out", "targetNodeId": "diff", "targetPinId": "a" },
            { "id": "l1", "sourceNodeId": "hole", "sourcePinId": "out", "targetNodeId": "diff", "targetPinId": "b" },
            { "id": "l2", "sourceNodeId": "diff", "sourcePinId": "out", "targetNodeId": "mesh", "targetPinId": "sdf" },
            { "id": "l3", "sourceNodeId": "mesh", "sourcePinId": "out", "targetNodeId": "out", "targetPinId": "in" }
        ]
    })";

    const ProceduralEvalResult result = EvaluateProceduralGeometryGraphJson(graphJson);
    EXPECT_TRUE(result.Success);
    ASSERT_EQ(result.Meshes.size(), 1u);
    EXPECT_GT(result.Meshes[0].Mesh.Faces.size(), 100u);
}

TEST(ProceduralGeometryGraph, PcgSurfaceScatterFilterTransformAndSpawnerAreDeterministic)
{
    const std::string graphJson = R"({
        "version": 2,
        "kind": "procedural_geometry",
        "nodes": [
            {
                "id": "sampler",
                "typeId": "SurfaceSampler",
                "parameters": { "pointsPerSquareMeter": 0.25, "looseness": 0.8, "boundsExtentX": 10.0, "boundsExtentY": 2.0, "boundsExtentZ": 10.0 }
            },
            {
                "id": "filter",
                "typeId": "DensityFilter",
                "parameters": { "lowerBound": 0.35, "upperBound": 1.0 }
            },
            {
                "id": "xform",
                "typeId": "TransformPoints",
                "parameters": { "rotationMinY": 0.0, "rotationMaxY": 360.0, "scaleMinX": 0.8, "scaleMaxX": 1.3, "uniformScale": true }
            },
            {
                "id": "spawn",
                "typeId": "MeshInstanceSpawner",
                "parameters": { "meshes": ["Models/SM_Pine.glb", "Models/SM_Rock.glb"] }
            },
            {
                "id": "out",
                "typeId": "GeometryOutput",
                "parameters": {}
            }
        ],
        "links": [
            { "id": "l0", "sourceNodeId": "sampler", "sourcePinId": "out", "targetNodeId": "filter", "targetPinId": "points" },
            { "id": "l1", "sourceNodeId": "filter", "sourcePinId": "out", "targetNodeId": "xform", "targetPinId": "points" },
            { "id": "l2", "sourceNodeId": "xform", "sourcePinId": "out", "targetNodeId": "spawn", "targetPinId": "points" },
            { "id": "l3", "sourceNodeId": "spawn", "sourcePinId": "out", "targetNodeId": "out", "targetPinId": "in" }
        ]
    })";

    ProceduralEvalContext ctx{};
    ctx.Seed = 42u;
    ctx.SampleSurfaceHeight = [](float32 x, float32 z) { return 0.1f * x + 0.05f * z; };

    const ProceduralEvalResult runA = EvaluateProceduralGeometryGraphJson(graphJson, ctx);
    const ProceduralEvalResult runB = EvaluateProceduralGeometryGraphJson(graphJson, ctx);

    EXPECT_TRUE(runA.Success);
    EXPECT_FALSE(runA.Instances.empty());
    ASSERT_EQ(runA.Instances.size(), runB.Instances.size());
    for (size_t i = 0; i < runA.Instances.size(); ++i)
    {
        EXPECT_EQ(runA.Instances[i].MeshPath, runB.Instances[i].MeshPath);
        EXPECT_FLOAT_EQ(runA.Instances[i].Position.x, runB.Instances[i].Position.x);
        EXPECT_FLOAT_EQ(runA.Instances[i].Position.y, runB.Instances[i].Position.y);
        EXPECT_FLOAT_EQ(runA.Instances[i].Position.z, runB.Instances[i].Position.z);
        EXPECT_NEAR(runA.Instances[i].Position.y,
                    0.1f * runA.Instances[i].Position.x + 0.05f * runA.Instances[i].Position.z,
                    1.0e-4f);
    }
}

TEST(ProceduralGeometryGraph, SplineSamplerSpawnsAlongPolyline)
{
    const std::string graphJson = R"({
        "version": 2,
        "kind": "procedural_geometry",
        "nodes": [
            { "id": "spline", "typeId": "SplineSampler", "parameters": { "spacing": 2.0 } },
            { "id": "spawn", "typeId": "MeshInstanceSpawner", "parameters": { "meshPath": "Models/SM_Post.glb" } },
            { "id": "out", "typeId": "GeometryOutput", "parameters": {} }
        ],
        "links": [
            { "id": "l0", "sourceNodeId": "spline", "sourcePinId": "out", "targetNodeId": "spawn", "targetPinId": "points" },
            { "id": "l1", "sourceNodeId": "spawn", "sourcePinId": "out", "targetNodeId": "out", "targetPinId": "in" }
        ]
    })";

    ProceduralEvalContext ctx{};
    ctx.Spline.Points = {{0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 10.0f}};
    const ProceduralEvalResult result = EvaluateProceduralGeometryGraphJson(graphJson, ctx);
    EXPECT_TRUE(result.Success);
    EXPECT_EQ(result.Instances.size(), 6u);
    EXPECT_FLOAT_EQ(result.Instances.front().Position.z, 0.0f);
    EXPECT_FLOAT_EQ(result.Instances.back().Position.z, 10.0f);
}

TEST(ProceduralGeometryGraph, DetectsCyclesCleanly)
{
    const std::string graphJson = R"({
        "version": 2,
        "kind": "procedural_geometry",
        "nodes": [
            { "id": "a", "typeId": "TransformMesh", "parameters": {} },
            { "id": "b", "typeId": "TransformMesh", "parameters": {} },
            { "id": "out", "typeId": "GeometryOutput", "parameters": {} }
        ],
        "links": [
            { "id": "l0", "sourceNodeId": "b", "sourcePinId": "out", "targetNodeId": "a", "targetPinId": "mesh" },
            { "id": "l1", "sourceNodeId": "a", "sourcePinId": "out", "targetNodeId": "b", "targetPinId": "mesh" },
            { "id": "l2", "sourceNodeId": "b", "sourcePinId": "out", "targetNodeId": "out", "targetPinId": "in" }
        ]
    })";

    const ProceduralEvalResult result = EvaluateProceduralGeometryGraphJson(graphJson);
    EXPECT_FALSE(result.Success);
    EXPECT_FALSE(result.Diagnostics.empty());
}

TEST(ProceduralGeometryGraph, CanopyMushroomClustersInheritSpeciesAndRepelApart)
{
    const std::string graphJson = R"({
        "version": 1,
        "kind": "procedural_geometry",
        "nodes": [
            {
                "id": "canopy",
                "typeId": "CanopySampler",
                "parameters": {
                    "nameFilter": "Oak,Pine",
                    "categoryFilter": "tree",
                    "pointsPerCanopy": 20,
                    "innerRadiusFraction": 0.2,
                    "outerRadiusFraction": 0.9
                }
            },
            {
                "id": "thin",
                "typeId": "RandomFilter",
                "parameters": { "keepProbability": 0.5, "maxPoints": 6 }
            },
            {
                "id": "slope",
                "typeId": "TerrainRuleFilter",
                "parameters": { "maxSlopeDeg": 45.0 }
            },
            {
                "id": "species",
                "typeId": "AssignMeshAttribute",
                "parameters": {
                    "meshes": ["ShroomRed", "ShroomCap", "ShroomMorel"],
                    "weights": [1.0, 1.0, 1.0]
                }
            },
            {
                "id": "clusters",
                "typeId": "DuplicatePoints",
                "parameters": {
                    "minCount": 3,
                    "maxCount": 6,
                    "minRadius": 0.05,
                    "maxRadius": 0.35,
                    "keepOriginal": true,
                    "snapToSurface": true
                }
            },
            {
                "id": "repel",
                "typeId": "RepelPoints",
                "parameters": {
                    "minDistance": 0.3,
                    "iterations": 24,
                    "strength": 0.7,
                    "sameClusterOnly": true,
                    "snapToSurface": true,
                    "pruneRemainingOverlaps": true
                }
            },
            { "id": "spawn", "typeId": "MeshInstanceSpawner", "parameters": {} },
            { "id": "out", "typeId": "GeometryOutput", "parameters": {} }
        ],
        "links": [
            { "id": "l1", "sourceNodeId": "canopy", "sourcePortId": "points", "targetNodeId": "thin", "targetPortId": "points" },
            { "id": "l2", "sourceNodeId": "thin", "sourcePortId": "points", "targetNodeId": "slope", "targetPortId": "points" },
            { "id": "l3", "sourceNodeId": "slope", "sourcePortId": "points", "targetNodeId": "species", "targetPortId": "points" },
            { "id": "l4", "sourceNodeId": "species", "sourcePortId": "points", "targetNodeId": "clusters", "targetPortId": "points" },
            { "id": "l5", "sourceNodeId": "clusters", "sourcePortId": "points", "targetNodeId": "repel", "targetPortId": "points" },
            { "id": "l6", "sourceNodeId": "repel", "sourcePortId": "points", "targetNodeId": "spawn", "targetPortId": "points" },
            { "id": "l7", "sourceNodeId": "spawn", "sourcePortId": "instances", "targetNodeId": "out", "targetPortId": "in" }
        ]
    })";

    ProceduralEvalContext ctx{};
    ctx.Seed = 42u;
    ctx.SampleSurface = [](float32 x, float32 z) -> ProceduralSurfaceSample
    {
        ProceduralSurfaceSample s{};
        s.Height = 0.05f * x + 0.02f * z;
        s.Normal = {0.0f, 1.0f, 0.0f};
        s.SlopeDegrees = 3.5f;
        s.Valid = true;
        return s;
    };
    ctx.SceneFootprints = {
        {"Oak Tree A", "", "tree", {0.0f, 0.0f, 0.0f}, 0.4f, 3.0f, 5.0f},
        {"Pine Tree B", "", "tree", {12.0f, 0.0f, 0.0f}, 0.4f, 2.5f, 6.0f},
        {"Boulder", "", "entity", {-20.0f, 0.0f, 0.0f}, 2.0f, 4.0f, 2.0f},
    };

    const ProceduralEvalResult runA = EvaluateProceduralGeometryGraphJson(graphJson, ctx);
    const ProceduralEvalResult runB = EvaluateProceduralGeometryGraphJson(graphJson, ctx);
    ASSERT_TRUE(runA.Success);
    ASSERT_GT(runA.Instances.size(), 6u);
    ASSERT_EQ(runA.Instances.size(), runB.Instances.size());

    for (size_t i = 0; i < runA.Instances.size(); ++i)
    {
        const auto& inst = runA.Instances[i];
        EXPECT_EQ(inst.MeshPath, runB.Instances[i].MeshPath);
        EXPECT_NEAR(inst.Position.y, 0.05f * inst.Position.x + 0.02f * inst.Position.z, 1.0e-4f);
        // Must spawn under Oak (x~0) or Pine (x~12), never near Boulder (x~-20).
        const float32 distOak = std::hypot(inst.Position.x - 0.0f, inst.Position.z - 0.0f);
        const float32 distPine = std::hypot(inst.Position.x - 12.0f, inst.Position.z - 0.0f);
        const float32 distBoulder = std::hypot(inst.Position.x + 20.0f, inst.Position.z - 0.0f);
        EXPECT_GT(distBoulder, 10.0f);
        EXPECT_TRUE(distOak <= 5.5f || distPine <= 5.0f);
    }

    // Verify all spawned instances sharing a tight neighborhood after repel respect minDistance * 0.95.
    for (size_t i = 0; i < runA.Instances.size(); ++i)
    {
        for (size_t j = i + 1; j < runA.Instances.size(); ++j)
        {
            if (runA.Instances[i].MeshPath != runA.Instances[j].MeshPath)
                continue;
            const float32 d = std::hypot(runA.Instances[i].Position.x - runA.Instances[j].Position.x,
                                         runA.Instances[i].Position.z - runA.Instances[j].Position.z);
            // Separate trees are far apart; same-cluster pairs are repelled/pruned apart.
            EXPECT_GE(d, 0.28f);
        }
    }
}

TEST(ProceduralGeometryGraph, TerrainRuleFilterAndSpatialExclusionWorkTogether)
{
    const std::string graphJson = R"({
        "version": 1,
        "kind": "procedural_geometry",
        "nodes": [
            { "id": "src", "typeId": "TerrainSampler", "parameters": { "pointsPerSquareMeter": 0.5, "boundsExtent": [4, 1, 4], "looseness": 0.0 } },
            { "id": "rule", "typeId": "TerrainRuleFilter", "parameters": { "maxSlopeDeg": 20.0, "materialSlot": 0, "minMaterialWeight": 0.6 } },
            { "id": "excl", "typeId": "SpatialExclusionFilter", "parameters": { "nameFilter": "Boulder", "clearance": 1.0 } },
            { "id": "spawn", "typeId": "MeshInstanceSpawner", "parameters": { "meshPath": "Primitive:Sphere" } },
            { "id": "out", "typeId": "GeometryOutput", "parameters": {} }
        ],
        "links": [
            { "id": "l1", "sourceNodeId": "src", "sourcePortId": "points", "targetNodeId": "rule", "targetPortId": "points" },
            { "id": "l2", "sourceNodeId": "rule", "sourcePortId": "points", "targetNodeId": "excl", "targetPortId": "points" },
            { "id": "l3", "sourceNodeId": "excl", "sourcePortId": "points", "targetNodeId": "spawn", "targetPortId": "points" },
            { "id": "l4", "sourceNodeId": "spawn", "sourcePortId": "instances", "targetNodeId": "out", "targetPortId": "in" }
        ]
    })";

    ProceduralEvalContext ctx{};
    ctx.SampleSurface = [](float32 x, float32 z) -> ProceduralSurfaceSample
    {
        ProceduralSurfaceSample s{};
        s.Height = 0.0f;
        s.SlopeDegrees = (x > 1.5f) ? 35.0f : 5.0f;
        s.SplatWeights = (z > 1.5f) ? std::array<float32, 4>{0.1f, 0.9f, 0.0f, 0.0f}
                                    : std::array<float32, 4>{0.9f, 0.1f, 0.0f, 0.0f};
        s.Valid = true;
        return s;
    };
    ctx.SceneFootprints = {
        {"Boulder", "", "entity", {-2.0f, 0.0f, -2.0f}, 0.5f, 0.5f, 1.0f},
    };

    const ProceduralEvalResult result = EvaluateProceduralGeometryGraphJson(graphJson, ctx);
    ASSERT_TRUE(result.Success);
    ASSERT_FALSE(result.Instances.empty());
    for (const auto& inst : result.Instances)
    {
        EXPECT_LE(inst.Position.x, 1.5f);
        EXPECT_LE(inst.Position.z, 1.5f);
        const float32 distBoulder = std::hypot(inst.Position.x + 2.0f, inst.Position.z + 2.0f);
        EXPECT_GT(distBoulder, 1.49f);
    }
}

} // namespace

} // namespace GameEngine::LevelDesign
