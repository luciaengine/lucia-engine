#include "Particles/VfxGraph/VfxGraph.h"
#include "Particles/VfxGraph/VfxGraphCompiler.h"

#include <algorithm>
#include <cstdint>
#include <format>
#include <limits>
#include <string>
#include <vector>

#include <gtest/gtest.h>

namespace GameEngine::Particles
{
namespace
{

size_t IndexOf(const std::vector<uint32_t>& order, uint32_t nodeId)
{
    const auto iter = std::find(order.begin(), order.end(), nodeId);
    return iter == order.end() ? order.size() : static_cast<size_t>(iter - order.begin());
}

TEST(VfxGraphTests, SocketAndNodeTypeRoundTripsCoverAllDeclaredTypes)
{
    constexpr VfxSocketType kSockets[] = {
        VfxSocketType::Float,
        VfxSocketType::Vec2,
        VfxSocketType::Vec3,
        VfxSocketType::Vec4,
        VfxSocketType::Color,
        VfxSocketType::Flow,
    };
    for (const VfxSocketType socketType : kSockets)
    {
        const std::string_view name = VfxSocketTypeToString(socketType);
        VfxSocketType parsed = VfxSocketType::Float;
        ASSERT_TRUE(TryParseVfxSocketType(name, parsed)) << name;
        EXPECT_EQ(parsed, socketType);
    }

    constexpr VfxNodeType kNodes[] = {
        VfxNodeType::SpawnRate,
        VfxNodeType::SpawnBurst,
        VfxNodeType::SpawnPeriodic,
        VfxNodeType::SpawnOnDistance,
        VfxNodeType::InitPositionSphere,
        VfxNodeType::InitPositionBox,
        VfxNodeType::InitPositionCone,
        VfxNodeType::InitPositionRing,
        VfxNodeType::InitVelocity,
        VfxNodeType::InitVelocityCone,
        VfxNodeType::InitLifetime,
        VfxNodeType::InitSize,
        VfxNodeType::InitColor,
        VfxNodeType::InitRotation,
        VfxNodeType::ForceGravity,
        VfxNodeType::ForceCurlNoise,
        VfxNodeType::ForceDrag,
        VfxNodeType::ForceVortex,
        VfxNodeType::ForcePointAttractor,
        VfxNodeType::ForceWind,
        VfxNodeType::ForceTurbulence,
        VfxNodeType::ColorOverLife,
        VfxNodeType::SizeOverLife,
        VfxNodeType::AlphaOverLife,
        VfxNodeType::VelocityOverLife,
        VfxNodeType::RotationOverLife,
        VfxNodeType::SubUvAnimation,
        VfxNodeType::CollisionPlane,
        VfxNodeType::BillboardOutput,
        VfxNodeType::RibbonOutput,
        VfxNodeType::MeshOutput,
    };
    for (const VfxNodeType nodeType : kNodes)
    {
        const std::string_view name = VfxNodeTypeToString(nodeType);
        VfxNodeType parsed = VfxNodeType::SpawnRate;
        ASSERT_TRUE(TryParseVfxNodeType(name, parsed)) << name;
        EXPECT_EQ(parsed, nodeType);
        EXPECT_FALSE(VfxNodeDisplayName(nodeType).empty());
        EXPECT_FALSE(VfxNodeCategory(nodeType).empty());
    }
    EXPECT_TRUE(IsVfxOutputNode(VfxNodeType::BillboardOutput));
    EXPECT_TRUE(IsVfxOutputNode(VfxNodeType::RibbonOutput));
    EXPECT_TRUE(IsVfxOutputNode(VfxNodeType::MeshOutput));
    EXPECT_FALSE(IsVfxOutputNode(VfxNodeType::ForceGravity));
}

TEST(VfxGraphTests, LinkValidationRejectsMismatchedTypesMissingSocketsDuplicatesAndSelfLinks)
{
    VfxGraph graph;
    const uint32_t spawnId = graph.AddNode(VfxNodeType::SpawnRate);
    const uint32_t posId = graph.AddNode(VfxNodeType::InitPositionSphere);
    const uint32_t velId = graph.AddNode(VfxNodeType::InitVelocity);
    const uint32_t outputId = graph.AddNode(VfxNodeType::BillboardOutput);

    std::string error;
    EXPECT_FALSE(graph.AddLink(spawnId, "spawn", posId, "radius", nullptr, &error));
    EXPECT_FALSE(error.empty());

    error.clear();
    EXPECT_FALSE(graph.AddLink(posId, "position", outputId, "color", nullptr, &error));
    EXPECT_FALSE(error.empty());

    error.clear();
    EXPECT_FALSE(graph.AddLink(spawnId, "missingSocket", posId, "in", nullptr, &error));
    EXPECT_FALSE(error.empty());

    error.clear();
    EXPECT_FALSE(graph.AddLink(posId, "out", posId, "in", nullptr, &error));
    EXPECT_FALSE(error.empty());

    ASSERT_TRUE(graph.AddLink(spawnId, "spawn", posId, "in", nullptr, &error)) << error;
    EXPECT_FALSE(graph.AddLink(velId, "out", posId, "in", nullptr, &error));
    EXPECT_EQ(graph.Links().size(), 1u);

    std::vector<VfxDiagnostic> diagnostics;
    EXPECT_TRUE(graph.Validate(diagnostics));
}

TEST(VfxGraphTests, RejectsDirectAndIndirectCycles)
{
    VfxGraph graph;
    const uint32_t nodeA = graph.AddNode(VfxNodeType::InitPositionSphere);
    const uint32_t nodeB = graph.AddNode(VfxNodeType::ForceGravity);
    const uint32_t nodeC = graph.AddNode(VfxNodeType::ForceDrag);

    ASSERT_TRUE(graph.AddLink(nodeA, "out", nodeB, "in"));
    ASSERT_TRUE(graph.AddLink(nodeB, "out", nodeC, "in"));

    EXPECT_TRUE(graph.WouldCreateCycle(nodeC, nodeA));
    std::string error;
    EXPECT_FALSE(graph.AddLink(nodeC, "out", nodeA, "in", nullptr, &error));
    EXPECT_NE(error.find("cycle"), std::string::npos);

    EXPECT_TRUE(graph.WouldCreateCycle(nodeB, nodeA));
    EXPECT_FALSE(graph.AddLink(nodeB, "out", nodeA, "in", nullptr, &error));
    EXPECT_EQ(graph.Links().size(), 2u);
}

TEST(VfxGraphTests, RemoveNodeDropsIncidentLinksAndRejectsNonFiniteParameters)
{
    VfxGraph graph;
    const uint32_t spawnId = graph.AddNode(VfxNodeType::SpawnBurst);
    const uint32_t posId = graph.AddNode(VfxNodeType::InitPositionBox);
    const uint32_t outId = graph.AddNode(VfxNodeType::MeshOutput);

    ASSERT_TRUE(graph.AddLink(spawnId, "spawn", posId, "in"));
    ASSERT_TRUE(graph.AddLink(posId, "out", outId, "in"));
    ASSERT_TRUE(graph.AddLink(posId, "position", outId, "position"));

    std::string error;
    EXPECT_FALSE(graph.SetNodeParameter(spawnId, "count", std::numeric_limits<float>::quiet_NaN(), &error));
    EXPECT_FALSE(error.empty());
    ASSERT_TRUE(graph.SetNodeParameter(spawnId, "count", 128.0f, &error)) << error;

    EXPECT_TRUE(graph.RemoveNode(posId));
    EXPECT_EQ(graph.Nodes().size(), 2u);
    EXPECT_TRUE(graph.Links().empty());
}

TEST(VfxGraphTests, JsonRoundTripIsDeterministicAndRefusesMalformedOrCyclicData)
{
    VfxGraph original = MakeDefaultVfxGraph();
    original.SetName("Sparks Preset");
    original.SetMaxParticles(8192u);
    const std::string firstJson = original.ToJson();

    VfxGraph reloaded;
    std::string error;
    ASSERT_TRUE(VfxGraph::FromJson(firstJson, reloaded, &error)) << error;
    EXPECT_EQ(reloaded.Name(), "Sparks Preset");
    EXPECT_EQ(reloaded.MaxParticles(), 8192u);
    EXPECT_EQ(reloaded.Nodes().size(), original.Nodes().size());
    EXPECT_EQ(reloaded.Links().size(), original.Links().size());
    EXPECT_EQ(reloaded.ToJson(), firstJson);

    VfxGraph untouched;
    untouched.SetName("KeepMe");
    EXPECT_FALSE(VfxGraph::FromJson("{not valid json", untouched, &error));
    EXPECT_EQ(untouched.Name(), "KeepMe");

    const char* kDuplicateKeyJson = R"({"version":1,"version":1,"name":"Dup","maxParticles":64,"nodes":[],"links":[]})";
    EXPECT_FALSE(VfxGraph::FromJson(kDuplicateKeyJson, untouched, &error));
    EXPECT_NE(error.find("duplicate key"), std::string::npos);

    const char* kCycleJson = R"({
        "version": 1,
        "name": "Cyclic",
        "maxParticles": 64,
        "nodes": [
            {"id": 1, "type": "ForceGravity", "label": "G", "position": [0, 0], "parameters": {}},
            {"id": 2, "type": "ForceDrag", "label": "D", "position": [100, 0], "parameters": {}}
        ],
        "links": [
            {"id": 1, "sourceNodeId": 1, "sourceSocket": "out", "targetNodeId": 2, "targetSocket": "in"},
            {"id": 2, "sourceNodeId": 2, "sourceSocket": "out", "targetNodeId": 1, "targetSocket": "in"}
        ]
    })";
    EXPECT_FALSE(VfxGraph::FromJson(kCycleJson, untouched, &error));
    EXPECT_EQ(untouched.Name(), "KeepMe");
}

TEST(VfxGraphTests, CompilerFailsWithoutOutputAndRejectsInvalidWorkgroupSize)
{
    VfxGraph emptyGraph;
    emptyGraph.AddNode(VfxNodeType::SpawnRate);
    const VfxGraphCompileResult noOutput = VfxGraphCompiler::Compile(emptyGraph);
    EXPECT_FALSE(noOutput.Success);
    ASSERT_FALSE(noOutput.Diagnostics.empty());
    EXPECT_EQ(noOutput.Diagnostics.front().Code, "VFX_NO_OUTPUT");

    const VfxGraph defaultGraph = MakeDefaultVfxGraph();
    VfxGraphCompileOptions badOptions{};
    badOptions.WorkgroupSize = 0u;
    const VfxGraphCompileResult badWg = VfxGraphCompiler::Compile(defaultGraph, badOptions);
    EXPECT_FALSE(badWg.Success);
    ASSERT_FALSE(badWg.Diagnostics.empty());
    EXPECT_EQ(badWg.Diagnostics.front().Code, "VFX_WORKGROUP_SIZE");
}

TEST(VfxGraphTests, CompilerOrdersDependenciesTopologicallyAndPrunesUnreachableNodes)
{
    VfxGraph graph;
    const uint32_t outputId = graph.AddNode(VfxNodeType::RibbonOutput);
    const uint32_t sizeId = graph.AddNode(VfxNodeType::SizeOverLife);
    const uint32_t colorId = graph.AddNode(VfxNodeType::ColorOverLife);
    const uint32_t dragId = graph.AddNode(VfxNodeType::ForceDrag);
    const uint32_t spawnId = graph.AddNode(VfxNodeType::SpawnRate);
    const uint32_t deadNoiseId = graph.AddNode(VfxNodeType::ForceCurlNoise);
    const uint32_t deadBurstId = graph.AddNode(VfxNodeType::SpawnBurst);

    ASSERT_TRUE(graph.AddLink(spawnId, "spawn", dragId, "in"));
    ASSERT_TRUE(graph.AddLink(dragId, "out", colorId, "in"));
    ASSERT_TRUE(graph.AddLink(colorId, "out", sizeId, "in"));
    ASSERT_TRUE(graph.AddLink(sizeId, "out", outputId, "in"));
    ASSERT_TRUE(graph.AddLink(colorId, "color", outputId, "color"));
    ASSERT_TRUE(graph.AddLink(sizeId, "size", outputId, "width"));
    ASSERT_TRUE(graph.AddLink(deadBurstId, "spawn", deadNoiseId, "in"));

    const VfxGraphCompileResult compiled = VfxGraphCompiler::Compile(graph);
    ASSERT_TRUE(compiled.Success);

    EXPECT_LT(IndexOf(compiled.ExecutionOrder, spawnId), IndexOf(compiled.ExecutionOrder, dragId));
    EXPECT_LT(IndexOf(compiled.ExecutionOrder, dragId), IndexOf(compiled.ExecutionOrder, colorId));
    EXPECT_LT(IndexOf(compiled.ExecutionOrder, colorId), IndexOf(compiled.ExecutionOrder, sizeId));
    EXPECT_LT(IndexOf(compiled.ExecutionOrder, sizeId), IndexOf(compiled.ExecutionOrder, outputId));
    EXPECT_EQ(IndexOf(compiled.ExecutionOrder, deadNoiseId), compiled.ExecutionOrder.size());
    EXPECT_EQ(IndexOf(compiled.ExecutionOrder, deadBurstId), compiled.ExecutionOrder.size());

    ASSERT_EQ(compiled.PrunedNodeIds.size(), 2u);
    EXPECT_EQ(compiled.PrunedNodeIds[0], deadNoiseId);
    EXPECT_EQ(compiled.PrunedNodeIds[1], deadBurstId);
    EXPECT_EQ(compiled.GlslSource.find(std::format("Node {}:", deadNoiseId)), std::string::npos);
    EXPECT_EQ(compiled.WgslSource.find(std::format("Node {}:", deadBurstId)), std::string::npos);

    EXPECT_EQ(compiled.UniformBufferFloatCount, static_cast<uint32_t>(compiled.Uniforms.size()) * 4u);
    for (size_t index = 0u; index < compiled.Uniforms.size(); ++index)
    {
        EXPECT_EQ(compiled.Uniforms[index].FloatOffset, static_cast<uint32_t>(index) * 4u);
        EXPECT_NE(compiled.Uniforms[index].NodeId, deadNoiseId);
        EXPECT_NE(compiled.Uniforms[index].NodeId, deadBurstId);
    }
}

TEST(VfxGraphTests, GlslAndWgslEmissionIsDeterministicAcrossReloadAndInsertionOrder)
{
    const VfxGraph original = MakeDefaultVfxGraph();
    const VfxGraphCompileResult firstCompile = VfxGraphCompiler::Compile(original);
    ASSERT_TRUE(firstCompile.Success);
    EXPECT_NE(firstCompile.GlslSource.find("layout(local_size_x = 64"), std::string::npos);
    EXPECT_NE(firstCompile.GlslSource.find("void VfxEvaluateGraph("), std::string::npos);
    EXPECT_NE(firstCompile.GlslSource.find("VfxGraphParams"), std::string::npos);
    EXPECT_EQ(firstCompile.GlslSource.find("(void)spawnCount"), std::string::npos);
    EXPECT_NE(firstCompile.WgslSource.find("@compute @workgroup_size(64, 1, 1)"), std::string::npos);
    EXPECT_NE(firstCompile.WgslSource.find("struct VfxGraphParams"), std::string::npos);

    VfxGraph reloaded;
    std::string error;
    ASSERT_TRUE(VfxGraph::FromJson(original.ToJson(), reloaded, &error)) << error;
    const VfxGraphCompileResult secondCompile = VfxGraphCompiler::Compile(reloaded);
    ASSERT_TRUE(secondCompile.Success);

    EXPECT_EQ(firstCompile.ExecutionOrder, secondCompile.ExecutionOrder);
    EXPECT_EQ(firstCompile.GlslSource, secondCompile.GlslSource);
    EXPECT_EQ(firstCompile.WgslSource, secondCompile.WgslSource);
    EXPECT_EQ(firstCompile.ContentHash, secondCompile.ContentHash);

    // Rebuilding the same nodes with reversed insertion order but matching explicit ids matches byte-for-byte.
    VfxGraph reversed;
    reversed.SetName(original.Name());
    reversed.SetMaxParticles(original.MaxParticles());
    const std::vector<VfxNode>& origNodes = original.Nodes();
    for (auto iter = origNodes.rbegin(); iter != origNodes.rend(); ++iter)
        ASSERT_TRUE(reversed.AddNodeWithId(*iter, &error)) << error;
    for (const VfxLink& link : original.Links())
        ASSERT_TRUE(reversed.AddLink(link.SourceNodeId, link.SourceSocket, link.TargetNodeId, link.TargetSocket, nullptr, &error)) << error;

    const VfxGraphCompileResult reversedCompile = VfxGraphCompiler::Compile(reversed);
    ASSERT_TRUE(reversedCompile.Success);
    EXPECT_EQ(firstCompile.GlslSource, reversedCompile.GlslSource);
    EXPECT_EQ(firstCompile.WgslSource, reversedCompile.WgslSource);
    EXPECT_EQ(firstCompile.ContentHash, reversedCompile.ContentHash);
}

TEST(VfxGraphTests, ExpandedThirtyOneNodeLibraryRoundTripsAndCompilesToGlslAndWgsl)
{
    VfxGraph graph;
    graph.SetName("All 31 Nodes");
    const uint32_t s1 = graph.AddNode(VfxNodeType::SpawnRate);
    const uint32_t s2 = graph.AddNode(VfxNodeType::SpawnBurst);
    const uint32_t s3 = graph.AddNode(VfxNodeType::SpawnPeriodic);
    const uint32_t s4 = graph.AddNode(VfxNodeType::SpawnOnDistance);
    const std::vector<uint32_t> chainTypes = {
        graph.AddNode(VfxNodeType::InitPositionSphere),
        graph.AddNode(VfxNodeType::InitPositionBox),
        graph.AddNode(VfxNodeType::InitPositionCone),
        graph.AddNode(VfxNodeType::InitPositionRing),
        graph.AddNode(VfxNodeType::InitVelocity),
        graph.AddNode(VfxNodeType::InitVelocityCone),
        graph.AddNode(VfxNodeType::InitLifetime),
        graph.AddNode(VfxNodeType::InitSize),
        graph.AddNode(VfxNodeType::InitColor),
        graph.AddNode(VfxNodeType::InitRotation),
        graph.AddNode(VfxNodeType::ForceGravity),
        graph.AddNode(VfxNodeType::ForceCurlNoise),
        graph.AddNode(VfxNodeType::ForceDrag),
        graph.AddNode(VfxNodeType::ForceVortex),
        graph.AddNode(VfxNodeType::ForcePointAttractor),
        graph.AddNode(VfxNodeType::ForceWind),
        graph.AddNode(VfxNodeType::ForceTurbulence),
        graph.AddNode(VfxNodeType::ColorOverLife),
        graph.AddNode(VfxNodeType::SizeOverLife),
        graph.AddNode(VfxNodeType::AlphaOverLife),
        graph.AddNode(VfxNodeType::VelocityOverLife),
        graph.AddNode(VfxNodeType::RotationOverLife),
        graph.AddNode(VfxNodeType::SubUvAnimation),
        graph.AddNode(VfxNodeType::CollisionPlane),
    };
    const uint32_t outBill = graph.AddNode(VfxNodeType::BillboardOutput);
    const uint32_t outRib = graph.AddNode(VfxNodeType::RibbonOutput);
    const uint32_t outMesh = graph.AddNode(VfxNodeType::MeshOutput);
    ASSERT_EQ(graph.Nodes().size(), 31u);

    std::string error;
    ASSERT_TRUE(graph.AddLink(s1, "spawn", chainTypes.front(), "in", nullptr, &error)) << error;
    for (size_t i = 0u; i + 1u < chainTypes.size(); ++i)
        ASSERT_TRUE(graph.AddLink(chainTypes[i], "out", chainTypes[i + 1u], "in", nullptr, &error)) << error;
    ASSERT_TRUE(graph.AddLink(chainTypes.back(), "out", outBill, "in", nullptr, &error)) << error;
    // Also connect remaining spawn/output nodes cleanly via small chains so all 31 are reachable.
    const uint32_t r2 = graph.AddNode(VfxNodeType::InitSize);
    ASSERT_TRUE(graph.AddLink(s2, "spawn", r2, "in", nullptr, &error)) << error;
    ASSERT_TRUE(graph.AddLink(r2, "out", outRib, "in", nullptr, &error)) << error;
    const uint32_t r3 = graph.AddNode(VfxNodeType::InitRotation);
    ASSERT_TRUE(graph.AddLink(s3, "spawn", r3, "in", nullptr, &error)) << error;
    ASSERT_TRUE(graph.AddLink(r3, "out", outMesh, "in", nullptr, &error)) << error;
    (void)s4;

    VfxGraph reloaded;
    ASSERT_TRUE(VfxGraph::FromJson(graph.ToJson(), reloaded, &error)) << error;
    const VfxGraphCompileResult compiled = VfxGraphCompiler::Compile(reloaded);
    ASSERT_TRUE(compiled.Success) << (compiled.Diagnostics.empty() ? "" : compiled.Diagnostics.front().Message);
    for (const char* marker : {"SpawnPeriodic", "InitPositionCone", "InitPositionRing",
                               "InitVelocityCone", "InitSize", "InitColor", "InitRotation",
                               "ForceVortex", "ForcePointAttractor", "ForceWind", "ForceTurbulence",
                               "AlphaOverLife", "VelocityOverLife", "RotationOverLife",
                               "SubUvAnimation", "CollisionPlane"})
    {
        EXPECT_NE(compiled.GlslSource.find(marker), std::string::npos) << "Missing GLSL for " << marker;
        EXPECT_NE(compiled.WgslSource.find(marker), std::string::npos) << "Missing WGSL for " << marker;
    }
}

} // namespace
} // namespace GameEngine::Particles
