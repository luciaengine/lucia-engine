#include "Engine/Rendering/MaterialCollectionValues.h"

#include "../../Core/WorldResources.h"
#include "Rendering/ShaderGraph/SgGraphFileIO.h"

#include <algorithm>
#include <cmath>

namespace GameEngine::Engine::Renderer
{
namespace
{
bool SetValue(ECS::World& world, std::string_view collection, std::string_view parameter,
              bool vector, const std::array<float, 4>& value)
{
    if (!std::all_of(value.begin(), value.end(), [](float v) { return std::isfinite(v); }))
        return false;
    const auto typeId = "Collection/" + std::string(collection);
    const auto library = ShaderGraph::GetSharedNodeLibraryIndex(ShaderGraph::FindProjectNodesRoot({}));
    const auto asset = library->Collections.find(typeId);
    if (asset == library->Collections.end() || !asset->second.Errors.empty())
        return false;
    const auto& ports = library->NodesByType.at(typeId).Overloads.front().Outputs;
    const auto found = std::find_if(ports.begin(), ports.end(), [&](const auto& port) {
        return port.Name == parameter && port.GlslType == (vector ? "vec4" : "float");
    });
    if (found == ports.end())
        return false;
    auto& overrides = ECS::WorldResources::GetOrCreate<Rendering::MaterialCollectionOverrides>(
        world, [] { return std::make_shared<Rendering::MaterialCollectionOverrides>(); });
    return overrides.Set(Rendering::MaterialCollectionParameterId(typeId, parameter, vector), value);
}
}

bool SetMaterialCollectionScalar(ECS::World& world, std::string_view collection, std::string_view parameter, float value)
{
    return SetValue(world, collection, parameter, false, {value, 0, 0, 0});
}

bool SetMaterialCollectionVector(ECS::World& world, std::string_view collection, std::string_view parameter,
                                 const Mathematics::Vector4& value)
{
    return SetValue(world, collection, parameter, true, {value.x, value.y, value.z, value.w});
}

const Rendering::MaterialCollectionUniforms* FindMaterialCollectionUniforms(const ECS::World& world)
{
    const auto* overrides = ECS::WorldResources::Find<Rendering::MaterialCollectionOverrides>(world);
    return overrides ? &overrides->GetUniforms() : nullptr;
}
}
