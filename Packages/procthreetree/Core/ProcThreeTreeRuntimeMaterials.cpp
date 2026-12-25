#include "ProcThreeTreeRuntimeMaterials.h"

#include <vector>

namespace GameEngine::ProcThreeTree
{

MaterialDocument MakeWoodRuntimeMaterialShape()
{
    MaterialDocument doc{};
    doc.schemaVersion = 3;
    doc.materialName = "ProcThreeTree Wood";
    doc.lightingModel = "StandardPBR";
    doc.surfaceShader = "Surfaces/procthreetree_bark.glsl";
    doc.vertexModifier = "VertexModifiers/procthreetree_wind.glsl";
    doc.alphaMode = MaterialAlphaMode::Opaque;
    doc.doubleSided = true;
    doc.textureFilter = MaterialTextureFilter::Trilinear;
    doc.properties["baseColor"] = std::vector<float>{1.0f, 1.0f, 1.0f, 1.0f};
    doc.properties["roughness"] = 1.0f;
    // Upstream tree.js always sets metalness=1 with metalnessMap=orm (bark/stone encode 0 in orm.b).
    doc.properties["metallic"] = 1.0f;
    doc.properties["barkDepth"] = 0.011f;
    doc.properties["mineralClarity"] = 0.0f;
    doc.properties["mineralPages"] = 0.0f;
    doc.properties["mineralFacets"] = 0.0f;
    doc.properties["useVertexColor"] = 0.0f;
    doc.properties["unlit"] = 0.0f;
    doc.properties["windStrength"] = std::vector<float>{0.0f, 0.0f, 0.0f, 0.0f};
    doc.properties["windParams"] = std::vector<float>{1.0f, 1.0f, 10.0f, 0.0f};
    doc.properties["useSceneWindVolumes"] = 1.0f;
    doc.properties["allowRootPin"] = 0.0f;
    return doc;
}

MaterialDocument MakeFoliageRuntimeMaterialShape()
{
    MaterialDocument doc{};
    doc.schemaVersion = 3;
    doc.materialName = "ProcThreeTree Foliage";
    doc.lightingModel = "StandardPBR";
    doc.surfaceShader = "Surfaces/procthreetree_foliage.glsl";
    doc.vertexModifier = "VertexModifiers/procthreetree_wind.glsl";
    doc.alphaMode = MaterialAlphaMode::Mask;
    doc.doubleSided = true;
    doc.textureFilter = MaterialTextureFilter::Trilinear;
    doc.properties["baseColor"] = std::vector<float>{1.0f, 1.0f, 1.0f, 1.0f};
    doc.properties["roughness"] = 1.0f;
    doc.properties["metallic"] = 0.0f;
    doc.properties["alphaCutoff"] = 0.43f;
    doc.properties["leafTransmission"] = 1.0f;
    doc.properties["undersideMix"] = 0.0f;
    doc.properties["underColour"] = std::vector<float>{1.0f, 1.0f, 1.0f};
    doc.properties["petalUvMode"] = 0.0f;
    doc.properties["bothFaces"] = 0.0f;
    doc.properties["useVertexColor"] = 0.0f;
    doc.properties["unlit"] = 0.0f;
    // Keep coverage-preserved foliage mips intact at distance instead of dissolving leaves by footprint.
    doc.properties["silhouetteBranchBlend"] = 0.0f;
    doc.properties["windStrength"] = std::vector<float>{0.0f, 0.0f, 0.0f, 0.0f};
    doc.properties["windParams"] = std::vector<float>{1.0f, 1.0f, 10.0f, 0.0f};
    doc.properties["useSceneWindVolumes"] = 1.0f;
    doc.properties["allowRootPin"] = 0.0f;
    return doc;
}

} // namespace GameEngine::ProcThreeTree
