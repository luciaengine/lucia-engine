#include "ProcgenCitySceneSchema.h"

#include "ECS/Component/ComponentRegistry.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ProcgenCityComponent.h"
#include "Scene/SceneSchemaRegistry.h"
#include "Scene/SceneValue.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <memory>
#include <string>
#include <string_view>

namespace GameEngine::ProcgenCities
{
namespace
{

bool ParseBool(std::string_view value, bool& out, std::string* outError)
{
    Scene::SceneValue v;
    if (!Scene::ParseValue(value, v, outError))
        return false;
    if (v.Kind != Scene::SceneValueKind::Bool)
    {
        if (outError) *outError = "Expected true or false";
        return false;
    }
    out = v.BoolValue;
    return true;
}

bool ParseInt(std::string_view value, int64_t& out, std::string* outError)
{
    Scene::SceneValue v;
    if (!Scene::ParseValue(value, v, outError))
        return false;
    if (v.Kind == Scene::SceneValueKind::Int)
    {
        out = v.IntValue;
        return true;
    }
    if (v.Kind == Scene::SceneValueKind::Float)
    {
        out = static_cast<int64_t>(std::llround(v.FloatValue));
        return true;
    }
    if (outError) *outError = "Expected integer";
    return false;
}

bool ParseFloat(std::string_view value, float& out, std::string* outError)
{
    Scene::SceneValue v;
    if (!Scene::ParseValue(value, v, outError))
        return false;
    if (v.Kind == Scene::SceneValueKind::Float)
    {
        out = static_cast<float>(v.FloatValue);
        return true;
    }
    if (v.Kind == Scene::SceneValueKind::Int)
    {
        out = static_cast<float>(v.IntValue);
        return true;
    }
    if (outError) *outError = "Expected number";
    return false;
}

class ProcgenCitySceneSchema final : public Scene::ISceneComponentSchema
{
public:
    std::string_view GetComponentName() const override { return "ProcgenCity"; }

    ECS::ComponentTypeId GetOwnedComponentType() const override
    {
        return ECS::GetComponentTypeId<Components::ProcgenCity>();
    }

    bool IsPresent(const ECS::World& world, ECS::EntityHandle entity) const override
    {
        return world.HasComponent<Components::ProcgenCity>(entity);
    }

    void Serialize(const ECS::World& world, ECS::EntityHandle entity,
                   const Scene::SceneWriteContext& /*ctx*/,
                   std::vector<std::string>& outLines) const override
    {
        const auto* comp = world.GetComponent<Components::ProcgenCity>(entity);
        if (!comp)
            return;

        outLines.push_back("ProcgenCity.seed = " + std::to_string(comp->Seed));
        outLines.push_back("ProcgenCity.plan = " + std::to_string(static_cast<int>(comp->Plan)));
        outLines.push_back("ProcgenCity.surface = " + std::to_string(static_cast<int>(comp->Surface)));
        outLines.push_back("ProcgenCity.circuit = " + std::to_string(static_cast<int>(comp->Circuit)));
        outLines.push_back(std::string("ProcgenCity.raceCircuit = ") + (comp->RaceCircuit ? "true" : "false"));
        outLines.push_back("ProcgenCity.worldRadius = " + Scene::FormatFloat(comp->WorldRadius));
        outLines.push_back("ProcgenCity.gridAngleDegrees = " + Scene::FormatFloat(comp->GridAngleDegrees));
        outLines.push_back("ProcgenCity.streetBend = " + Scene::FormatFloat(comp->StreetBend));
        outLines.push_back("ProcgenCity.radialBlend = " + Scene::FormatFloat(comp->RadialBlend));
        outLines.push_back("ProcgenCity.highwaySpacing = " + Scene::FormatFloat(comp->HighwaySpacing));
        outLines.push_back("ProcgenCity.localSpacing = " + Scene::FormatFloat(comp->LocalSpacing));
        outLines.push_back("ProcgenCity.highwayHalfWidth = " + Scene::FormatFloat(comp->HighwayHalfWidth));
        outLines.push_back("ProcgenCity.localHalfWidth = " + Scene::FormatFloat(comp->LocalHalfWidth));
        outLines.push_back("ProcgenCity.roadThickness = " + Scene::FormatFloat(comp->RoadThickness));
        outLines.push_back("ProcgenCity.floorHeight = " + Scene::FormatFloat(comp->FloorHeight));
        outLines.push_back("ProcgenCity.commercialMinFloors = " + std::to_string(comp->CommercialMinFloors));
        outLines.push_back("ProcgenCity.commercialMaxFloors = " + std::to_string(comp->CommercialMaxFloors));
        outLines.push_back("ProcgenCity.residentialMinFloors = " + std::to_string(comp->ResidentialMinFloors));
        outLines.push_back("ProcgenCity.residentialMaxFloors = " + std::to_string(comp->ResidentialMaxFloors));
        outLines.push_back("ProcgenCity.maxBuildings = " + std::to_string(comp->MaxBuildings));
        outLines.push_back(std::string("ProcgenCity.castsShadows = ") + (comp->CastsShadows ? "true" : "false"));
        outLines.push_back(std::string("ProcgenCity.useRichSceneHierarchy = ") + (comp->UseRichSceneHierarchy ? "true" : "false"));
        outLines.push_back("ProcgenCity.revision = " + std::to_string(comp->Revision));
    }

    bool ApplyProperty(ECS::World& world, ECS::EntityHandle entity,
                       const Scene::SceneReadContext& ctx,
                       std::string_view property, std::string_view value,
                       std::string* outError) const override
    {
        Components::ProcgenCity comp{};
        if (const auto* existing = world.GetComponent<Components::ProcgenCity>(entity))
            comp = *existing;

        std::string key;
        key.reserve(property.size());
        for (unsigned char c : property)
            key.push_back(static_cast<char>(std::tolower(c)));

        bool ok = true;
        int64_t tmpInt = 0;
        if (key == "seed")
        {
            ok = ParseInt(value, tmpInt, outError);
            if (ok) comp.Seed = static_cast<uint32_t>(std::max<int64_t>(0, tmpInt));
        }
        else if (key == "plan")
        {
            ok = ParseInt(value, tmpInt, outError);
            if (ok) comp.Plan = static_cast<uint8_t>(std::clamp<int64_t>(tmpInt, 0, static_cast<int64_t>(CityPlan::Count) - 1));
        }
        else if (key == "surface")
        {
            ok = ParseInt(value, tmpInt, outError);
            if (ok) comp.Surface = static_cast<uint8_t>(std::clamp<int64_t>(tmpInt, 0, static_cast<int64_t>(RoadSurface::Count) - 1));
        }
        else if (key == "circuit")
        {
            ok = ParseInt(value, tmpInt, outError);
            if (ok) comp.Circuit = static_cast<uint8_t>(std::clamp<int64_t>(tmpInt, 0, static_cast<int64_t>(CircuitStyle::Midtown)));
        }
        else if (key == "racecircuit")
            ok = ParseBool(value, comp.RaceCircuit, outError);
        else if (key == "worldradius")
            ok = ParseFloat(value, comp.WorldRadius, outError);
        else if (key == "gridangledegrees")
            ok = ParseFloat(value, comp.GridAngleDegrees, outError);
        else if (key == "streetbend")
            ok = ParseFloat(value, comp.StreetBend, outError);
        else if (key == "radialblend")
            ok = ParseFloat(value, comp.RadialBlend, outError);
        else if (key == "highwayspacing")
            ok = ParseFloat(value, comp.HighwaySpacing, outError);
        else if (key == "localspacing")
            ok = ParseFloat(value, comp.LocalSpacing, outError);
        else if (key == "highwayhalfwidth")
            ok = ParseFloat(value, comp.HighwayHalfWidth, outError);
        else if (key == "localhalfwidth")
            ok = ParseFloat(value, comp.LocalHalfWidth, outError);
        else if (key == "roadthickness")
            ok = ParseFloat(value, comp.RoadThickness, outError);
        else if (key == "floorheight")
            ok = ParseFloat(value, comp.FloorHeight, outError);
        else if (key == "commercialminfloors")
        {
            ok = ParseInt(value, tmpInt, outError);
            if (ok) comp.CommercialMinFloors = static_cast<int32_t>(tmpInt);
        }
        else if (key == "commercialmaxfloors")
        {
            ok = ParseInt(value, tmpInt, outError);
            if (ok) comp.CommercialMaxFloors = static_cast<int32_t>(tmpInt);
        }
        else if (key == "residentialminfloors")
        {
            ok = ParseInt(value, tmpInt, outError);
            if (ok) comp.ResidentialMinFloors = static_cast<int32_t>(tmpInt);
        }
        else if (key == "residentialmaxfloors")
        {
            ok = ParseInt(value, tmpInt, outError);
            if (ok) comp.ResidentialMaxFloors = static_cast<int32_t>(tmpInt);
        }
        else if (key == "maxbuildings")
        {
            ok = ParseInt(value, tmpInt, outError);
            if (ok) comp.MaxBuildings = static_cast<int32_t>(tmpInt);
        }
        else if (key == "castsshadows")
            ok = ParseBool(value, comp.CastsShadows, outError);
        else if (key == "userichscenehierarchy")
            ok = ParseBool(value, comp.UseRichSceneHierarchy, outError);
        else if (key == "revision")
        {
            ok = ParseInt(value, tmpInt, outError);
            if (ok && tmpInt > 0) comp.Revision = static_cast<uint32_t>(tmpInt);
        }
        else
            return Scene::ReportUnknownField(ctx, GetComponentName(), property, outError);

        if (!ok)
            return false;
        SanitizeCityComponent(comp);
        world.AddComponentImmediate(entity, comp);
        return true;
    }

    bool AddDefault(ECS::World& world, ECS::EntityHandle entity, std::string* /*outError*/) const override
    {
        world.AddComponentImmediate(entity, Components::ProcgenCity{});
        return true;
    }

    bool Remove(ECS::World& world, ECS::EntityHandle entity) const override
    {
        world.RemoveComponentImmediate<Components::ProcgenCity>(entity);
        return true;
    }
};

} // namespace

void RegisterProcgenCitySceneSchemas()
{
    ECS::ComponentRegistry::RegisterComponent<Components::ProcgenCity>("ProcgenCity");
    if (Scene::SceneSchemaRegistry::HasRegistered("ProcgenCity"))
        return;
    Scene::SceneSchemaRegistry::Register(std::make_unique<ProcgenCitySceneSchema>());
}

} // namespace GameEngine::ProcgenCities
