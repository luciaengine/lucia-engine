#include "GarmentClothSceneSchema.h"

#include "ECS/Component/ComponentRegistry.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "GarmentClothComponent.h"
#include "Scene/SceneSchemaRegistry.h"
#include "Scene/SceneValue.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <memory>
#include <string>
#include <string_view>

namespace GameEngine::GarmentCloth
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

class GarmentClothSceneSchema final : public Scene::ISceneComponentSchema
{
public:
    std::string_view GetComponentName() const override { return "GarmentCloth"; }

    ECS::ComponentTypeId GetOwnedComponentType() const override
    {
        return ECS::GetComponentTypeId<Components::GarmentCloth>();
    }

    bool IsPresent(const ECS::World& world, ECS::EntityHandle entity) const override
    {
        return world.HasComponent<Components::GarmentCloth>(entity);
    }

    void Serialize(const ECS::World& world,
                   ECS::EntityHandle entity,
                   const Scene::SceneWriteContext& /*ctx*/,
                   std::vector<std::string>& outLines) const override
    {
        const auto* comp = world.GetComponent<Components::GarmentCloth>(entity);
        if (!comp)
            return;

        outLines.push_back(std::string("GarmentCloth.enabled = ") + (comp->Enabled ? "true" : "false"));
        outLines.push_back("GarmentCloth.preset = " + std::to_string(static_cast<int>(comp->Preset)));
        outLines.push_back("GarmentCloth.handleCount = " + std::to_string(comp->HandleCount));
        outLines.push_back("GarmentCloth.vbdIterations = " + std::to_string(comp->VbdIterations));
        outLines.push_back("GarmentCloth.stretchStiffness = " + Scene::FormatFloat(comp->StretchStiffness));
        outLines.push_back("GarmentCloth.contactRadius = " + Scene::FormatFloat(comp->ContactRadius));
        outLines.push_back("GarmentCloth.patternMinAngleDegrees = " + Scene::FormatFloat(comp->PatternMinAngleDegrees));
        outLines.push_back("GarmentCloth.patternMaxArea = " + Scene::FormatFloat(comp->PatternMaxArea));
        outLines.push_back(std::string("GarmentCloth.includeDartSeams = ") + (comp->IncludeDartSeams ? "true" : "false"));
        outLines.push_back(std::string("GarmentCloth.enableHandProbe = ") + (comp->EnableHandProbe ? "true" : "false"));
        outLines.push_back("GarmentCloth.handProbeStrength = " + Scene::FormatFloat(comp->HandProbeStrength));
    }

    bool ApplyProperty(ECS::World& world,
                       ECS::EntityHandle entity,
                       const Scene::SceneReadContext& ctx,
                       std::string_view property,
                       std::string_view value,
                       std::string* outError) const override
    {
        Components::GarmentCloth comp{};
        Scene::CopyStoredComponent(comp, world.GetComponent<Components::GarmentCloth>(entity));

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
                comp.Preset = static_cast<Components::GarmentClothPreset>(std::clamp(raw, 0, 3));
        }
        else if (key == "handlecount")
        {
            int raw = 0;
            ok = ParseInt(value, raw, outError);
            if (ok)
                comp.HandleCount = static_cast<std::uint32_t>(std::clamp(raw, 6, 96));
        }
        else if (key == "vbditerations")
        {
            int raw = 0;
            ok = ParseInt(value, raw, outError);
            if (ok)
                comp.VbdIterations = static_cast<std::uint32_t>(std::clamp(raw, 1, 32));
        }
        else if (key == "stretchstiffness")
            ok = ParseFloat(value, comp.StretchStiffness, outError);
        else if (key == "contactradius")
            ok = ParseFloat(value, comp.ContactRadius, outError);
        else if (key == "patternminangledegrees")
            ok = ParseFloat(value, comp.PatternMinAngleDegrees, outError);
        else if (key == "patternmaxarea")
            ok = ParseFloat(value, comp.PatternMaxArea, outError);
        else if (key == "includedartseams")
            ok = ParseBool(value, comp.IncludeDartSeams, outError);
        else if (key == "enablehandprobe")
            ok = ParseBool(value, comp.EnableHandProbe, outError);
        else if (key == "handprobestrength")
            ok = ParseFloat(value, comp.HandProbeStrength, outError);
        else
            return Scene::ReportUnknownField(ctx, GetComponentName(), property, outError);

        if (!ok)
            return false;
        world.AddComponentImmediate(entity, comp);
        return true;
    }

    bool AddDefault(ECS::World& world, ECS::EntityHandle entity, std::string* /*outError*/) const override
    {
        world.AddComponentImmediate(entity, Components::GarmentCloth{});
        return true;
    }

    bool Remove(ECS::World& world, ECS::EntityHandle entity) const override
    {
        world.RemoveComponentImmediate<Components::GarmentCloth>(entity);
        return true;
    }
};

} // namespace

void RegisterGarmentClothSceneSchemas()
{
    ECS::ComponentRegistry::RegisterComponent<Components::GarmentCloth>("GarmentCloth");
    if (Scene::SceneSchemaRegistry::HasRegistered("GarmentCloth"))
        return;
    Scene::SceneSchemaRegistry::Register(std::make_unique<GarmentClothSceneSchema>());
}

} // namespace GameEngine::GarmentCloth
