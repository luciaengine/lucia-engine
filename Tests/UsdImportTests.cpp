#include "AssetCore/GUID.h"
#include "Assets/ModelAsset.h"
#include "Assets/UsdImporter.h"

#include <gtest/gtest.h>
#include <string>
#include <vector>

using namespace GameEngine;

namespace
{

TEST(UsdImportTests, ParsesUsdaAsciiSceneWithXformQuadAndZUpConversion)
{
    const char* usda = R"(#usda 1.0
(
    upAxis = "Z"
)
def Xform "PropRoot"
{
    double3 xformOp:translate = (1.0, 2.0, 3.0)
    def Mesh "QuadPanel"
    {
        int[] faceVertexCounts = [4]
        int[] faceVertexIndices = [0, 1, 2, 3]
        point3f[] points = [(0, 0, 0), (1, 0, 0), (1, 1, 0), (0, 1, 0)]
        texCoord2f[] primvars:st = [(0, 0), (1, 0), (1, 1), (0, 1)]
    }
}
)";

    const std::vector<uint8> bytes(usda, usda + std::strlen(usda));
    std::vector<Mesh> meshes;
    std::string err;
    ASSERT_TRUE(LoadUsdFromMemory(bytes, "scene.usda", meshes, &err)) << err;
    ASSERT_EQ(meshes.size(), 1u);
    EXPECT_EQ(meshes[0].Name, "QuadPanel");
    EXPECT_EQ(meshes[0].Vertices.size(), 4u);
    EXPECT_EQ(meshes[0].Indices.size(), 6u);

    // Point (0,0,0) + translate (1,2,3) converted from Z-up to Y-up -> (1, 3, -2)
    EXPECT_NEAR(meshes[0].Vertices[0].Position[0],  1.0f, 1.0e-4f);
    EXPECT_NEAR(meshes[0].Vertices[0].Position[1],  3.0f, 1.0e-4f);
    EXPECT_NEAR(meshes[0].Vertices[0].Position[2], -2.0f, 1.0e-4f);
    EXPECT_NEAR(meshes[0].Vertices[2].TexCoords[0], 1.0f, 1.0e-4f);
    EXPECT_NEAR(meshes[0].Vertices[2].TexCoords[1], 1.0f, 1.0e-4f);

    // Load through ModelAsset as well
    ModelAsset usdModel(GUID::Generate(), "prop.usda");
    ASSERT_TRUE(usdModel.LoadFromData(bytes)) << usdModel.GetLoadFailure();
    EXPECT_EQ(usdModel.GetFormat(), ModelFormat::USD);
    ASSERT_EQ(usdModel.GetMeshes().size(), 1u);
}

TEST(UsdImportTests, BinaryUsdcReportsClearDiagnosticWhenSdkDisabled)
{
    const char usdcMagic[] = "PXR-USDC_FAKE_BINARY_PAYLOAD";
    const std::vector<uint8> bytes(usdcMagic, usdcMagic + sizeof(usdcMagic));
    std::vector<Mesh> meshes;
    std::string err;

#ifndef GE_WITH_USD
    EXPECT_FALSE(LoadUsdFromMemory(bytes, "crate.usdc", meshes, &err));
    EXPECT_NE(err.find("GE_WITH_USD"), std::string::npos);

    ModelAsset asset(GUID::Generate(), "crate.usdc");
    EXPECT_FALSE(asset.LoadFromData(bytes));
    EXPECT_EQ(asset.GetFormat(), ModelFormat::USD);
    EXPECT_NE(asset.GetLoadFailure().find("GE_WITH_USD"), std::string::npos);
#else
    (void)bytes;
    (void)meshes;
    (void)err;
#endif
}

} // namespace
