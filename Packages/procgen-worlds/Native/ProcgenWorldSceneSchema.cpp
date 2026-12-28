#include "ProcgenWorldSceneSchema.h"

#include "ECS/Component/ComponentRegistry.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ProcgenWorldComponent.h"
#include "Scene/SceneSchemaRegistry.h"
#include "Scene/SceneValue.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <memory>
#include <string>
#include <string_view>

namespace GameEngine::ProcgenWorlds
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

class ProcgenWorldSceneSchema final : public Scene::ISceneComponentSchema
{
public:
    std::string_view GetComponentName() const override { return "ProcgenWorld"; }

    ECS::ComponentTypeId GetOwnedComponentType() const override
    {
        return ECS::GetComponentTypeId<Components::ProcgenWorld>();
    }

    bool IsPresent(const ECS::World& world, ECS::EntityHandle entity) const override
    {
        return world.HasComponent<Components::ProcgenWorld>(entity);
    }

    void Serialize(const ECS::World& world, ECS::EntityHandle entity,
                   const Scene::SceneWriteContext& /*ctx*/,
                   std::vector<std::string>& outLines) const override
    {
        const auto* comp = world.GetComponent<Components::ProcgenWorld>(entity);
        if (!comp)
            return;

        outLines.push_back("ProcgenWorld.mode = " + std::to_string(static_cast<int>(comp->Mode)));
        outLines.push_back(std::string("ProcgenWorld.solveSeaLevelForOceanFraction = ") +
                           (comp->SolveSeaLevelForOceanFraction ? "true" : "false"));
        outLines.push_back(std::string("ProcgenWorld.castsShadows = ") + (comp->CastsShadows ? "true" : "false"));
        outLines.push_back("ProcgenWorld.seed = " + std::to_string(comp->Seed));
        outLines.push_back("ProcgenWorld.width = " + std::to_string(comp->Width));
        outLines.push_back("ProcgenWorld.height = " + std::to_string(comp->Height));
        outLines.push_back("ProcgenWorld.octaves = " + std::to_string(comp->Octaves));
        outLines.push_back("ProcgenWorld.noiseFrequency = " + Scene::FormatFloat(comp->NoiseFrequency));
        outLines.push_back("ProcgenWorld.radialFalloff = " + Scene::FormatFloat(comp->RadialFalloff));
        outLines.push_back("ProcgenWorld.seaLevel = " + Scene::FormatFloat(comp->SeaLevel));
        outLines.push_back("ProcgenWorld.moistureFrequency = " + Scene::FormatFloat(comp->MoistureFrequency));
        outLines.push_back("ProcgenWorld.worldSizeMeters = " + Scene::FormatFloat(comp->WorldSizeMeters));
        outLines.push_back("ProcgenWorld.elevationScaleMeters = " + Scene::FormatFloat(comp->ElevationScaleMeters));
        outLines.push_back("ProcgenWorld.planetSubdivisions = " + std::to_string(comp->PlanetSubdivisions));
        outLines.push_back("ProcgenWorld.planetRadiusMeters = " + Scene::FormatFloat(comp->PlanetRadiusMeters));
        outLines.push_back("ProcgenWorld.planetReliefMeters = " + Scene::FormatFloat(comp->PlanetReliefMeters));
        outLines.push_back("ProcgenWorld.polarIceLatitude = " + Scene::FormatFloat(comp->PolarIceLatitude));
        outLines.push_back("ProcgenWorld.targetOceanFraction = " + Scene::FormatFloat(comp->TargetOceanFraction));
        outLines.push_back("ProcgenWorld.revision = " + std::to_string(comp->Revision));
    }

    bool ApplyProperty(ECS::World& world, ECS::EntityHandle entity,
                       const Scene::SceneReadContext& ctx,
                       std::string_view property, std::string_view value,
                       std::string* outError) const override
    {
        Components::ProcgenWorld comp{};
        if (const auto* existing = world.GetComponent<Components::ProcgenWorld>(entity))
            comp = *existing;

        std::string key;
        key.reserve(property.size());
        for (unsigned char c : property)
            key.push_back(static_cast<char>(std::tolower(c)));

        bool ok = true;
        int64_t tmpInt = 0;
        if (key == "mode")
        {
            ok = ParseInt(value, tmpInt, outError);
            if (ok) comp.Mode = static_cast<uint8_t>(std::clamp<int64_t>(tmpInt, 0, 1));
        }
        else if (key == "solvesealevelforoceanfraction")
            ok = ParseBool(value, comp.SolveSeaLevelForOceanFraction, outError);
        else if (key == "castsshadows")
            ok = ParseBool(value, comp.CastsShadows, outError);
        else if (key == "seed")
        {
            ok = ParseInt(value, tmpInt, outError);
            if (ok) comp.Seed = static_cast<uint32_t>(std::max<int64_t>(0, tmpInt));
        }
        else if (key == "width")
        {
            ok = ParseInt(value, tmpInt, outError);
            if (ok) comp.Width = static_cast<uint32_t>(std::max<int64_t>(8, tmpInt));
        }
        else if (key == "height")
        {
            ok = ParseInt(value, tmpInt, outError);
            if (ok) comp.Height = static_cast<uint32_t>(std::max<int64_t>(8, tmpInt));
        }
        else if (key == "octaves")
        {
            ok = ParseInt(value, tmpInt, outError);
            if (ok) comp.Octaves = static_cast<int32_t>(tmpInt);
        }
        else if (key == "noisefrequency")
            ok = ParseFloat(value, comp.NoiseFrequency, outError);
        else if (key == "radialfalloff")
            ok = ParseFloat(value, comp.RadialFalloff, outError);
        else if (key == "sealevel")
            ok = ParseFloat(value, comp.SeaLevel, outError);
        else if (key == "moisturefrequency")
            ok = ParseFloat(value, comp.MoistureFrequency, outError);
        else if (key == "worldsizemeters")
            ok = ParseFloat(value, comp.WorldSizeMeters, outError);
        else if (key == "elevationscalemeters")
            ok = ParseFloat(value, comp.ElevationScaleMeters, outError);
        else if (key == "planetsubdivisions")
        {
            ok = ParseInt(value, tmpInt, outError);
            if (ok) comp.PlanetSubdivisions = static_cast<int32_t>(tmpInt);
        }
        else if (key == "planetradiusmeters")
            ok = ParseFloat(value, comp.PlanetRadiusMeters, outError);
        else if (key == "planetreliefmeters")
            ok = ParseFloat(value, comp.PlanetReliefMeters, outError);
        else if (key == "polaricelatitude")
            ok = ParseFloat(value, comp.PolarIceLatitude, outError);
        else if (key == "targetoceanfraction")
            ok = ParseFloat(value, comp.TargetOceanFraction, outError);
        else if (key == "revision")
        {
            ok = ParseInt(value, tmpInt, outError);
            if (ok && tmpInt > 0) comp.Revision = static_cast<uint32_t>(tmpInt);
        }
        else
            return Scene::ReportUnknownField(ctx, GetComponentName(), property, outError);

        if (!ok)
            return false;
        SanitizeWorldComponent(comp);
        world.AddComponentImmediate(entity, comp);
        return true;
    }

    bool AddDefault(ECS::World& world, ECS::EntityHandle entity, std::string* /*outError*/) const override
    {
        world.AddComponentImmediate(entity, Components::ProcgenWorld{});
        return true;
    }

    bool Remove(ECS::World& world, ECS::EntityHandle entity) const override
    {
        world.RemoveComponentImmediate<Components::ProcgenWorld>(entity);
        return true;
    }
};

} // namespace

void RegisterProcgenWorldSceneSchemas()
{
    ECS::ComponentRegistry::RegisterComponent<Components::ProcgenWorld>("ProcgenWorld");
    if (Scene::SceneSchemaRegistry::HasRegistered("ProcgenWorld"))
        return;
    Scene::SceneSchemaRegistry::Register(std::make_unique<ProcgenWorldSceneSchema>());
}

} // namespace GameEngine::ProcgenWorlds
