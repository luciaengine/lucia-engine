#include "WeedsSceneSchema.h"

#include "ECS/Component/ComponentRegistry.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "Scene/SceneSchemaRegistry.h"
#include "Scene/SceneValue.h"
#include "WeedsComponent.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <memory>
#include <string>
#include <string_view>

namespace GameEngine::WeedsJs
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

class WeedsFieldSceneSchema final : public Scene::ISceneComponentSchema
{
public:
    std::string_view GetComponentName() const override { return "WeedsField"; }

    ECS::ComponentTypeId GetOwnedComponentType() const override
    {
        return ECS::GetComponentTypeId<Components::WeedsField>();
    }

    bool IsPresent(const ECS::World& world, ECS::EntityHandle entity) const override
    {
        return world.HasComponent<Components::WeedsField>(entity);
    }

    void Serialize(const ECS::World& world,
                   ECS::EntityHandle entity,
                   const Scene::SceneWriteContext& /*ctx*/,
                   std::vector<std::string>& outLines) const override
    {
        const auto* c = world.GetComponent<Components::WeedsField>(entity);
        if (!c)
            return;

        outLines.push_back("WeedsField.seed = " + std::to_string(c->Seed));
        outLines.push_back("WeedsField.mode = " + std::to_string(static_cast<int>(c->Mode)));
        outLines.push_back("WeedsField.grassStyle = " + std::to_string(static_cast<int>(c->GrassStyle)));
        outLines.push_back("WeedsField.training = " + std::to_string(static_cast<int>(c->Training)));
        outLines.push_back("WeedsField.season = " + std::to_string(static_cast<int>(c->Season)));
        outLines.push_back("WeedsField.cultivation = " + std::to_string(static_cast<int>(c->Cultivation)));
        outLines.push_back("WeedsField.surfaceKind = " + std::to_string(static_cast<int>(c->SurfaceKind)));
        outLines.push_back("WeedsField.speciesIndex = " + std::to_string(c->SpeciesIndex));
        outLines.push_back("WeedsField.maxInstances = " + std::to_string(c->MaxInstances));
        outLines.push_back("WeedsField.extent = " + Scene::FormatFloat(c->Extent));
        outLines.push_back("WeedsField.rowSpacing = " + Scene::FormatFloat(c->RowSpacing));
        outLines.push_back("WeedsField.spacing = " + Scene::FormatFloat(c->Spacing));
        outLines.push_back("WeedsField.heightScale = " + Scene::FormatFloat(c->HeightScale));
        outLines.push_back("WeedsField.jitter = " + Scene::FormatFloat(c->Jitter));
        outLines.push_back("WeedsField.growth = " + Scene::FormatFloat(c->Growth));
        outLines.push_back("WeedsField.maturity = " + Scene::FormatFloat(c->Maturity));
        outLines.push_back("WeedsField.wetness = " + Scene::FormatFloat(c->Wetness));
        outLines.push_back("WeedsField.drought = " + Scene::FormatFloat(c->Drought));
        outLines.push_back("WeedsField.cutHeight = " + Scene::FormatFloat(c->CutHeight));
        outLines.push_back("WeedsField.clumping = " + Scene::FormatFloat(c->Clumping));
        outLines.push_back("WeedsField.flowerDensity = " + Scene::FormatFloat(c->FlowerDensity));
        outLines.push_back("WeedsField.windX = " + Scene::FormatFloat(c->WindX));
        outLines.push_back("WeedsField.windZ = " + Scene::FormatFloat(c->WindZ));
        outLines.push_back("WeedsField.gustStrength = " + Scene::FormatFloat(c->GustStrength));
        outLines.push_back("WeedsField.windTime = " + Scene::FormatFloat(c->WindTime));
        outLines.push_back(std::string("WeedsField.castsShadows = ") + (c->CastsShadows ? "true" : "false"));
        outLines.push_back("WeedsField.revision = " + std::to_string(c->Revision));
    }

    bool ApplyProperty(ECS::World& world,
                       ECS::EntityHandle entity,
                       const Scene::SceneReadContext& ctx,
                       std::string_view property,
                       std::string_view value,
                       std::string* outError) const override
    {
        Components::WeedsField comp{};
        if (const auto* existing = world.GetComponent<Components::WeedsField>(entity))
            comp = *existing;

        std::string key;
        key.reserve(property.size());
        for (unsigned char ch : property)
            key.push_back(static_cast<char>(std::tolower(ch)));

        bool ok = true;
        int64_t tmpInt = 0;
        bool tmpBool = false;

        if (key == "seed")
        {
            ok = ParseInt(value, tmpInt, outError);
            if (ok) comp.Seed = static_cast<uint32_t>(std::max<int64_t>(0, tmpInt));
        }
        else if (key == "mode")
        {
            ok = ParseInt(value, tmpInt, outError);
            if (ok) comp.Mode = static_cast<uint8_t>(std::clamp<int64_t>(tmpInt, 0, static_cast<int64_t>(FieldMode::Count) - 1));
        }
        else if (key == "grassstyle")
        {
            ok = ParseInt(value, tmpInt, outError);
            if (ok) comp.GrassStyle = static_cast<uint8_t>(std::clamp<int64_t>(tmpInt, 0, static_cast<int64_t>(GrassStyle::Count) - 1));
        }
        else if (key == "training")
        {
            ok = ParseInt(value, tmpInt, outError);
            if (ok) comp.Training = static_cast<uint8_t>(std::clamp<int64_t>(tmpInt, 0, static_cast<int64_t>(VineyardTraining::Count) - 1));
        }
        else if (key == "season")
        {
            ok = ParseInt(value, tmpInt, outError);
            if (ok) comp.Season = static_cast<uint8_t>(std::clamp<int64_t>(tmpInt, 0, static_cast<int64_t>(Season::Count) - 1));
        }
        else if (key == "cultivation")
        {
            ok = ParseInt(value, tmpInt, outError);
            if (ok) comp.Cultivation = static_cast<uint8_t>(std::clamp<int64_t>(tmpInt, 0, static_cast<int64_t>(CultivationStyle::Count) - 1));
        }
        else if (key == "surfacekind")
        {
            ok = ParseInt(value, tmpInt, outError);
            if (ok) comp.SurfaceKind = static_cast<uint8_t>(std::clamp<int64_t>(tmpInt, 0, static_cast<int64_t>(SurfaceKind::Count) - 1));
        }
        else if (key == "speciesindex")
        {
            ok = ParseInt(value, tmpInt, outError);
            if (ok) comp.SpeciesIndex = static_cast<int32_t>(tmpInt);
        }
        else if (key == "maxinstances")
        {
            ok = ParseInt(value, tmpInt, outError);
            if (ok) comp.MaxInstances = static_cast<int32_t>(tmpInt);
        }
        else if (key == "extent")
            ok = ParseFloat(value, comp.Extent, outError);
        else if (key == "rowspacing")
            ok = ParseFloat(value, comp.RowSpacing, outError);
        else if (key == "spacing")
            ok = ParseFloat(value, comp.Spacing, outError);
        else if (key == "heightscale")
            ok = ParseFloat(value, comp.HeightScale, outError);
        else if (key == "jitter")
            ok = ParseFloat(value, comp.Jitter, outError);
        else if (key == "growth")
            ok = ParseFloat(value, comp.Growth, outError);
        else if (key == "maturity")
            ok = ParseFloat(value, comp.Maturity, outError);
        else if (key == "wetness")
            ok = ParseFloat(value, comp.Wetness, outError);
        else if (key == "drought")
            ok = ParseFloat(value, comp.Drought, outError);
        else if (key == "cutheight")
            ok = ParseFloat(value, comp.CutHeight, outError);
        else if (key == "clumping")
            ok = ParseFloat(value, comp.Clumping, outError);
        else if (key == "flowerdensity")
            ok = ParseFloat(value, comp.FlowerDensity, outError);
        else if (key == "windx")
            ok = ParseFloat(value, comp.WindX, outError);
        else if (key == "windz")
            ok = ParseFloat(value, comp.WindZ, outError);
        else if (key == "guststrength")
            ok = ParseFloat(value, comp.GustStrength, outError);
        else if (key == "windtime")
            ok = ParseFloat(value, comp.WindTime, outError);
        else if (key == "castsshadows")
        {
            ok = ParseBool(value, tmpBool, outError);
            if (ok) comp.CastsShadows = tmpBool ? 1u : 0u;
        }
        else if (key == "revision")
        {
            ok = ParseInt(value, tmpInt, outError);
            if (ok && tmpInt > 0) comp.Revision = static_cast<uint32_t>(tmpInt);
        }
        else
            return Scene::ReportUnknownField(ctx, GetComponentName(), property, outError);

        if (!ok)
            return false;
        SanitizeWeedsField(comp);
        world.AddComponentImmediate(entity, comp);
        return true;
    }

    bool AddDefault(ECS::World& world, ECS::EntityHandle entity, std::string* /*outError*/) const override
    {
        world.AddComponentImmediate(entity, Components::WeedsField{});
        return true;
    }

    bool Remove(ECS::World& world, ECS::EntityHandle entity) const override
    {
        world.RemoveComponentImmediate<Components::WeedsField>(entity);
        return true;
    }
};

} // namespace

void RegisterWeedsSceneSchemas()
{
    ECS::ComponentRegistry::RegisterComponent<Components::WeedsField>("WeedsField");
    if (Scene::SceneSchemaRegistry::HasRegistered("WeedsField"))
        return;
    Scene::SceneSchemaRegistry::Register(std::make_unique<WeedsFieldSceneSchema>());
}

} // namespace GameEngine::WeedsJs
