#pragma once

#include "Mathematics/Vector4.h"
#include "Rendering/Materials/MaterialParameterCollection.h"

#include <string_view>

namespace GameEngine::ECS { class World; }
namespace GameEngine::Engine::Renderer
{
// Collection is the asset's project-relative path without ".collection.glsl".
// Writes are scoped to a world and cleared with it. Unknown or differently
// typed parameters reject the write without changing a previous override.
bool SetMaterialCollectionScalar(ECS::World& world, std::string_view collection, std::string_view parameter, float value);
bool SetMaterialCollectionVector(ECS::World& world, std::string_view collection, std::string_view parameter,
                                 const Mathematics::Vector4& value);
const Rendering::MaterialCollectionUniforms* FindMaterialCollectionUniforms(const ECS::World& world);
}
