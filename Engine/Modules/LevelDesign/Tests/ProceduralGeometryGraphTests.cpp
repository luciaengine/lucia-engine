#include "LevelDesign/ProceduralGeometryGraph.h"

#include <gtest/gtest.h>

#include <cmath>
#include <string>

namespace GameEngine::LevelDesign
{

namespace
{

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

} // namespace

} // namespace GameEngine::LevelDesign
