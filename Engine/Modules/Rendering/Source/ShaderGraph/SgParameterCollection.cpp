#include "Rendering/ShaderGraph/SgParameterCollection.h"

#include <algorithm>
#include <cmath>
#include <locale>
#include <sstream>
#include <unordered_set>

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
    std::unordered_set<std::string> names;
    for (const auto& property : document.Properties)
    {
        if (property.Name.empty() || !names.insert(property.Name).second ||
            (property.Type != "float" && property.Type != "vec4"))
        {
            errors.push_back({"Collection parameters need a unique name and a float or float4 type.", property.Name});
            continue;
        }
        auto text = property.DefaultValue;
        std::replace(text.begin(), text.end(), ',', ' ');
        std::istringstream input(text);
        input.imbue(std::locale::classic());
        std::ostringstream value;
        value.imbue(std::locale::classic());
        value.precision(std::numeric_limits<float>::max_digits10);
        value << std::showpoint;
        bool valid = true;
        for (int i = 0; i < (property.Type == "float" ? 1 : 4); ++i)
        {
            float component = 0;
            if (!text.empty() && (!(input >> component) || !std::isfinite(component)))
            {
                valid = false;
                break;
            }
            if (i)
                value << ", ";
            value << component;
        }
        std::string trailing;
        if (!valid || input >> trailing)
        {
            errors.push_back({"Invalid default for collection parameter '" + property.Name + "'.", property.Name});
            continue;
        }
        SgPortMeta port;
        port.Name = property.Name;
        port.DisplayName = property.Name;
        port.GlslType = property.Type;
        port.GraphType = GlslTypeToGraphType(property.Type);
        port.DefaultExpression = "vec4(" + value.str() + ")";
        signature.Outputs.push_back(std::move(port));
    }
    return definition;
}
}
