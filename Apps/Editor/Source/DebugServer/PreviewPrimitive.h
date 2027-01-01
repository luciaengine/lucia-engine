#pragma once

#include "Engine/Rendering/PrimitiveGenerator.h"

#include <nlohmann/json.hpp>

namespace GameEngine::Editor::Preview
{
// The managed CreatePrimitive ABI can supply a live mesh handle without a model GUID.
// Resolve only registered built-ins. An arbitrary model or material is not a primitive.
class Primitive
{
    using Generator = Engine::Renderer::PrimitiveGenerator;
    using Services = Engine::Renderer::RenderServices;
    using Json = nlohmann::json;

    static bool Supported(const GUID& guid)
    {
        return guid == Generator::CubeGuid() || guid == Generator::SphereGuid() ||
               guid == Generator::CapsuleGuid() || guid == Generator::PlaneGuid();
    }

    static Json Describe(const GUID& guid, const Components::LocalBounds& bounds)
    {
        const auto& box = bounds.Box;
        return {{"mesh", Generator::NameFromGuid(guid)},
                {"center", {box.center.x, box.center.y, box.center.z}},
                {"extent", {box.halfExtents.x, box.halfExtents.y, box.halfExtents.z}}};
    }

public:
    static bool Save(Services* services, const Components::MeshRenderer& mesh,
                     const Components::LocalBounds* bounds, Json& recipe)
    {
        const auto material = Generator::DefaultMaterialGuid();
        if (!bounds || !bounds->DynamicObject || !bounds->CastShadows || mesh.meshId || mesh.MeshNameId ||
            mesh.materialAssetGuid.ToGuid() != material || mesh.materialVariant ||
            mesh.RenderLayers != Rendering::RenderLayerMask::Default() ||
            mesh.shadowCasting != Components::ShadowCasting::On || !mesh.receiveShadows || !mesh.motionVectors)
            return false;
        auto guid = mesh.modelAssetGuid.ToGuid();
        if (guid.IsNull() && mesh.meshGpuHandleId && services)
        {
            for (const auto& candidate : {Generator::CubeGuid(), Generator::SphereGuid(),
                                          Generator::CapsuleGuid(), Generator::PlaneGuid()})
                if (Generator::MakePrimitiveMeshRenderer(services, candidate, material).meshGpuHandleId ==
                    mesh.meshGpuHandleId)
                {
                    guid = candidate;
                    break;
                }
        }
        if (!Supported(guid))
            return false;
        const auto local = Generator::MakePrimitiveMeshRenderer(services, guid, material);
        if ((services && !local.meshGpuHandleId) ||
            (mesh.meshGpuHandleId && mesh.meshGpuHandleId != local.meshGpuHandleId))
            return false;
        recipe = Describe(guid, *bounds);
        return true;
    }

    static bool Resolve(Services* services, const Json& recipe, Components::MeshRenderer& mesh,
                        Components::LocalBounds& bounds)
    {
        const auto guid = Generator::GuidFromName(recipe.at("mesh").get_ref<const std::string&>());
        if (!Supported(guid))
            return false;
        mesh = Generator::MakePrimitiveMeshRenderer(services, guid, Generator::DefaultMaterialGuid());
        if (services && !mesh.meshGpuHandleId)
            return false;
        bounds = Generator::MakePrimitiveLocalBounds(services, guid);
        return recipe == Describe(guid, bounds);
    }
};
} // namespace GameEngine::Editor::Preview
