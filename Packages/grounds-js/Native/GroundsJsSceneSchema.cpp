#include "GroundsJsSceneSchema.h"

#include "ECS/Component/ComponentRegistry.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "GroundsJsComponent.h"
#include "Scene/SceneSchemaRegistry.h"
#include "Scene/SceneValue.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::GroundsJs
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

class GroundsSurfaceSceneSchema final : public Scene::ISceneComponentSchema
{
public:
    std::string_view GetComponentName() const override { return "GroundsSurface"; }

    ECS::ComponentTypeId GetOwnedComponentType() const override
    {
        return ECS::GetComponentTypeId<Components::GroundsSurface>();
    }

    bool IsPresent(const ECS::World& world, ECS::EntityHandle entity) const override
    {
        return world.HasComponent<Components::GroundsSurface>(entity);
    }

    void Serialize(const ECS::World& world, ECS::EntityHandle entity,
                   const Scene::SceneWriteContext& /*ctx*/,
                   std::vector<std::string>& outLines) const override
    {
        const auto* comp = world.GetComponent<Components::GroundsSurface>(entity);
        if (!comp)
            return;

        outLines.push_back("GroundsSurface.seed = " + std::to_string(comp->Seed));
        outLines.push_back("GroundsSurface.surface = " + std::to_string(static_cast<int>(comp->Surface)));
        outLines.push_back("GroundsSurface.reactive = " + std::to_string(static_cast<int>(comp->Reactive)));
        outLines.push_back("GroundsSurface.quality = " + std::to_string(static_cast<int>(comp->Quality)));
        outLines.push_back(std::string("GroundsSurface.reactiveEnabled = ") + (comp->ReactiveEnabled ? "true" : "false"));
        outLines.push_back(std::string("GroundsSurface.previewFootprints = ") + (comp->PreviewFootprints ? "true" : "false"));
        outLines.push_back(std::string("GroundsSurface.previewRuts = ") + (comp->PreviewRuts ? "true" : "false"));
        outLines.push_back(std::string("GroundsSurface.castsShadows = ") + (comp->CastsShadows ? "true" : "false"));
        outLines.push_back(std::string("GroundsSurface.doubleSided = ") + (comp->DoubleSided ? "true" : "false"));
        outLines.push_back("GroundsSurface.sizeX = " + Scene::FormatFloat(comp->SizeX));
        outLines.push_back("GroundsSurface.sizeZ = " + Scene::FormatFloat(comp->SizeZ));
        outLines.push_back("GroundsSurface.resolution = " + std::to_string(comp->Resolution));
        outLines.push_back("GroundsSurface.depth = " + Scene::FormatFloat(comp->Depth));
        outLines.push_back("GroundsSurface.relief = " + Scene::FormatFloat(comp->Relief));
        outLines.push_back("GroundsSurface.wetness = " + Scene::FormatFloat(comp->Wetness));
        outLines.push_back("GroundsSurface.wear = " + Scene::FormatFloat(comp->Wear));
        outLines.push_back("GroundsSurface.snowfall = " + Scene::FormatFloat(comp->Snowfall));
        outLines.push_back("GroundsSurface.wind = " + Scene::FormatFloat(comp->Wind));
        outLines.push_back("GroundsSurface.revision = " + std::to_string(comp->Revision));
    }

    bool ApplyProperty(ECS::World& world, ECS::EntityHandle entity,
                       const Scene::SceneReadContext& ctx,
                       std::string_view property, std::string_view value,
                       std::string* outError) const override
    {
        Components::GroundsSurface comp{};
        if (const auto* existing = world.GetComponent<Components::GroundsSurface>(entity))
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
        else if (key == "surface")
        {
            ok = ParseInt(value, tmpInt, outError);
            if (ok) comp.Surface = static_cast<uint8_t>(std::clamp<int64_t>(tmpInt, 0, static_cast<int64_t>(GroundSurfaceId::Count) - 1));
        }
        else if (key == "reactive")
        {
            ok = ParseInt(value, tmpInt, outError);
            if (ok) comp.Reactive = static_cast<uint8_t>(std::clamp<int64_t>(tmpInt, 0, static_cast<int64_t>(ReactiveMaterial::Count) - 1));
        }
        else if (key == "quality")
        {
            ok = ParseInt(value, tmpInt, outError);
            if (ok) comp.Quality = static_cast<uint8_t>(std::clamp<int64_t>(tmpInt, 0, static_cast<int64_t>(QualityTier::Count) - 1));
        }
        else if (key == "reactiveenabled")
            ok = ParseBool(value, comp.ReactiveEnabled, outError);
        else if (key == "previewfootprints")
            ok = ParseBool(value, comp.PreviewFootprints, outError);
        else if (key == "previewruts")
            ok = ParseBool(value, comp.PreviewRuts, outError);
        else if (key == "castsshadows")
            ok = ParseBool(value, comp.CastsShadows, outError);
        else if (key == "doublesided")
            ok = ParseBool(value, comp.DoubleSided, outError);
        else if (key == "sizex")
            ok = ParseFloat(value, comp.SizeX, outError);
        else if (key == "sizez")
            ok = ParseFloat(value, comp.SizeZ, outError);
        else if (key == "resolution")
        {
            ok = ParseInt(value, tmpInt, outError);
            if (ok) comp.Resolution = static_cast<int32_t>(tmpInt);
        }
        else if (key == "depth")
            ok = ParseFloat(value, comp.Depth, outError);
        else if (key == "relief")
            ok = ParseFloat(value, comp.Relief, outError);
        else if (key == "wetness")
            ok = ParseFloat(value, comp.Wetness, outError);
        else if (key == "wear")
            ok = ParseFloat(value, comp.Wear, outError);
        else if (key == "snowfall")
            ok = ParseFloat(value, comp.Snowfall, outError);
        else if (key == "wind")
            ok = ParseFloat(value, comp.Wind, outError);
        else if (key == "revision")
        {
            ok = ParseInt(value, tmpInt, outError);
            if (ok && tmpInt > 0) comp.Revision = static_cast<uint32_t>(tmpInt);
        }
        else
            return Scene::ReportUnknownField(ctx, GetComponentName(), property, outError);

        if (!ok)
            return false;
        SanitizeGroundsSurfaceComponent(comp);
        world.AddComponentImmediate(entity, comp);
        return true;
    }

    bool AddDefault(ECS::World& world, ECS::EntityHandle entity, std::string* /*outError*/) const override
    {
        world.AddComponentImmediate(entity, Components::GroundsSurface{});
        return true;
    }

    bool Remove(ECS::World& world, ECS::EntityHandle entity) const override
    {
        world.RemoveComponentImmediate<Components::GroundsSurface>(entity);
        return true;
    }
};

} // namespace

void RegisterGroundsJsSceneSchemas()
{
    ECS::ComponentRegistry::RegisterComponent<Components::GroundsSurface>("GroundsSurface");
    if (Scene::SceneSchemaRegistry::HasRegistered("GroundsSurface"))
        return;
    Scene::SceneSchemaRegistry::Register(std::make_unique<GroundsSurfaceSceneSchema>());
}

} // namespace GameEngine::GroundsJs
