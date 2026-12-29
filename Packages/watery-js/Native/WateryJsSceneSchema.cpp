#include "WateryJsSceneSchema.h"

#include "ECS/Component/ComponentRegistry.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "Scene/SceneSchemaRegistry.h"
#include "Scene/SceneValue.h"
#include "WateryJsComponent.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <memory>
#include <string>
#include <string_view>

namespace GameEngine::WateryJs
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

bool ParseInt(std::string_view value, std::int64_t& out, std::string* outError)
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
        out = static_cast<std::int64_t>(std::llround(v.FloatValue));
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

class WateryWaterBodySceneSchema final : public Scene::ISceneComponentSchema
{
public:
    std::string_view GetComponentName() const override { return "WateryWaterBody"; }

    ECS::ComponentTypeId GetOwnedComponentType() const override
    {
        return ECS::GetComponentTypeId<Components::WateryWaterBody>();
    }

    bool IsPresent(const ECS::World& world, ECS::EntityHandle entity) const override
    {
        return world.HasComponent<Components::WateryWaterBody>(entity);
    }

    void Serialize(const ECS::World& world, ECS::EntityHandle entity,
                   const Scene::SceneWriteContext& /*ctx*/,
                   std::vector<std::string>& outLines) const override
    {
        const auto* comp = world.GetComponent<Components::WateryWaterBody>(entity);
        if (!comp)
            return;

        outLines.push_back("WateryWaterBody.seed = " + std::to_string(comp->Seed));
        outLines.push_back("WateryWaterBody.kind = " + std::to_string(static_cast<int>(comp->Kind)));
        outLines.push_back("WateryWaterBody.preset = " + std::to_string(static_cast<int>(comp->Preset)));
        outLines.push_back(std::string("WateryWaterBody.usePondOutline = ") + (comp->UsePondOutline ? "true" : "false"));
        outLines.push_back(std::string("WateryWaterBody.castsShadows = ") + (comp->CastsShadows ? "true" : "false"));
        outLines.push_back("WateryWaterBody.width = " + Scene::FormatFloat(comp->Width));
        outLines.push_back("WateryWaterBody.depth = " + Scene::FormatFloat(comp->Depth));
        outLines.push_back("WateryWaterBody.segments = " + std::to_string(comp->Segments));
        outLines.push_back("WateryWaterBody.waterDepth = " + Scene::FormatFloat(comp->WaterDepth));
        outLines.push_back("WateryWaterBody.windSpeed = " + Scene::FormatFloat(comp->WindSpeed));
        outLines.push_back("WateryWaterBody.windAngleDegrees = " + Scene::FormatFloat(comp->WindAngleDegrees));
        outLines.push_back("WateryWaterBody.flowSpeed = " + Scene::FormatFloat(comp->FlowSpeed));
        outLines.push_back("WateryWaterBody.timePhase = " + Scene::FormatFloat(comp->TimePhase));
        outLines.push_back("WateryWaterBody.temperatureC = " + Scene::FormatFloat(comp->TemperatureC));
        outLines.push_back("WateryWaterBody.clarity = " + Scene::FormatFloat(comp->Clarity));
        outLines.push_back("WateryWaterBody.foamStrength = " + Scene::FormatFloat(comp->FoamStrength));
        outLines.push_back("WateryWaterBody.causticsStrength = " + Scene::FormatFloat(comp->CausticsStrength));
        outLines.push_back("WateryWaterBody.shoreFade = " + Scene::FormatFloat(comp->ShoreFade));
        outLines.push_back("WateryWaterBody.ior = " + Scene::FormatFloat(comp->Ior));
        outLines.push_back("WateryWaterBody.shaftStrength = " + Scene::FormatFloat(comp->ShaftStrength));
        outLines.push_back("WateryWaterBody.riverLength = " + Scene::FormatFloat(comp->RiverLength));
        outLines.push_back("WateryWaterBody.riverWidth = " + Scene::FormatFloat(comp->RiverWidth));
        outLines.push_back("WateryWaterBody.riverSlope = " + Scene::FormatFloat(comp->RiverSlope));
        outLines.push_back("WateryWaterBody.riverMeander = " + Scene::FormatFloat(comp->RiverMeander));
        outLines.push_back("WateryWaterBody.rapidsCalm = " + Scene::FormatFloat(comp->RapidsCalm));
        outLines.push_back("WateryWaterBody.waveHeight = " + Scene::FormatFloat(comp->WaveHeight));
        outLines.push_back("WateryWaterBody.waveLength = " + Scene::FormatFloat(comp->WaveLength));
        outLines.push_back("WateryWaterBody.wavePhase = " + Scene::FormatFloat(comp->WavePhase));
        outLines.push_back("WateryWaterBody.beachSlope = " + Scene::FormatFloat(comp->BeachSlope));
        outLines.push_back("WateryWaterBody.iceThickness = " + Scene::FormatFloat(comp->IceThickness));
        outLines.push_back("WateryWaterBody.iceForce = " + Scene::FormatFloat(comp->IceForce));
        outLines.push_back("WateryWaterBody.iceAge = " + Scene::FormatFloat(comp->IceAge));
        outLines.push_back("WateryWaterBody.iceScale = " + Scene::FormatFloat(comp->IceScale));
        outLines.push_back("WateryWaterBody.revision = " + std::to_string(comp->Revision));
    }

    bool ApplyProperty(ECS::World& world, ECS::EntityHandle entity,
                       const Scene::SceneReadContext& ctx,
                       std::string_view property, std::string_view value,
                       std::string* outError) const override
    {
        Components::WateryWaterBody comp{};
        if (const auto* existing = world.GetComponent<Components::WateryWaterBody>(entity))
            comp = *existing;

        std::string key;
        key.reserve(property.size());
        for (unsigned char c : property)
            key.push_back(static_cast<char>(std::tolower(c)));

        bool ok = true;
        std::int64_t tmpInt = 0;
        if (key == "seed")
        {
            ok = ParseInt(value, tmpInt, outError);
            if (ok) comp.Seed = static_cast<std::uint32_t>(std::max<std::int64_t>(0, tmpInt));
        }
        else if (key == "kind")
        {
            ok = ParseInt(value, tmpInt, outError);
            if (ok) comp.Kind = static_cast<std::uint8_t>(std::clamp<std::int64_t>(tmpInt, 0, static_cast<std::int64_t>(WaterBodyKind::Count) - 1));
        }
        else if (key == "preset")
        {
            ok = ParseInt(value, tmpInt, outError);
            if (ok) comp.Preset = static_cast<std::uint8_t>(std::clamp<std::int64_t>(tmpInt, 0, static_cast<std::int64_t>(WaterPreset::Count) - 1));
        }
        else if (key == "usepondoutline") ok = ParseBool(value, comp.UsePondOutline, outError);
        else if (key == "castsshadows") ok = ParseBool(value, comp.CastsShadows, outError);
        else if (key == "width") ok = ParseFloat(value, comp.Width, outError);
        else if (key == "depth") ok = ParseFloat(value, comp.Depth, outError);
        else if (key == "segments")
        {
            ok = ParseInt(value, tmpInt, outError);
            if (ok) comp.Segments = static_cast<std::int32_t>(tmpInt);
        }
        else if (key == "waterdepth") ok = ParseFloat(value, comp.WaterDepth, outError);
        else if (key == "windspeed") ok = ParseFloat(value, comp.WindSpeed, outError);
        else if (key == "windangledegrees") ok = ParseFloat(value, comp.WindAngleDegrees, outError);
        else if (key == "flowspeed") ok = ParseFloat(value, comp.FlowSpeed, outError);
        else if (key == "timephase") ok = ParseFloat(value, comp.TimePhase, outError);
        else if (key == "temperaturec") ok = ParseFloat(value, comp.TemperatureC, outError);
        else if (key == "clarity") ok = ParseFloat(value, comp.Clarity, outError);
        else if (key == "foamstrength") ok = ParseFloat(value, comp.FoamStrength, outError);
        else if (key == "causticsstrength") ok = ParseFloat(value, comp.CausticsStrength, outError);
        else if (key == "shorefade") ok = ParseFloat(value, comp.ShoreFade, outError);
        else if (key == "ior") ok = ParseFloat(value, comp.Ior, outError);
        else if (key == "shaftstrength") ok = ParseFloat(value, comp.ShaftStrength, outError);
        else if (key == "riverlength") ok = ParseFloat(value, comp.RiverLength, outError);
        else if (key == "riverwidth") ok = ParseFloat(value, comp.RiverWidth, outError);
        else if (key == "riverslope") ok = ParseFloat(value, comp.RiverSlope, outError);
        else if (key == "rivermeander") ok = ParseFloat(value, comp.RiverMeander, outError);
        else if (key == "rapidscalm") ok = ParseFloat(value, comp.RapidsCalm, outError);
        else if (key == "waveheight") ok = ParseFloat(value, comp.WaveHeight, outError);
        else if (key == "wavelength") ok = ParseFloat(value, comp.WaveLength, outError);
        else if (key == "wavephase") ok = ParseFloat(value, comp.WavePhase, outError);
        else if (key == "beachslope") ok = ParseFloat(value, comp.BeachSlope, outError);
        else if (key == "icethickness") ok = ParseFloat(value, comp.IceThickness, outError);
        else if (key == "iceforce") ok = ParseFloat(value, comp.IceForce, outError);
        else if (key == "iceage") ok = ParseFloat(value, comp.IceAge, outError);
        else if (key == "icescale") ok = ParseFloat(value, comp.IceScale, outError);
        else if (key == "revision")
        {
            ok = ParseInt(value, tmpInt, outError);
            if (ok && tmpInt > 0) comp.Revision = static_cast<std::uint32_t>(tmpInt);
        }
        else
            return Scene::ReportUnknownField(ctx, GetComponentName(), property, outError);

        if (!ok)
            return false;
        SanitizeWaterBodyComponent(comp);
        world.AddComponentImmediate(entity, comp);
        return true;
    }

    bool AddDefault(ECS::World& world, ECS::EntityHandle entity, std::string* /*outError*/) const override
    {
        world.AddComponentImmediate(entity, Components::WateryWaterBody{});
        return true;
    }

    bool Remove(ECS::World& world, ECS::EntityHandle entity) const override
    {
        world.RemoveComponentImmediate<Components::WateryWaterBody>(entity);
        return true;
    }
};

} // namespace

void RegisterWateryJsSceneSchemas()
{
    ECS::ComponentRegistry::RegisterComponent<Components::WateryWaterBody>("WateryWaterBody");
    if (Scene::SceneSchemaRegistry::HasRegistered("WateryWaterBody"))
        return;
    Scene::SceneSchemaRegistry::Register(std::make_unique<WateryWaterBodySceneSchema>());
}

} // namespace GameEngine::WateryJs
