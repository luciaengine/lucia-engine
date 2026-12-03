#include "Graph/ShaderGraphTemplate.h"

#include "Graph/GraphAsset.h"
#include "Graph/GraphModel.h"

#include "Rendering/Materials/MaterialDocument.h"

namespace GameEngine
{
namespace Graph
{
namespace {

// Master node identity and placement in a brand-new graph. The panel frames all
// nodes on open, so the position only decides where the node sits relative to
// the space an author fills in to its left.
constexpr const char* kSurfaceOutputNodeId = "surface_output";
constexpr float kSurfaceOutputPositionX = 320.f;
constexpr float kSurfaceOutputPositionY = 160.f;

Model MakeTemplateModel()
{
    Model model;
    model.KindId.assign(kKindIdMaterial);

    Node surfaceOutput;
    surfaceOutput.Id = kSurfaceOutputNodeId;
    surfaceOutput.TypeId = "SurfaceOutput";
    surfaceOutput.PositionX = kSurfaceOutputPositionX;
    surfaceOutput.PositionY = kSurfaceOutputPositionY;
    model.Nodes.push_back(std::move(surfaceOutput));

    return model;
}

} // namespace

std::string MakeShaderGraphTemplateSource(const std::string& stem)
{
    return SerializeMaterialGraphGlsl(MakeTemplateModel(), stem);
}

std::string MakeParameterCollectionTemplateSource(const std::string& stem)
{
    Model model;
    model.KindId.assign(kKindIdMaterial);
    Variable scalar;
    scalar.Name = "Scalar";
    model.Variables.push_back(std::move(scalar));
    return SerializeMaterialGraphGlsl(model, stem);
}

std::string MakeMaterialFunctionTemplateSource(const std::string& stem)
{
    Model model;
    model.KindId.assign(kKindIdMaterial);
    auto& input = model.Nodes.emplace_back();
    input.Id = "input";
    input.TypeId = "FunctionInputFloat";
    input.Parameters["name"] = "Input";
    auto& output = model.Nodes.emplace_back();
    output.Id = "output";
    output.TypeId = "FunctionOutputFloat";
    output.PositionX = 320.f;
    output.Parameters["name"] = "Result";
    Edge edge;
    edge.Id = "link_0";
    edge.SourceNodeId = "input";
    edge.SourcePortId = "value";
    edge.TargetNodeId = "output";
    edge.TargetPortId = "value";
    model.Links.push_back(std::move(edge));
    return SerializeMaterialGraphGlsl(model, stem);
}

MaterialDocument MakeShaderGraphTemplateMaterial(const std::string& stem)
{
    MaterialDocument doc = MaterialDocument::CreateDefaultPBR(stem);
    doc.surfaceShader = stem + ".glsl"; // sibling file: material-dir-first resolution
    return doc;
}

} // namespace Graph
} // namespace GameEngine
