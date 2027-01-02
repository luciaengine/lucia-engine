#include "TreadmarksSceneSchema.h"
#include "TreadmarksComponent.h"

#include "ECS/Component/ComponentRegistry.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "Scene/SceneSchemaRegistry.h"
#include "Scene/SceneValue.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::Treadmarks
{
namespace
{

std::string ToLowerAscii(std::string_view s)
{
    std::string out(s);
    std::transform(out.begin(), out.end(), out.begin(),
                   [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    return out;
}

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

class TreadmarksSceneSchema final : public Scene::ISceneComponentSchema
{
  public:
    std::string_view GetComponentName() const override { return "TreadmarksSurface"; }

    ECS::ComponentTypeId GetOwnedComponentType() const override
    {
        return ECS::GetComponentTypeId<Components::TreadmarksSurface>();
    }

    bool IsPresent(const ECS::World& world, ECS::EntityHandle entity) const override
    {
        return world.HasComponent<Components::TreadmarksSurface>(entity);
    }

    void Serialize(const ECS::World& world,
                   ECS::EntityHandle entity,
                   const Scene::SceneWriteContext& /*ctx*/,
                   std::vector<std::string>& outLines) const override
    {
        const auto* c = world.GetComponent<Components::TreadmarksSurface>(entity);
        if (!c)
            return;
        outLines.push_back("TreadmarksSurface.kind = " + std::to_string(static_cast<int>(c->Kind)));
        outLines.push_back("TreadmarksSurface.resolution = " + std::to_string(c->Resolution));
        outLines.push_back("TreadmarksSurface.levels = " + std::to_string(c->Levels));
        outLines.push_back("TreadmarksSurface.cellSize = " + Scene::FormatFloat(c->CellSize));
        outLines.push_back("TreadmarksSurface.maxSink = " + Scene::FormatFloat(c->MaxSink));
        outLines.push_back("TreadmarksSurface.wetness = " + Scene::FormatFloat(c->Wetness));
        outLines.push_back("TreadmarksSurface.snowCohesion = " + Scene::FormatFloat(c->SnowCohesion));
        outLines.push_back("TreadmarksSurface.weatherRefillRate = " + Scene::FormatFloat(c->WeatherRefillRate));
        outLines.push_back("TreadmarksSurface.emitAudioEvents = " + std::string(c->EmitAudioEvents ? "true" : "false"));
        outLines.push_back("TreadmarksSurface.castsShadows = " + std::string(c->CastsShadows ? "true" : "false"));
    }

    bool ApplyProperty(ECS::World& world,
                       ECS::EntityHandle entity,
                       const Scene::SceneReadContext& ctx,
                       std::string_view property,
                       std::string_view value,
                       std::string* outError) const override
    {
        Components::TreadmarksSurface c = world.HasComponent<Components::TreadmarksSurface>(entity)
                                              ? *world.GetComponent<Components::TreadmarksSurface>(entity)
                                              : Components::TreadmarksSurface{};
        const std::string key = ToLowerAscii(property);
        bool ok = true;
        int intVal = 0;
        if (key == "kind")
        {
            ok = ParseInt(value, intVal, outError);
            if (ok)
                c.Kind = static_cast<SurfaceKind>(std::clamp(intVal, 0, 5));
        }
        else if (key == "resolution")
        {
            ok = ParseInt(value, intVal, outError);
            if (ok)
                c.Resolution = static_cast<std::uint32_t>(std::max(8, intVal));
        }
        else if (key == "levels")
        {
            ok = ParseInt(value, intVal, outError);
            if (ok)
                c.Levels = static_cast<std::uint32_t>(std::clamp(intVal, 1, 8));
        }
        else if (key == "cellsize")
        {
            ok = ParseFloat(value, c.CellSize, outError);
        }
        else if (key == "maxsink")
        {
            ok = ParseFloat(value, c.MaxSink, outError);
        }
        else if (key == "wetness")
        {
            ok = ParseFloat(value, c.Wetness, outError);
        }
        else if (key == "snowcohesion")
        {
            ok = ParseFloat(value, c.SnowCohesion, outError);
        }
        else if (key == "weatherrefillrate")
        {
            ok = ParseFloat(value, c.WeatherRefillRate, outError);
        }
        else if (key == "emitaudioevents")
        {
            ok = ParseBool(value, c.EmitAudioEvents, outError);
        }
        else if (key == "castsshadows")
        {
            ok = ParseBool(value, c.CastsShadows, outError);
        }
        else
        {
            return Scene::ReportUnknownField(ctx, GetComponentName(), property, outError);
        }

        if (!ok)
            return false;
        world.AddComponentImmediate(entity, c);
        return true;
    }

    bool AddDefault(ECS::World& world, ECS::EntityHandle entity, std::string* /*outError*/) const override
    {
        world.AddComponentImmediate(entity, Components::TreadmarksSurface{});
        return true;
    }

    bool Remove(ECS::World& world, ECS::EntityHandle entity) const override
    {
        world.RemoveComponentImmediate<Components::TreadmarksSurface>(entity);
        return true;
    }
};

} // namespace

void RegisterTreadmarksSceneSchema()
{
    ECS::ComponentRegistry::RegisterComponent<Components::TreadmarksSurface>("TreadmarksSurface");
    if (Scene::SceneSchemaRegistry::HasRegistered("TreadmarksSurface"))
        return;
    Scene::SceneSchemaRegistry::Register(std::make_unique<TreadmarksSceneSchema>());
}

} // namespace GameEngine::Treadmarks
