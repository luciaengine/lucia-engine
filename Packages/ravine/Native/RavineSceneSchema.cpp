#include "RavineSceneSchema.h"

#include "RavineComponent.h"

#include "ECS/Component/ComponentRegistry.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "Scene/SceneSchemaRegistry.h"
#include "Scene/SceneValue.h"

#include <algorithm>
#include <cctype>
#include <memory>
#include <string>
#include <string_view>

namespace GameEngine::Ravine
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
        return Scene::ClampFiniteFloat(static_cast<float>(v.FloatValue), out, -1.0e6f, 1.0e6f, outError);
    if (v.Kind == Scene::SceneValueKind::Int)
    {
        out = static_cast<float>(v.IntValue);
        return true;
    }
    if (outError)
        *outError = "Expected number";
    return false;
}

class RavineGorgeSceneSchema final : public Scene::ISceneComponentSchema
{
public:
    std::string_view GetComponentName() const override { return "RavineGorge"; }

    ECS::ComponentTypeId GetOwnedComponentType() const override
    {
        return ECS::GetComponentTypeId<Components::RavineGorge>();
    }

    bool IsPresent(const ECS::World& world, ECS::EntityHandle entity) const override
    {
        return world.HasComponent<Components::RavineGorge>(entity);
    }

    void Serialize(const ECS::World& world,
                   ECS::EntityHandle entity,
                   const Scene::SceneWriteContext& /*ctx*/,
                   std::vector<std::string>& outLines) const override
    {
        const auto* c = world.GetComponent<Components::RavineGorge>(entity);
        if (!c)
            return;

        auto pushBool = [&](const char* k, bool v) {
            outLines.push_back(std::string("RavineGorge.") + k + " = " + (v ? "true" : "false"));
        };
        auto pushFloat = [&](const char* k, float v) {
            outLines.push_back(std::string("RavineGorge.") + k + " = " + std::to_string(v));
        };

        pushBool("enabled", c->Enabled);
        pushBool("renderInSceneView", c->RenderInSceneView);
        pushBool("paused", c->Paused);
        pushBool("includeSky", c->IncludeSky);
        pushBool("upstreamFilmicLook", c->UpstreamFilmicLook);
        pushFloat("resolutionScale", c->ResolutionScale);
        pushFloat("playbackSpeed", c->PlaybackSpeed);
        pushFloat("exposureScale", c->ExposureScale);
    }

    bool ApplyProperty(ECS::World& world,
                       ECS::EntityHandle entity,
                       const Scene::SceneReadContext& ctx,
                       std::string_view property,
                       std::string_view value,
                       std::string* outError) const override
    {
        Components::RavineGorge comp{};
        if (const auto* existing = world.GetComponent<Components::RavineGorge>(entity))
            comp = *existing;

        std::string key;
        key.reserve(property.size());
        for (char ch : property)
            key.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));

        bool ok = true;
        if (key == "enabled")
            ok = ParseBool(value, comp.Enabled, outError);
        else if (key == "renderinsceneview")
            ok = ParseBool(value, comp.RenderInSceneView, outError);
        else if (key == "paused")
            ok = ParseBool(value, comp.Paused, outError);
        else if (key == "includesky")
            ok = ParseBool(value, comp.IncludeSky, outError);
        else if (key == "upstreamfilmiclook")
            ok = ParseBool(value, comp.UpstreamFilmicLook, outError);
        else if (key == "resolutionscale")
        {
            float v = comp.ResolutionScale;
            ok = ParseFloat(value, v, outError);
            if (ok)
                comp.ResolutionScale = std::clamp(v, 0.25f, 1.0f);
        }
        else if (key == "playbackspeed")
        {
            float v = comp.PlaybackSpeed;
            ok = ParseFloat(value, v, outError);
            if (ok)
                comp.PlaybackSpeed = std::clamp(v, 0.0f, 4.0f);
        }
        else if (key == "exposurescale")
        {
            float v = comp.ExposureScale;
            ok = ParseFloat(value, v, outError);
            if (ok)
                comp.ExposureScale = std::clamp(v, 0.1f, 4.0f);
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
        world.AddComponentImmediate(entity, Components::RavineGorge{});
        return true;
    }

    bool Remove(ECS::World& world, ECS::EntityHandle entity) const override
    {
        world.RemoveComponentImmediate<Components::RavineGorge>(entity);
        return true;
    }
};

} // namespace

void RegisterRavineSceneSchemas()
{
    ECS::ComponentRegistry::RegisterComponent<Components::RavineGorge>("RavineGorge");
    if (Scene::SceneSchemaRegistry::HasRegistered("RavineGorge"))
        return;
    Scene::SceneSchemaRegistry::Register(std::make_unique<RavineGorgeSceneSchema>());
}

} // namespace GameEngine::Ravine
