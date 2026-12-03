#include "Rendering/ShaderGraph/SgParameterCollection.h"

#include "Types/FlatSet.h"
#include "Types/ParseNumber.h"
#include "Types/StringUtils.h"

#include <algorithm>
#include <format>

namespace GameEngine::ShaderGraph
{
SgNodeDefinition ReflectParameterCollection(const SgGraphDocument& document, const std::string& typeId,
                                            const std::filesystem::path& path, std::vector<SgDiagnostic>& errors)
{
    SgNodeDefinition definition;
    definition.TypeId = typeId;
    definition.Category = "Parameter Collections";
    definition.DisplayName = path.stem().stem().string();
    auto& signature = definition.Overloads.emplace_back();
    FlatSet<std::string> names;
    for (const auto& property : document.Properties)
    {
        if (property.Name.empty() || !names.Insert(property.Name) ||
            (property.Type != "float" && property.Type != "vec4"))
        {
            errors.push_back({"Collection parameters need a unique name and a float or float4 type.", property.Name});
            continue;
        }
        auto text = property.DefaultValue;
        std::replace(text.begin(), text.end(), ',', ' ');
        auto remaining = TrimWhitespaceView(text);
        const size_t count = property.Type == "float" ? 1 : 4;
        std::vector<std::string> components;
        for (size_t i = 0; i < count; ++i)
        {
            float component = 0.0f;
            if (!text.empty())
            {
                const auto end = remaining.find_first_of(" \t\n\r");
                if (!ParseStrictDecimalFloat(remaining.substr(0, end), component))
                    break;
                remaining = end == std::string_view::npos ? std::string_view{} : TrimWhitespaceView(remaining.substr(end));
            }
            components.push_back(std::format("{:#.9g}", component));
        }
        if (components.size() != count || !remaining.empty())
        {
            errors.push_back({"Invalid default for collection parameter '" + property.Name + "'.", property.Name});
            continue;
        }
        SgPortMeta port;
        port.Name = property.Name;
        port.DisplayName = property.Name;
        port.GlslType = property.Type;
        port.GraphType = GlslTypeToGraphType(property.Type);
        port.DefaultExpression = "vec4(" + Join(components, ", ") + ")";
        signature.Outputs.push_back(std::move(port));
    }
    return definition;
}
}
