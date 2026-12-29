#include "GeoloJsSceneSchema.h"

#include "ECS/Component/ComponentRegistry.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "GeoloJsComponent.h"
#include "Scene/SceneSchemaRegistry.h"
#include "Scene/SceneValue.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::GeoloJs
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

class GeoloFormationSceneSchema final : public Scene::ISceneComponentSchema
{
public:
    std::string_view GetComponentName() const override { return "GeoloFormation"; }

    ECS::ComponentTypeId GetOwnedComponentType() const override
    {
        return ECS::GetComponentTypeId<Components::GeoloFormation>();
    }

    bool IsPresent(const ECS::World& world, ECS::EntityHandle entity) const override
    {
        return world.HasComponent<Components::GeoloFormation>(entity);
    }

    void Serialize(const ECS::World& world, ECS::EntityHandle entity,
                   const Scene::SceneWriteContext& /*ctx*/,
                   std::vector<std::string>& outLines) const override
    {
        const auto* comp = world.GetComponent<Components::GeoloFormation>(entity);
        if (!comp)
            return;

        outLines.push_back("GeoloFormation.seed = " + std::to_string(comp->Seed));
        outLines.push_back("GeoloFormation.mode = " + std::to_string(static_cast<int>(comp->Mode)));
        outLines.push_back("GeoloFormation.variant = " + std::to_string(static_cast<int>(comp->Variant)));
        outLines.push_back("GeoloFormation.rock = " + std::to_string(static_cast<int>(comp->Rock)));
        outLines.push_back("GeoloFormation.lod = " + std::to_string(static_cast<int>(comp->Lod)));
        outLines.push_back("GeoloFormation.process = " + Scene::FormatFloat(comp->Process));
        outLines.push_back("GeoloFormation.weathering = " + Scene::FormatFloat(comp->Weathering));
        outLines.push_back("GeoloFormation.transport = " + Scene::FormatFloat(comp->Transport));
        outLines.push_back("GeoloFormation.strataStrength = " + Scene::FormatFloat(comp->StrataStrength));
        outLines.push_back("GeoloFormation.fractureDensity = " + Scene::FormatFloat(comp->FractureDensity));
        outLines.push_back("GeoloFormation.scaleX = " + Scene::FormatFloat(comp->ScaleX));
        outLines.push_back("GeoloFormation.scaleY = " + Scene::FormatFloat(comp->ScaleY));
        outLines.push_back("GeoloFormation.scaleZ = " + Scene::FormatFloat(comp->ScaleZ));
        outLines.push_back("GeoloFormation.gravelCount = " + std::to_string(comp->GravelCount));
        outLines.push_back("GeoloFormation.gravelSpread = " + Scene::FormatFloat(comp->GravelSpread));
        outLines.push_back(std::string("GeoloFormation.castsShadows = ") + (comp->CastsShadows ? "true" : "false"));
        outLines.push_back("GeoloFormation.revision = " + std::to_string(comp->Revision));
    }

    bool ApplyProperty(ECS::World& world, ECS::EntityHandle entity,
                       const Scene::SceneReadContext& ctx,
                       std::string_view property, std::string_view value,
                       std::string* outError) const override
    {
        Components::GeoloFormation comp{};
        if (const auto* existing = world.GetComponent<Components::GeoloFormation>(entity))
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
        else if (key == "mode")
        {
            ok = ParseInt(value, tmpInt, outError);
            if (ok) comp.Mode = static_cast<uint8_t>(std::clamp<int64_t>(tmpInt, 0, static_cast<int64_t>(GeoloMode::Count) - 1));
        }
        else if (key == "variant")
        {
            ok = ParseInt(value, tmpInt, outError);
            if (ok) comp.Variant = static_cast<uint8_t>(std::clamp<int64_t>(tmpInt, 0, 15));
        }
        else if (key == "rock")
        {
            ok = ParseInt(value, tmpInt, outError);
            if (ok) comp.Rock = static_cast<uint8_t>(std::clamp<int64_t>(tmpInt, 0, static_cast<int64_t>(Lithology::Count) - 1));
        }
        else if (key == "lod")
        {
            ok = ParseInt(value, tmpInt, outError);
            if (ok) comp.Lod = static_cast<uint8_t>(std::clamp<int64_t>(tmpInt, 0, static_cast<int64_t>(LodTier::Count) - 1));
        }
        else if (key == "process")
            ok = ParseFloat(value, comp.Process, outError);
        else if (key == "weathering")
            ok = ParseFloat(value, comp.Weathering, outError);
        else if (key == "transport")
            ok = ParseFloat(value, comp.Transport, outError);
        else if (key == "stratastrength")
            ok = ParseFloat(value, comp.StrataStrength, outError);
        else if (key == "fracturedensity")
            ok = ParseFloat(value, comp.FractureDensity, outError);
        else if (key == "scalex")
            ok = ParseFloat(value, comp.ScaleX, outError);
        else if (key == "scaley")
            ok = ParseFloat(value, comp.ScaleY, outError);
        else if (key == "scalez")
            ok = ParseFloat(value, comp.ScaleZ, outError);
        else if (key == "gravelcount")
        {
            ok = ParseInt(value, tmpInt, outError);
            if (ok) comp.GravelCount = static_cast<int32_t>(tmpInt);
        }
        else if (key == "gravelspread")
            ok = ParseFloat(value, comp.GravelSpread, outError);
        else if (key == "castsshadows")
            ok = ParseBool(value, comp.CastsShadows, outError);
        else if (key == "revision")
        {
            ok = ParseInt(value, tmpInt, outError);
            if (ok && tmpInt > 0) comp.Revision = static_cast<uint32_t>(tmpInt);
        }
        else
            return Scene::ReportUnknownField(ctx, GetComponentName(), property, outError);

        if (!ok)
            return false;
        comp.Sanitize();
        world.AddComponentImmediate(entity, comp);
        return true;
    }

    bool AddDefault(ECS::World& world, ECS::EntityHandle entity, std::string* /*outError*/) const override
    {
        world.AddComponentImmediate(entity, Components::GeoloFormation{});
        return true;
    }

    bool Remove(ECS::World& world, ECS::EntityHandle entity) const override
    {
        world.RemoveComponentImmediate<Components::GeoloFormation>(entity);
        return true;
    }
};

} // namespace

void RegisterGeoloJsSceneSchemas()
{
    ECS::ComponentRegistry::RegisterComponent<Components::GeoloFormation>("GeoloFormation");
    if (Scene::SceneSchemaRegistry::HasRegistered("GeoloFormation"))
        return;
    Scene::SceneSchemaRegistry::Register(std::make_unique<GeoloFormationSceneSchema>());
}

} // namespace GameEngine::GeoloJs
