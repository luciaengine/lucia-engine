#include "Rendering/ShaderGraph/SgMaterialFunction.h"

#include "Rendering/ShaderGraph/SgGraphFileIO.h"

namespace GameEngine::ShaderGraph
{

bool GetFunctionPort(const SgGraphNode& node, SgPortMeta& port, bool& input)
{
    input = node.TypeId.starts_with("FunctionInput");
    if (!input && !node.TypeId.starts_with("FunctionOutput"))
        return false;
    const auto suffix = node.TypeId.substr(input ? 13 : 14);
    if (suffix == "Float")
        port.GlslType = "float";
    else if (suffix == "Vec2" || suffix == "Vec3" || suffix == "Vec4")
        port.GlslType = "vec" + suffix.substr(3);
    else
        return false;
    port.GraphType = GlslTypeToGraphType(port.GlslType);
    const auto name = node.PortDefaults.find("name");
    port.Name = name == node.PortDefaults.end() ? node.Id : name->second;
    port.DisplayName = port.Name;
    if (auto value = node.PortDefaults.find("value"); value != node.PortDefaults.end())
        port.DefaultExpression = value->second;
    return true;
}

void ReflectMaterialFunction(const std::filesystem::path& path, const std::filesystem::path& root,
                             SgNodeLibraryIndex& library)
{
    auto relative = path.lexically_relative(root);
    relative.replace_extension();
    relative.replace_extension();
    const auto typeId = "Function/" + relative.generic_string();
    auto graph = LoadGraphFile(path).Document;
    SgNodeDefinition definition;
    definition.TypeId = typeId;
    definition.DisplayName = relative.filename().string();
    definition.Category = "Material Functions";
    auto& signature = definition.Overloads.emplace_back();
    for (const auto& node : graph.Nodes)
    {
        SgPortMeta port;
        bool input;
        if (GetFunctionPort(node, port, input))
            (input ? signature.Inputs : signature.Outputs).push_back(std::move(port));
    }
    library.NodesByType.emplace(typeId, std::move(definition));
    library.Functions.InsertOrAssign(typeId, SgMaterialFunction{std::move(graph), path});
}

} // namespace GameEngine::ShaderGraph
