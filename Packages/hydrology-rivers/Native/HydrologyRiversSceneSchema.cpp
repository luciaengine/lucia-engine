#include "HydrologyRiversSceneSchema.h"

#include "ECS/Component/ComponentRegistry.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "HydrologyRiversComponent.h"
#include "Scene/SceneSchemaRegistry.h"
#include "Scene/SceneValue.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <memory>
#include <string>
#include <string_view>

namespace GameEngine::HydrologyRivers
{
namespace
{

bool ParseFloatValue(std::string_view value, float& out, std::string* outError)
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
    if (outError)
        *outError = "Expected number";
    return false;
}

bool ParseIntValue(std::string_view value, int& out, std::string* outError)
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

class HydrologyRiverSceneSchema final : public Scene::ISceneComponentSchema
{
public:
    std::string_view GetComponentName() const override { return "HydrologyRiver"; }

    ECS::ComponentTypeId GetOwnedComponentType() const override
    {
        return ECS::GetComponentTypeId<Components::HydrologyRiver>();
    }

    bool IsPresent(const ECS::World& world, ECS::EntityHandle entity) const override
    {
        return world.HasComponent<Components::HydrologyRiver>(entity);
    }

    void Serialize(const ECS::World& world, ECS::EntityHandle entity,
                   const Scene::SceneWriteContext& /*ctx*/,
                   std::vector<std::string>& outLines) const override
    {
        const auto* comp = world.GetComponent<Components::HydrologyRiver>(entity);
        if (!comp)
            return;

        outLines.push_back("HydrologyRiver.preset = " + std::to_string(static_cast<int>(comp->Preset)));
        outLines.push_back("HydrologyRiver.profile = " + std::to_string(static_cast<int>(comp->Profile)));
        outLines.push_back("HydrologyRiver.annualRunoff = " + Scene::FormatFloat(comp->AnnualRunoff));
        outLines.push_back("HydrologyRiver.annualEvaporation = " + Scene::FormatFloat(comp->AnnualEvaporation));
        outLines.push_back("HydrologyRiver.streamThresholdArea = " + Scene::FormatFloat(comp->StreamThresholdArea));
        outLines.push_back("HydrologyRiver.meanderIterations = " + std::to_string(comp->MeanderIterations));
        outLines.push_back("HydrologyRiver.carveDepth = " + Scene::FormatFloat(comp->CarveDepth));
    }

    bool ApplyProperty(ECS::World& world, ECS::EntityHandle entity,
                       const Scene::SceneReadContext& ctx,
                       std::string_view property, std::string_view value,
                       std::string* outError) const override
    {
        Components::HydrologyRiver comp{};
        Scene::CopyStoredComponent(comp, world.GetComponent<Components::HydrologyRiver>(entity));

        std::string key;
        key.reserve(property.size());
        for (unsigned char c : property)
            key.push_back(static_cast<char>(std::tolower(c)));

        bool ok = true;
        if (key == "preset")
        {
            int raw = 0;
            ok = ParseIntValue(value, raw, outError);
            if (ok)
                comp.Preset = static_cast<BasinPreset>(std::clamp(raw, 0, 2));
        }
        else if (key == "profile")
        {
            int raw = 0;
            ok = ParseIntValue(value, raw, outError);
            if (ok)
                comp.Profile = static_cast<ValleyProfile>(std::clamp(raw, 0, 2));
        }
        else if (key == "annualrunoff")
            ok = ParseFloatValue(value, comp.AnnualRunoff, outError);
        else if (key == "annualevaporation")
            ok = ParseFloatValue(value, comp.AnnualEvaporation, outError);
        else if (key == "streamthresholdarea")
            ok = ParseFloatValue(value, comp.StreamThresholdArea, outError);
        else if (key == "meanderiterations")
        {
            int raw = 0;
            ok = ParseIntValue(value, raw, outError);
            if (ok)
                comp.MeanderIterations = static_cast<std::uint32_t>(std::clamp(raw, 0, 30));
        }
        else if (key == "carvedepth")
            ok = ParseFloatValue(value, comp.CarveDepth, outError);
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
        world.AddComponentImmediate(entity, Components::HydrologyRiver{});
        return true;
    }

    bool Remove(ECS::World& world, ECS::EntityHandle entity) const override
    {
        world.RemoveComponentImmediate<Components::HydrologyRiver>(entity);
        return true;
    }
};

} // namespace

void RegisterHydrologyRiversSceneSchemas()
{
    ECS::ComponentRegistry::RegisterComponent<Components::HydrologyRiver>("HydrologyRiver");
    if (Scene::SceneSchemaRegistry::HasRegistered("HydrologyRiver"))
        return;
    Scene::SceneSchemaRegistry::Register(std::make_unique<HydrologyRiverSceneSchema>());
}

} // namespace GameEngine::HydrologyRivers
