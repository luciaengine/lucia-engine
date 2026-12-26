#include "FluidPhysicsSceneSchema.h"

#include "ECS/Component/ComponentRegistry.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "FluidPhysicsComponent.h"
#include "Scene/SceneSchemaRegistry.h"
#include "Scene/SceneValue.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::FluidPhysics
{
namespace
{

bool ParseFloat(std::string_view value, float& out, std::string* outError)
{
    Scene::SceneValue v;
    if (!Scene::ParseValue(value, v, outError))
        return false;
    if (v.Kind == Scene::SceneValueKind::Float)
    {
        return Scene::ClampFiniteFloat(static_cast<float>(v.FloatValue), out, -1.0e9f, 1.0e9f, outError);
    }
    if (v.Kind == Scene::SceneValueKind::Int)
    {
        out = static_cast<float>(v.IntValue);
        return true;
    }
    if (outError)
        *outError = "Expected number";
    return false;
}

bool ParseInt(std::string_view value, int& out, std::string* outError)
{
    Scene::SceneValue v;
    if (!Scene::ParseValue(value, v, outError))
        return false;
    if (v.Kind == Scene::SceneValueKind::Int)
    {
        out = static_cast<int>(v.IntValue);
        return true;
    }
    if (v.Kind == Scene::SceneValueKind::Float)
    {
        out = static_cast<int>(std::llround(v.FloatValue));
        return true;
    }
    if (outError)
        *outError = "Expected integer";
    return false;
}

bool ParseString(std::string_view value, std::string& out, std::string* outError)
{
    Scene::SceneValue v;
    if (!Scene::ParseValue(value, v, outError))
        return false;
    if (v.Kind == Scene::SceneValueKind::String || v.Kind == Scene::SceneValueKind::Identifier)
    {
        out = std::move(v.StringValue);
        return true;
    }
    if (outError)
        *outError = "Expected string or integer";
    return false;
}

std::string ToLowerCopy(std::string_view text)
{
    std::string out;
    out.reserve(text.size());
    for (unsigned char c : text)
        out.push_back(static_cast<char>(std::tolower(c)));
    return out;
}

class FluidPhysicsSceneSchema final : public Scene::ISceneComponentSchema
{
public:
    std::string_view GetComponentName() const override { return "FluidPhysics"; }

    ECS::ComponentTypeId GetOwnedComponentType() const override
    {
        return ECS::GetComponentTypeId<Components::FluidPhysics>();
    }

    bool IsPresent(const ECS::World& world, ECS::EntityHandle entity) const override
    {
        return world.HasComponent<Components::FluidPhysics>(entity);
    }

    void Serialize(const ECS::World& world,
                   ECS::EntityHandle entity,
                   const Scene::SceneWriteContext& /*ctx*/,
                   std::vector<std::string>& outLines) const override
    {
        const auto* comp = world.GetComponent<Components::FluidPhysics>(entity);
        if (!comp)
            return;

        outLines.push_back("FluidPhysics.mode = " + std::to_string(static_cast<int>(comp->Mode)));
        outLines.push_back("FluidPhysics.sphSmoothingRadius = " + Scene::FormatFloat(comp->SphSmoothingRadius));
        outLines.push_back("FluidPhysics.sphRestDensity = " + Scene::FormatFloat(comp->SphRestDensity));
        outLines.push_back("FluidPhysics.sphPressureStiffness = " + Scene::FormatFloat(comp->SphPressureStiffness));
        outLines.push_back("FluidPhysics.sphViscosity = " + Scene::FormatFloat(comp->SphViscosity));
        outLines.push_back("FluidPhysics.sphSurfaceTension = " + Scene::FormatFloat(comp->SphSurfaceTension));
        outLines.push_back("FluidPhysics.flipRatio = " + Scene::FormatFloat(comp->FlipRatio));
        outLines.push_back("FluidPhysics.flipOverRelaxation = " + Scene::FormatFloat(comp->FlipOverRelaxation));
        outLines.push_back("FluidPhysics.flipGravityY = " + Scene::FormatFloat(comp->FlipGravityY));
        outLines.push_back("FluidPhysics.soilAngleOfReposeDeg = " + Scene::FormatFloat(comp->SoilAngleOfReposeDeg));
        outLines.push_back("FluidPhysics.soilVoxelSize = " + Scene::FormatFloat(comp->SoilVoxelSize));
        outLines.push_back("FluidPhysics.soilSourceX = " + std::to_string(comp->SoilSourceX));
        outLines.push_back("FluidPhysics.soilSourceZ = " + std::to_string(comp->SoilSourceZ));
        outLines.push_back("FluidPhysics.rodGravityY = " + Scene::FormatFloat(comp->RodGravityY));
        outLines.push_back("FluidPhysics.rodLinearDamping = " + Scene::FormatFloat(comp->RodLinearDamping));
        outLines.push_back("FluidPhysics.rodAngularDamping = " + Scene::FormatFloat(comp->RodAngularDamping));
    }

    bool ApplyProperty(ECS::World& world,
                       ECS::EntityHandle entity,
                       const Scene::SceneReadContext& ctx,
                       std::string_view property,
                       std::string_view value,
                       std::string* outError) const override
    {
        Components::FluidPhysics comp{};
        Scene::CopyStoredComponent(comp, world.GetComponent<Components::FluidPhysics>(entity));

        const std::string key = ToLowerCopy(property);
        bool ok = true;

        if (key == "mode")
        {
            int raw = 0;
            std::string modeName;
            if (ParseInt(value, raw, nullptr))
            {
                comp.Mode = static_cast<Components::FluidPhysicsMode>(std::clamp(raw, 0, 3));
            }
            else if (ParseString(value, modeName, outError))
            {
                const std::string lower = ToLowerCopy(modeName);
                if (lower == "flip")
                    comp.Mode = Components::FluidPhysicsMode::Flip;
                else if (lower == "soil")
                    comp.Mode = Components::FluidPhysicsMode::Soil;
                else if (lower == "rod")
                    comp.Mode = Components::FluidPhysicsMode::Rod;
                else
                    comp.Mode = Components::FluidPhysicsMode::Sph;
            }
            else
            {
                ok = false;
            }
        }
        else if (key == "sphsmoothingradius")
        {
            ok = ParseFloat(value, comp.SphSmoothingRadius, outError);
            if (ok)
                comp.SphSmoothingRadius = std::clamp(comp.SphSmoothingRadius, 0.08f, 0.5f);
        }
        else if (key == "sphrestdensity")
        {
            ok = ParseFloat(value, comp.SphRestDensity, outError);
            if (ok)
                comp.SphRestDensity = std::clamp(comp.SphRestDensity, 200.0f, 2000.0f);
        }
        else if (key == "sphpressurestiffness")
        {
            ok = ParseFloat(value, comp.SphPressureStiffness, outError);
            if (ok)
                comp.SphPressureStiffness = std::clamp(comp.SphPressureStiffness, 0.2f, 20.0f);
        }
        else if (key == "sphviscosity")
        {
            ok = ParseFloat(value, comp.SphViscosity, outError);
            if (ok)
                comp.SphViscosity = std::clamp(comp.SphViscosity, 0.0f, 2.0f);
        }
        else if (key == "sphsurfacetension")
        {
            ok = ParseFloat(value, comp.SphSurfaceTension, outError);
            if (ok)
                comp.SphSurfaceTension = std::clamp(comp.SphSurfaceTension, 0.0f, 1.0f);
        }
        else if (key == "flipratio")
        {
            ok = ParseFloat(value, comp.FlipRatio, outError);
            if (ok)
                comp.FlipRatio = std::clamp(comp.FlipRatio, 0.0f, 1.0f);
        }
        else if (key == "flipoverrelaxation")
        {
            ok = ParseFloat(value, comp.FlipOverRelaxation, outError);
            if (ok)
                comp.FlipOverRelaxation = std::clamp(comp.FlipOverRelaxation, 1.0f, 1.9f);
        }
        else if (key == "flipgravityy")
        {
            ok = ParseFloat(value, comp.FlipGravityY, outError);
            if (ok)
                comp.FlipGravityY = std::clamp(comp.FlipGravityY, -25.0f, 0.0f);
        }
        else if (key == "soilangleofreposedeg")
        {
            ok = ParseFloat(value, comp.SoilAngleOfReposeDeg, outError);
            if (ok)
                comp.SoilAngleOfReposeDeg = std::clamp(comp.SoilAngleOfReposeDeg, 10.0f, 70.0f);
        }
        else if (key == "soilvoxelsize")
        {
            ok = ParseFloat(value, comp.SoilVoxelSize, outError);
            if (ok)
                comp.SoilVoxelSize = std::clamp(comp.SoilVoxelSize, 0.05f, 1.0f);
        }
        else if (key == "soilsourcex")
        {
            int raw = comp.SoilSourceX;
            ok = ParseInt(value, raw, outError);
            if (ok)
                comp.SoilSourceX = std::clamp(raw, 0, 20);
        }
        else if (key == "soilsourcez")
        {
            int raw = comp.SoilSourceZ;
            ok = ParseInt(value, raw, outError);
            if (ok)
                comp.SoilSourceZ = std::clamp(raw, 0, 20);
        }
        else if (key == "rodgravityy")
        {
            ok = ParseFloat(value, comp.RodGravityY, outError);
            if (ok)
                comp.RodGravityY = std::clamp(comp.RodGravityY, -25.0f, 0.0f);
        }
        else if (key == "rodlineardamping")
        {
            ok = ParseFloat(value, comp.RodLinearDamping, outError);
            if (ok)
                comp.RodLinearDamping = std::clamp(comp.RodLinearDamping, 0.0f, 0.25f);
        }
        else if (key == "rodangulardamping")
        {
            ok = ParseFloat(value, comp.RodAngularDamping, outError);
            if (ok)
                comp.RodAngularDamping = std::clamp(comp.RodAngularDamping, 0.0f, 0.25f);
        }
        else
        {
            return Scene::ReportUnknownField(ctx, GetComponentName(), property, outError);
        }

        if (!ok)
            return false;
        world.AddComponentImmediate(entity, comp);
        return true;
    }

    bool AddDefault(ECS::World& world, ECS::EntityHandle entity, std::string* /*outError*/) const override
    {
        world.AddComponentImmediate(entity, Components::FluidPhysics{});
        return true;
    }

    bool Remove(ECS::World& world, ECS::EntityHandle entity) const override
    {
        world.RemoveComponentImmediate<Components::FluidPhysics>(entity);
        return true;
    }
};

} // namespace

void RegisterFluidPhysicsSceneSchemas()
{
    ECS::ComponentRegistry::RegisterComponent<Components::FluidPhysics>("FluidPhysics");
    if (Scene::SceneSchemaRegistry::HasRegistered("FluidPhysics"))
        return;
    Scene::SceneSchemaRegistry::Register(std::make_unique<FluidPhysicsSceneSchema>());
}

} // namespace GameEngine::FluidPhysics
