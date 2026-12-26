#include "FireSimulationSceneSchema.h"

#include "ECS/Component/ComponentRegistry.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "FireSimulationComponent.h"
#include "Scene/SceneSchemaRegistry.h"
#include "Scene/SceneValue.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <memory>
#include <string>
#include <string_view>

namespace GameEngine::FireSimulation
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
        if (outError)
            *outError = "Expected true or false";
        return false;
    }
    out = v.BoolValue;
    return true;
}

bool ParseFloat(std::string_view value, float& out, std::string* outError)
{
    Scene::SceneValue v;
    if (!Scene::ParseValue(value, v, outError))
        return false;
    if (v.Kind == Scene::SceneValueKind::Float)
        return Scene::ClampFiniteFloat(static_cast<float>(v.FloatValue), out, -1.0e9f, 1.0e9f, outError);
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

bool ParseUInt32(std::string_view value, std::uint32_t& out, std::string* outError)
{
    Scene::SceneValue v;
    if (!Scene::ParseValue(value, v, outError))
        return false;
    if (v.Kind == Scene::SceneValueKind::Int)
    {
        out = (v.IntValue < 0) ? 0u : static_cast<std::uint32_t>(v.IntValue);
        return true;
    }
    if (v.Kind == Scene::SceneValueKind::Float)
    {
        const long long rounded = std::llround(v.FloatValue);
        out = (rounded < 0) ? 0u : static_cast<std::uint32_t>(rounded);
        return true;
    }
    if (outError)
        *outError = "Expected unsigned integer";
    return false;
}

class FireSimulationSceneSchema final : public Scene::ISceneComponentSchema
{
public:
    std::string_view GetComponentName() const override { return "FireSimulation"; }

    ECS::ComponentTypeId GetOwnedComponentType() const override
    {
        return ECS::GetComponentTypeId<Components::FireSimulation>();
    }

    bool IsPresent(const ECS::World& world, ECS::EntityHandle entity) const override
    {
        return world.HasComponent<Components::FireSimulation>(entity);
    }

    void Serialize(const ECS::World& world,
                   ECS::EntityHandle entity,
                   const Scene::SceneWriteContext& /*ctx*/,
                   std::vector<std::string>& outLines) const override
    {
        const auto* comp = world.GetComponent<Components::FireSimulation>(entity);
        if (!comp)
            return;

        outLines.push_back(std::string("FireSimulation.enabled = ") + (comp->Enabled ? "true" : "false"));
        outLines.push_back("FireSimulation.preset = " + std::to_string(static_cast<int>(comp->Preset)));
        outLines.push_back("FireSimulation.gridWidth = " + std::to_string(comp->GridWidth));
        outLines.push_back("FireSimulation.gridHeight = " + std::to_string(comp->GridHeight));
        outLines.push_back("FireSimulation.cellSize = " + Scene::FormatFloat(comp->CellSize));
        outLines.push_back("FireSimulation.seed = " + std::to_string(comp->Seed));
        outLines.push_back("FireSimulation.windX = " + Scene::FormatFloat(comp->WindX));
        outLines.push_back("FireSimulation.windZ = " + Scene::FormatFloat(comp->WindZ));
        outLines.push_back("FireSimulation.heatDiffusionRate = " + Scene::FormatFloat(comp->HeatDiffusionRate));
        outLines.push_back("FireSimulation.windHeatBias = " + Scene::FormatFloat(comp->WindHeatBias));
        outLines.push_back("FireSimulation.heatCoolingRate = " + Scene::FormatFloat(comp->HeatCoolingRate));
        outLines.push_back("FireSimulation.ignitionTemperature = " + Scene::FormatFloat(comp->IgnitionTemperature));
        outLines.push_back("FireSimulation.burnRate = " + Scene::FormatFloat(comp->BurnRate));
        outLines.push_back("FireSimulation.burnHeatRelease = " + Scene::FormatFloat(comp->BurnHeatRelease));

        outLines.push_back("FireSimulation.moistureCoolingFactor = " + Scene::FormatFloat(comp->MoistureCoolingFactor));
        outLines.push_back("FireSimulation.moistureEvaporationRate = " + Scene::FormatFloat(comp->MoistureEvaporationRate));
        outLines.push_back("FireSimulation.extinguishMoistureThreshold = " + Scene::FormatFloat(comp->ExtinguishMoistureThreshold));
        outLines.push_back("FireSimulation.smokeEmissionRate = " + Scene::FormatFloat(comp->SmokeEmissionRate));
        outLines.push_back("FireSimulation.smokeDissipationRate = " + Scene::FormatFloat(comp->SmokeDissipationRate));
        outLines.push_back("FireSimulation.emberSpawnChance = " + Scene::FormatFloat(comp->EmberSpawnChance));
        outLines.push_back("FireSimulation.emberHeatImpulse = " + Scene::FormatFloat(comp->EmberHeatImpulse));

        outLines.push_back("FireSimulation.halfExtentX = " + Scene::FormatFloat(comp->HalfExtentX));
        outLines.push_back("FireSimulation.flameHalfHeight = " + Scene::FormatFloat(comp->FlameHalfHeight));
        outLines.push_back("FireSimulation.halfExtentZ = " + Scene::FormatFloat(comp->HalfExtentZ));
        outLines.push_back("FireSimulation.windShearX = " + Scene::FormatFloat(comp->WindShearX));
        outLines.push_back("FireSimulation.windShearZ = " + Scene::FormatFloat(comp->WindShearZ));
        outLines.push_back("FireSimulation.noiseScale = " + Scene::FormatFloat(comp->NoiseScale));
        outLines.push_back("FireSimulation.warpStrength = " + Scene::FormatFloat(comp->WarpStrength));
        outLines.push_back("FireSimulation.riseSpeed = " + Scene::FormatFloat(comp->RiseSpeed));
        outLines.push_back("FireSimulation.densityScale = " + Scene::FormatFloat(comp->DensityScale));
        outLines.push_back("FireSimulation.absorptionCoeff = " + Scene::FormatFloat(comp->AbsorptionCoeff));
        outLines.push_back("FireSimulation.emissionIntensity = " + Scene::FormatFloat(comp->EmissionIntensity));
        outLines.push_back("FireSimulation.minKelvin = " + Scene::FormatFloat(comp->MinKelvin));
        outLines.push_back("FireSimulation.maxKelvin = " + Scene::FormatFloat(comp->MaxKelvin));
        outLines.push_back("FireSimulation.coreTaperPower = " + Scene::FormatFloat(comp->CoreTaperPower));
        outLines.push_back("FireSimulation.raySteps = " + std::to_string(comp->RaySteps));
        outLines.push_back("FireSimulation.flameIntensity = " + Scene::FormatFloat(comp->FlameIntensity));
    }

    bool ApplyProperty(ECS::World& world,
                       ECS::EntityHandle entity,
                       const Scene::SceneReadContext& ctx,
                       std::string_view property,
                       std::string_view value,
                       std::string* outError) const override
    {
        Components::FireSimulation comp{};
        Scene::CopyStoredComponent(comp, world.GetComponent<Components::FireSimulation>(entity));

        std::string key;
        key.reserve(property.size());
        for (unsigned char c : property)
            key.push_back(static_cast<char>(std::tolower(c)));

        bool ok = true;
        if (key == "enabled")
            ok = ParseBool(value, comp.Enabled, outError);
        else if (key == "preset")
        {
            int raw = 0;
            ok = ParseInt(value, raw, outError);
            if (ok)
                comp.Preset = static_cast<Components::FireSimulationPreset>(std::clamp(raw, 0, 3));
        }
        else if (key == "gridwidth")
        {
            ok = ParseUInt32(value, comp.GridWidth, outError);
            if (ok)
                comp.GridWidth = std::clamp(comp.GridWidth, 8u, 256u);
        }
        else if (key == "gridheight")
        {
            ok = ParseUInt32(value, comp.GridHeight, outError);
            if (ok)
                comp.GridHeight = std::clamp(comp.GridHeight, 8u, 256u);
        }
        else if (key == "cellsize")
            ok = ParseFloat(value, comp.CellSize, outError);
        else if (key == "seed")
            ok = ParseUInt32(value, comp.Seed, outError);
        else if (key == "windx")
            ok = ParseFloat(value, comp.WindX, outError);
        else if (key == "windz")
            ok = ParseFloat(value, comp.WindZ, outError);
        else if (key == "heatdiffusionrate")
            ok = ParseFloat(value, comp.HeatDiffusionRate, outError);
        else if (key == "windheatbias")
            ok = ParseFloat(value, comp.WindHeatBias, outError);
        else if (key == "heatcoolingrate")
            ok = ParseFloat(value, comp.HeatCoolingRate, outError);
        else if (key == "ignitiontemperature")
            ok = ParseFloat(value, comp.IgnitionTemperature, outError);
        else if (key == "burnrate")
            ok = ParseFloat(value, comp.BurnRate, outError);
        else if (key == "burnheatrelease")
            ok = ParseFloat(value, comp.BurnHeatRelease, outError);
        else if (key == "moisturecoolingfactor")
            ok = ParseFloat(value, comp.MoistureCoolingFactor, outError);
        else if (key == "moistureevaporationrate")
            ok = ParseFloat(value, comp.MoistureEvaporationRate, outError);
        else if (key == "extinguishmoisturethreshold")
            ok = ParseFloat(value, comp.ExtinguishMoistureThreshold, outError);
        else if (key == "smokeemissionrate")
            ok = ParseFloat(value, comp.SmokeEmissionRate, outError);
        else if (key == "smokedissipationrate")
            ok = ParseFloat(value, comp.SmokeDissipationRate, outError);
        else if (key == "emberspawnchance")
            ok = ParseFloat(value, comp.EmberSpawnChance, outError);
        else if (key == "emberheatimpulse")
            ok = ParseFloat(value, comp.EmberHeatImpulse, outError);
        else if (key == "halfextentx")
            ok = ParseFloat(value, comp.HalfExtentX, outError);
        else if (key == "flamehalfheight")
            ok = ParseFloat(value, comp.FlameHalfHeight, outError);
        else if (key == "halfextentz")
            ok = ParseFloat(value, comp.HalfExtentZ, outError);
        else if (key == "windshearx")
            ok = ParseFloat(value, comp.WindShearX, outError);
        else if (key == "windshearz")
            ok = ParseFloat(value, comp.WindShearZ, outError);
        else if (key == "noisescale")
            ok = ParseFloat(value, comp.NoiseScale, outError);
        else if (key == "warpstrength")
            ok = ParseFloat(value, comp.WarpStrength, outError);
        else if (key == "risespeed")
            ok = ParseFloat(value, comp.RiseSpeed, outError);
        else if (key == "densityscale")
            ok = ParseFloat(value, comp.DensityScale, outError);
        else if (key == "absorptioncoeff")
            ok = ParseFloat(value, comp.AbsorptionCoeff, outError);
        else if (key == "emissionintensity")
            ok = ParseFloat(value, comp.EmissionIntensity, outError);
        else if (key == "minkelvin")
            ok = ParseFloat(value, comp.MinKelvin, outError);
        else if (key == "maxkelvin")
            ok = ParseFloat(value, comp.MaxKelvin, outError);
        else if (key == "coretaperpower")
            ok = ParseFloat(value, comp.CoreTaperPower, outError);
        else if (key == "raysteps")
        {
            ok = ParseUInt32(value, comp.RaySteps, outError);
            if (ok)
                comp.RaySteps = std::clamp(comp.RaySteps, 4u, 128u);
        }
        else if (key == "flameintensity")
            ok = ParseFloat(value, comp.FlameIntensity, outError);
        else
            return Scene::ReportUnknownField(ctx, GetComponentName(), property, outError);

        if (!ok)
            return false;
        world.AddComponentImmediate(entity, comp);
        return true;
    }

    bool AddDefault(ECS::World& world, ECS::EntityHandle entity, std::string* /*outError*/) const override
    {
        world.AddComponentImmediate(entity, Components::FireSimulation{});
        return true;
    }

    bool Remove(ECS::World& world, ECS::EntityHandle entity) const override
    {
        world.RemoveComponentImmediate<Components::FireSimulation>(entity);
        return true;
    }
};

} // namespace

void RegisterFireSimulationSceneSchemas()
{
    ECS::ComponentRegistry::RegisterComponent<Components::FireSimulation>("FireSimulation");
    if (Scene::SceneSchemaRegistry::HasRegistered("FireSimulation"))
        return;
    Scene::SceneSchemaRegistry::Register(std::make_unique<FireSimulationSceneSchema>());
}

} // namespace GameEngine::FireSimulation
