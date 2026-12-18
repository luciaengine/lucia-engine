#include "Rendering/ShaderGraph/SgPseudoNodes.h"
#include "Rendering/ShaderGraph/SgComputeCollectives.h"

#include "SgSurfaceFields.h"

namespace GameEngine::ShaderGraph
{
namespace
{

SgPortMeta MakePort(const char* name, const char* glsl, std::string graph, const char* display = nullptr)
{
    SgPortMeta port;
    port.Name = name;
    port.GlslType = glsl;
    port.GraphType = std::move(graph);
    port.DisplayName = display ? display : name;
    return port;
}

SgNodeDefinition MakeSourceNode(const char* typeId, const char* display, const char* category,
                                std::vector<SgPortMeta> outputs)
{
    SgNodeDefinition def;
    def.TypeId = typeId;
    def.DisplayName = display;
    def.Category = category;
    SgNodeOverload overload;
    overload.FunctionName = typeId;
    overload.Outputs = std::move(outputs);
    overload.Stage = SgShaderStage::Any;
    def.Overloads.push_back(std::move(overload));
    return def;
}

SgNodeDefinition MakeSinkNode(const char* typeId, const char* display, const char* category,
                              std::vector<SgPortMeta> inputs, SgShaderStage stage)
{
    SgNodeDefinition def;
    def.TypeId = typeId;
    def.DisplayName = display;
    def.Category = category;
    SgNodeOverload overload;
    overload.FunctionName = typeId;
    overload.Inputs = std::move(inputs);
    overload.Stage = stage;
    def.Overloads.push_back(std::move(overload));
    return def;
}

} // namespace

std::string ResolveNodeTypeAlias(const std::string& typeId)
{
    if (typeId == "SampleTexture")
        return "SampleTexture2D";
    if (typeId == "TriplanarTexture")
        return "TriplanarSample";
    return typeId;
}

bool IsPseudoNodeType(const std::string& typeId)
{
    const std::string t = ResolveNodeTypeAlias(typeId);
    return t == "EngineInput" || t == "SurfaceOutput" || t == "VertexOutput" || t == "PropertyRef" ||
           t == "TextureRef" || t == "Group" || t == "Comment" || t == "MakeSurface" ||
           t == "MathExpression" || t == "BlendSurfaces" || t == "LayerSurfaces" || t == "VirtualMaterialSample";
}

void RegisterPseudoNodes(SgNodeLibraryIndex& index)
{
    {
        auto def = MakeSourceNode("MathExpression", "Math Expression", "Math",
                                  {MakePort("value", "float", "float", "Value"),
                                   MakePort("du", "float", "float", "dU"),
                                   MakePort("dv", "float", "float", "dV")});
        def.Tooltip = "Evaluate a formula in u and v. Programs support let, if, repeat, and return.";
        def.Overloads.front().Inputs.push_back(MakePort("uv", "vec2", "float2", "UV"));
        index.NodesByType.emplace(def.TypeId, std::move(def));
    }
    {
        const auto color = MakePort("color", "vec4", "float4", "Color");
        const auto uv = MakePort("uv", "vec2", "float2", "UV");
        auto output = MakeSinkNode("ComputeImageOutput", "Compute Image Output", "Compute", {color}, SgShaderStage::Any);
        index.NodesByType.emplace(output.TypeId, std::move(output));

        auto coordinates = MakeSourceNode("ComputeUV", "Compute UV", "Compute", {uv});
        index.NodesByType.emplace(coordinates.TypeId, std::move(coordinates));

        auto sample = MakeSourceNode("ComputeSample", "Sample Compute Input", "Compute", {color});
        sample.Overloads.front().Inputs = {uv};
        index.NodesByType.emplace(sample.TypeId, std::move(sample));

        auto channels = MakeSourceNode("ComputeColor", "Compose Compute Color", "Compute", {color});
        channels.Overloads.front().Inputs = {
            MakePort("r", "float", "float", "Red"), MakePort("g", "float", "float", "Green"),
            MakePort("b", "float", "float", "Blue"), MakePort("a", "float", "float", "Alpha")};
        index.NodesByType.emplace(channels.TypeId, std::move(channels));

        auto mix = MakeSourceNode("ComputeMix", "Mix Compute Colors", "Compute", {color});
        mix.Overloads.front().Inputs = {
            MakePort("a", "vec4", "float4", "A"), MakePort("b", "vec4", "float4", "B"),
            MakePort("factor", "float", "float", "Factor")};
        index.NodesByType.emplace(mix.TypeId, std::move(mix));

        const auto value = MakePort("value", "float", "float", "Value");
        auto bufferOutput = MakeSinkNode("ComputeBufferOutput", "Compute Buffer Output", "Compute", {value}, SgShaderStage::Any);
        index.NodesByType.emplace(bufferOutput.TypeId, std::move(bufferOutput));

        auto bufferRead = MakeSourceNode("ComputeBufferRead", "Read Compute Buffer", "Compute", {value});
        index.NodesByType.emplace(bufferRead.TypeId, std::move(bufferRead));

        auto pair = MakeSourceNode("ComputePair", "Compose Compute Coordinates", "Compute", {uv});
        pair.Overloads.front().Inputs = {
            MakePort("u", "float", "float", "U"), MakePort("v", "float", "float", "V")};
        index.NodesByType.emplace(pair.TypeId, std::move(pair));

        auto mask = MakeSourceNode("ComputeMask", "Compute Threshold Mask", "Compute", {value});
        mask.Overloads.front().Inputs = {value, MakePort("threshold", "float", "float", "Threshold")};
        index.NodesByType.emplace(mask.TypeId, std::move(mask));
        for (const auto& collective : kSgComputeCollectives)
        {
            auto def = MakeSourceNode(collective.NodeType.data(), collective.DisplayName.data(), "Compute", {value});
            if (collective.Operation == SgComputeCollective::Compact)
                def.Overloads.front().Inputs.push_back(MakePort("threshold", "float", "float", "Threshold"));
            index.NodesByType.emplace(def.TypeId, std::move(def));
        }
    }
    for (const std::string type : {"Float", "Vec2", "Vec3", "Vec4"})
    {
        const std::string glsl = type == "Float" ? "float" : "vec" + type.substr(3);
        const auto value = MakePort("value", glsl.c_str(), GlslTypeToGraphType(glsl).c_str(), "Value");
        auto input = MakeSourceNode(("FunctionInput" + type).c_str(), ("Function Input " + type).c_str(),
                                    "Material Functions", {value});
        auto output = MakeSinkNode(("FunctionOutput" + type).c_str(), ("Function Output " + type).c_str(),
                                   "Material Functions", {value}, SgShaderStage::Any);
        index.NodesByType.emplace(input.TypeId, std::move(input));
        index.NodesByType.emplace(output.TypeId, std::move(output));
    }
    {
        std::vector<SgPortMeta> outs;
        outs.push_back(MakePort("UV0", "vec2", "float2", "UV0"));
        outs.push_back(MakePort("UV1", "vec2", "float2", "UV1"));
        outs.push_back(MakePort("WorldPosition", "vec3", "float3", "World Position"));
        outs.push_back(MakePort("WorldNormal", "vec3", "float3", "World Normal"));
        outs.push_back(MakePort("WorldTangent", "vec3", "float3", "World Tangent"));
        outs.push_back(MakePort("ViewDirection", "vec3", "float3", "View Direction"));
        outs.push_back(MakePort("ViewVector", "vec3", "float3", "View Vector"));
        outs.push_back(MakePort("VertexColor", "vec4", "float4", "Vertex Color"));
        outs.push_back(MakePort("ScreenUV", "vec2", "float2", "Screen UV"));
        outs.push_back(MakePort("LinearDepth", "float", "float", "Linear Depth"));
        outs.push_back(MakePort("Time", "float", "float", "Time"));
        outs.push_back(MakePort("CameraPosition", "vec3", "float3", "Camera Position"));
        outs.push_back(MakePort("Position", "vec3", "float3", "Position"));
        outs.push_back(MakePort("Normal", "vec3", "float3", "Normal"));
        outs.push_back(MakePort("Tangent", "vec4", "float4", "Tangent"));
        auto def = MakeSourceNode("EngineInput", "Engine Input", "Input", std::move(outs));
        index.NodesByType.emplace(def.TypeId, std::move(def));
    }
    {
        std::vector<SgPortMeta> ins;
        for (const auto& field : kSurfaceFields)
            ins.push_back(MakePort(field.Port, field.GlslType, GlslTypeToGraphType(field.GlslType), field.Label));
        auto make = MakeSinkNode("MakeSurface", "Make Surface", "Surface", ins, SgShaderStage::Fragment);
        const auto surface = MakePort("Surface", "SurfaceOutput", "surface");
        make.Overloads.front().Outputs.push_back(surface);
        index.NodesByType.emplace(make.TypeId, std::move(make));
        ins.insert(ins.begin(), surface);
        auto def = MakeSinkNode("SurfaceOutput", "Surface Output", "Output", std::move(ins), SgShaderStage::Fragment);
        index.NodesByType.emplace(def.TypeId, std::move(def));
        for (bool layer : {false, true})
        {
            auto blend = MakeSinkNode(layer ? "LayerSurfaces" : "BlendSurfaces",
                                      layer ? "Height Layer Surfaces" : "Blend Surfaces", "Surface",
                                      {MakePort(layer ? "Bottom" : "A", "SurfaceOutput", "surface"),
                                       MakePort(layer ? "Top" : "B", "SurfaceOutput", "surface"),
                                       MakePort(layer ? "Coverage" : "Weight", "float", "float")}, SgShaderStage::Fragment);
            auto& op = blend.Overloads.front();
            op.Inputs.back().DefaultExpression = "0.5";
            if (layer)
            {
                op.Inputs.push_back(MakePort("Height", "float", "float"));
                op.Inputs.back().DefaultExpression = "0.5";
                op.Inputs.push_back(MakePort("Contrast", "float", "float"));
                op.Inputs.back().DefaultExpression = "8.0";
            }
            op.Outputs.push_back(surface);
            index.NodesByType.emplace(blend.TypeId, std::move(blend));
        }
    }
    {
        std::vector<SgPortMeta> ins;
        ins.push_back(MakePort("PositionOffset", "vec3", "float3", "Position Offset"));
        auto def = MakeSinkNode("VertexOutput", "Vertex Output", "Output", std::move(ins),
                                SgShaderStage::Vertex);
        index.NodesByType.emplace(def.TypeId, std::move(def));
    }
    {
        SgNodeDefinition def;
        def.TypeId = "VirtualMaterialSample";
        def.DisplayName = "Virtual Material Sample";
        def.Category = "Texture";
        SgNodeOverload overload;
        overload.FunctionName = "VirtualMaterialSample";
        overload.Stage = SgShaderStage::Fragment;
        SgPortMeta uvPort = MakePort("UV", "vec2", "float2", "UV");
        uvPort.DefaultExpression = "sIn.uv0";
        overload.Inputs.push_back(std::move(uvPort));
        overload.Outputs.push_back(MakePort("Color", "vec4", "float4", "Color"));
        overload.Outputs.push_back(MakePort("Normal", "vec3", "float3", "Normal"));
        overload.Outputs.push_back(MakePort("Roughness", "float", "float", "Roughness"));
        overload.Outputs.push_back(MakePort("Metallic", "float", "float", "Metallic"));
        overload.Outputs.push_back(MakePort("AO", "float", "float", "AO"));
        overload.Outputs.push_back(MakePort("Resolved", "float", "float", "Resolved"));
        def.Overloads.push_back(std::move(overload));
        index.NodesByType.emplace(def.TypeId, std::move(def));
    }
}

const SgNodeDefinition* FindPseudoNode(const SgNodeLibraryIndex& index, const std::string& typeId)
{
    const auto it = index.NodesByType.find(ResolveNodeTypeAlias(typeId));
    return it != index.NodesByType.end() ? &it->second : nullptr;
}

} // namespace GameEngine::ShaderGraph
