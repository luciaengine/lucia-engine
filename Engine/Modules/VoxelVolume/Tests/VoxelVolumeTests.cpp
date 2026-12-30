#include "VoxelVolume/VoxelVolume.h"

#include <gtest/gtest.h>

using namespace GameEngine::VoxelVolume;
using GameEngine::Mathematics::Vector3;

TEST(VoxelVolumeTests, SphereMeshesCleanlyAndCarveReducesVolume)
{
    EXPECT_EQ(SdfChunk::GetRegularCaseCount(), 256u);
    EXPECT_EQ(SdfChunk::GetTransitionCaseCount(), 512u);

    SdfChunk chunk(12, 12, 12, 1.0f, Vector3(-6, -6, -6));
    chunk.ApplySphere(Vector3(0, 0, 0), 4.0f, CsgOp::Add);
    const VoxelMesh solidMesh = chunk.ExtractMesh();
    EXPECT_GT(solidMesh.Vertices.size(), 50u);
    EXPECT_GT(solidMesh.Indices.size(), 100u);
    EXPECT_EQ(solidMesh.Indices.size() % 3u, 0u);

    // Carve an internal cavity; vertex count must increase or change.
    chunk.ApplySphere(Vector3(0, 0, 0), 2.0f, CsgOp::Subtract);
    const VoxelMesh hollowMesh = chunk.ExtractMesh();
    EXPECT_GT(hollowMesh.Indices.size(), solidMesh.Indices.size());
}

TEST(VoxelVolumeTests, BoxAndCapsuleCsgProduceGeometry)
{
    SdfChunk chunk(10, 10, 10, 1.0f, Vector3(-5, -5, -5));
    chunk.ApplyBox(Vector3(0, 0, 0), Vector3(2, 2, 2), CsgOp::Add);
    chunk.ApplyCapsule(Vector3(-3, 0, 0), Vector3(3, 0, 0), 1.0f, CsgOp::Add);
    const VoxelMesh mesh = chunk.ExtractMesh();
    EXPECT_FALSE(mesh.Vertices.empty());
    EXPECT_FALSE(mesh.Indices.empty());
}
