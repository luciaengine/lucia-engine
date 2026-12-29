#include "FireyJsSceneSchema.h"

#include "ECS/Component/ComponentRegistry.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "FireyJsComponent.h"
#include "Scene/SceneSchemaRegistry.h"
#include "Scene/SceneValue.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <memory>
#include <string>
#include <string_view>

namespace GameEngine::FireyJs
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

class FireyJsSceneSchema final : public Scene::ISceneComponentSchema
{
public:
    std::string_view GetComponentName() const override { return "FireyEffect"; }

    ECS::ComponentTypeId GetOwnedComponentType() const override
    {
        return ECS::GetComponentTypeId<Components::FireyEffect>();
    }

    bool IsPresent(const ECS::World& world, ECS::EntityHandle entity) const override
    {
        return world.HasComponent<Components::FireyEffect>(entity);
    }

    void Serialize(const ECS::World& world, ECS::EntityHandle entity,
                   const Scene::SceneWriteContext& /*ctx*/,
                   std::vector<std::string>& outLines) const override
    {
        const auto* comp = world.GetComponent<Components::FireyEffect>(entity);
        if (!comp)
            return;

        outLines.push_back("FireyEffect.seed = " + std::to_string(comp->Seed));
        outLines.push_back("FireyEffect.scene = " + std::to_string(static_cast<int>(comp->Scene)));
        outLines.push_back("FireyEffect.palette = " + std::to_string(static_cast<int>(comp->Palette)));
        outLines.push_back("FireyEffect.quality = " + std::to_string(static_cast<int>(comp->Quality)));
        outLines.push_back("FireyEffect.thermalMaterial = " + std::to_string(static_cast<int>(comp->ThermalMaterial)));
        outLines.push_back("FireyEffect.width = " + Scene::FormatFloat(comp->Width));
        outLines.push_back("FireyEffect.height = " + Scene::FormatFloat(comp->Height));
        outLines.push_back("FireyEffect.intensity = " + Scene::FormatFloat(comp->Intensity));
        outLines.push_back("FireyEffect.smoke = " + Scene::FormatFloat(comp->Smoke));
        outLines.push_back("FireyEffect.sparks = " + Scene::FormatFloat(comp->Sparks));
        outLines.push_back("FireyEffect.windX = " + Scene::FormatFloat(comp->WindX));
        outLines.push_back("FireyEffect.windZ = " + Scene::FormatFloat(comp->WindZ));
        outLines.push_back("FireyEffect.ambientPressure = " + Scene::FormatFloat(comp->AmbientPressure));
        outLines.push_back("FireyEffect.heatInput = " + Scene::FormatFloat(comp->HeatInput));
        outLines.push_back("FireyEffect.cooling = " + Scene::FormatFloat(comp->Cooling));
        outLines.push_back("FireyEffect.oxygen = " + Scene::FormatFloat(comp->Oxygen));
        outLines.push_back("FireyEffect.timeSeconds = " + Scene::FormatFloat(comp->TimeSeconds));
        outLines.push_back("FireyEffect.audioGain = " + Scene::FormatFloat(comp->AudioGain));
        outLines.push_back("FireyEffect.distanceMeters = " + Scene::FormatFloat(comp->DistanceMeters));
        outLines.push_back("FireyEffect.pan = " + Scene::FormatFloat(comp->Pan));
        outLines.push_back(std::string("FireyEffect.lit = ") + (comp->Lit ? "true" : "false"));
        outLines.push_back(std::string("FireyEffect.includeHardware = ") + (comp->IncludeHardware ? "true" : "false"));
        outLines.push_back(std::string("FireyEffect.castsShadows = ") + (comp->CastsShadows ? "true" : "false"));
        outLines.push_back("FireyEffect.revision = " + std::to_string(comp->Revision));
    }

    bool ApplyProperty(ECS::World& world, ECS::EntityHandle entity,
                       const Scene::SceneReadContext& ctx,
                       std::string_view property, std::string_view value,
                       std::string* outError) const override
    {
        Components::FireyEffect comp{};
        if (const auto* existing = world.GetComponent<Components::FireyEffect>(entity))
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
        else if (key == "scene")
        {
            ok = ParseInt(value, tmpInt, outError);
            if (ok) comp.Scene = static_cast<uint8_t>(std::clamp<int64_t>(tmpInt, 0, static_cast<int64_t>(FireySceneId::Count) - 1));
        }
        else if (key == "palette")
        {
            ok = ParseInt(value, tmpInt, outError);
            if (ok) comp.Palette = static_cast<uint8_t>(std::clamp<int64_t>(tmpInt, 0, static_cast<int64_t>(FireyPaletteId::Count) - 1));
        }
        else if (key == "quality")
        {
            ok = ParseInt(value, tmpInt, outError);
            if (ok) comp.Quality = static_cast<uint8_t>(std::clamp<int64_t>(tmpInt, 0, static_cast<int64_t>(FireyQuality::Count) - 1));
        }
        else if (key == "thermalmaterial")
        {
            ok = ParseInt(value, tmpInt, outError);
            if (ok) comp.ThermalMaterial = static_cast<uint8_t>(std::clamp<int64_t>(tmpInt, 0, static_cast<int64_t>(FireyThermalMaterial::Count) - 1));
        }
        else if (key == "width")           ok = ParseFloat(value, comp.Width, outError);
        else if (key == "height")          ok = ParseFloat(value, comp.Height, outError);
        else if (key == "intensity")       ok = ParseFloat(value, comp.Intensity, outError);
        else if (key == "smoke")           ok = ParseFloat(value, comp.Smoke, outError);
        else if (key == "sparks")          ok = ParseFloat(value, comp.Sparks, outError);
        else if (key == "windx")           ok = ParseFloat(value, comp.WindX, outError);
        else if (key == "windz")           ok = ParseFloat(value, comp.WindZ, outError);
        else if (key == "ambientpressure") ok = ParseFloat(value, comp.AmbientPressure, outError);
        else if (key == "heatinput")       ok = ParseFloat(value, comp.HeatInput, outError);
        else if (key == "cooling")         ok = ParseFloat(value, comp.Cooling, outError);
        else if (key == "oxygen")          ok = ParseFloat(value, comp.Oxygen, outError);
        else if (key == "timeseconds")     ok = ParseFloat(value, comp.TimeSeconds, outError);
        else if (key == "audiogain")       ok = ParseFloat(value, comp.AudioGain, outError);
        else if (key == "distancemeters")  ok = ParseFloat(value, comp.DistanceMeters, outError);
        else if (key == "pan")             ok = ParseFloat(value, comp.Pan, outError);
        else if (key == "lit")             ok = ParseBool(value, comp.Lit, outError);
        else if (key == "includehardware") ok = ParseBool(value, comp.IncludeHardware, outError);
        else if (key == "castsshadows")    ok = ParseBool(value, comp.CastsShadows, outError);
        else if (key == "revision")
        {
            ok = ParseInt(value, tmpInt, outError);
            if (ok && tmpInt > 0) comp.Revision = static_cast<uint32_t>(tmpInt);
        }
        else
            return Scene::ReportUnknownField(ctx, GetComponentName(), property, outError);

        if (!ok)
            return false;
        SanitizeFireyComponent(comp);
        world.AddComponentImmediate(entity, comp);
        return true;
    }

    bool AddDefault(ECS::World& world, ECS::EntityHandle entity, std::string* /*outError*/) const override
    {
        world.AddComponentImmediate(entity, Components::FireyEffect{});
        return true;
    }

    bool Remove(ECS::World& world, ECS::EntityHandle entity) const override
    {
        world.RemoveComponentImmediate<Components::FireyEffect>(entity);
        return true;
    }
};

} // namespace

void RegisterFireyJsSceneSchemas()
{
    ECS::ComponentRegistry::RegisterComponent<Components::FireyEffect>("FireyEffect");
    if (Scene::SceneSchemaRegistry::HasRegistered("FireyEffect"))
        return;
    Scene::SceneSchemaRegistry::Register(std::make_unique<FireyJsSceneSchema>());
}

} // namespace GameEngine::FireyJs
