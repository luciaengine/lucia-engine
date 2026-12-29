#include "KonstruktSceneSchema.h"

#include "ECS/Component/ComponentRegistry.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "KonstruktCatalog.h"
#include "KonstruktComponent.h"
#include "Scene/SceneSchemaRegistry.h"
#include "Scene/SceneValue.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <memory>
#include <string>
#include <string_view>

namespace GameEngine::KonstruktJs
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

class KonstruktSceneSchema final : public Scene::ISceneComponentSchema
{
public:
    std::string_view GetComponentName() const override { return "KonstruktStructure"; }

    ECS::ComponentTypeId GetOwnedComponentType() const override
    {
        return ECS::GetComponentTypeId<Components::KonstruktStructure>();
    }

    bool IsPresent(const ECS::World& world, ECS::EntityHandle entity) const override
    {
        return world.HasComponent<Components::KonstruktStructure>(entity);
    }

    void Serialize(const ECS::World& world, ECS::EntityHandle entity,
                   const Scene::SceneWriteContext& /*ctx*/,
                   std::vector<std::string>& outLines) const override
    {
        const auto* comp = world.GetComponent<Components::KonstruktStructure>(entity);
        if (!comp)
            return;

        const StructurePreset& preset = GetPreset(static_cast<StructureKind>(comp->Kind));
        outLines.push_back("KonstruktStructure.seed = " + std::to_string(comp->Seed));
        outLines.push_back("KonstruktStructure.kind = " + std::string(preset.Key));
        outLines.push_back("KonstruktStructure.detail = " + std::to_string(static_cast<int>(comp->Detail)));
        outLines.push_back(std::string("KonstruktStructure.hasGate = ") + (comp->HasGate ? "true" : "false"));
        outLines.push_back(std::string("KonstruktStructure.castsShadows = ") + (comp->CastsShadows ? "true" : "false"));
        outLines.push_back("KonstruktStructure.length = " + Scene::FormatFloat(comp->Length));
        outLines.push_back("KonstruktStructure.width = " + Scene::FormatFloat(comp->Width));
        outLines.push_back("KonstruktStructure.height = " + Scene::FormatFloat(comp->Height));
        outLines.push_back("KonstruktStructure.baySpacing = " + Scene::FormatFloat(comp->BaySpacing));
        outLines.push_back("KonstruktStructure.curveAmplitude = " + Scene::FormatFloat(comp->CurveAmplitude));
        outLines.push_back("KonstruktStructure.slopeX = " + Scene::FormatFloat(comp->SlopeX));
        outLines.push_back("KonstruktStructure.slopeZ = " + Scene::FormatFloat(comp->SlopeZ));
        outLines.push_back("KonstruktStructure.deckRise = " + Scene::FormatFloat(comp->DeckRise));
        outLines.push_back("KonstruktStructure.waterLevel = " + Scene::FormatFloat(comp->WaterLevel));
        outLines.push_back("KonstruktStructure.freeboard = " + Scene::FormatFloat(comp->Freeboard));
        outLines.push_back("KonstruktStructure.archRise = " + Scene::FormatFloat(comp->ArchRise));
        outLines.push_back("KonstruktStructure.railRows = " + std::to_string(comp->RailRows));
        outLines.push_back("KonstruktStructure.revision = " + std::to_string(comp->Revision));
    }

    bool ApplyProperty(ECS::World& world, ECS::EntityHandle entity,
                       const Scene::SceneReadContext& ctx,
                       std::string_view property, std::string_view value,
                       std::string* outError) const override
    {
        Components::KonstruktStructure comp{};
        if (const auto* existing = world.GetComponent<Components::KonstruktStructure>(entity))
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
        else if (key == "kind")
        {
            if (const StructurePreset* preset = FindPresetByKey(value))
            {
                comp.Kind = static_cast<uint8_t>(preset->Kind);
            }
            else
            {
                ok = ParseInt(value, tmpInt, outError);
                if (ok)
                    comp.Kind = static_cast<uint8_t>(std::clamp<int64_t>(tmpInt, 0, static_cast<int64_t>(StructureKind::Count) - 1));
            }
        }
        else if (key == "detail")
        {
            ok = ParseInt(value, tmpInt, outError);
            if (ok) comp.Detail = static_cast<uint8_t>(std::clamp<int64_t>(tmpInt, 0, 1));
        }
        else if (key == "hasgate")
            ok = ParseBool(value, comp.HasGate, outError);
        else if (key == "castsshadows")
            ok = ParseBool(value, comp.CastsShadows, outError);
        else if (key == "length")
            ok = ParseFloat(value, comp.Length, outError);
        else if (key == "width")
            ok = ParseFloat(value, comp.Width, outError);
        else if (key == "height")
            ok = ParseFloat(value, comp.Height, outError);
        else if (key == "bayspacing")
            ok = ParseFloat(value, comp.BaySpacing, outError);
        else if (key == "curveamplitude")
            ok = ParseFloat(value, comp.CurveAmplitude, outError);
        else if (key == "slopex")
            ok = ParseFloat(value, comp.SlopeX, outError);
        else if (key == "slopez")
            ok = ParseFloat(value, comp.SlopeZ, outError);
        else if (key == "deckrise")
            ok = ParseFloat(value, comp.DeckRise, outError);
        else if (key == "waterlevel")
            ok = ParseFloat(value, comp.WaterLevel, outError);
        else if (key == "freeboard")
            ok = ParseFloat(value, comp.Freeboard, outError);
        else if (key == "archrise")
            ok = ParseFloat(value, comp.ArchRise, outError);
        else if (key == "railrows")
        {
            ok = ParseInt(value, tmpInt, outError);
            if (ok) comp.RailRows = static_cast<int32_t>(tmpInt);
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
        SanitizeKonstruktComponent(comp);
        world.AddComponentImmediate(entity, comp);
        return true;
    }

    bool AddDefault(ECS::World& world, ECS::EntityHandle entity, std::string* /*outError*/) const override
    {
        world.AddComponentImmediate(entity, Components::KonstruktStructure{});
        return true;
    }

    bool Remove(ECS::World& world, ECS::EntityHandle entity) const override
    {
        world.RemoveComponentImmediate<Components::KonstruktStructure>(entity);
        return true;
    }
};

} // namespace

void RegisterKonstruktSceneSchemas()
{
    ECS::ComponentRegistry::RegisterComponent<Components::KonstruktStructure>("KonstruktStructure");
    if (Scene::SceneSchemaRegistry::HasRegistered("KonstruktStructure"))
        return;
    Scene::SceneSchemaRegistry::Register(std::make_unique<KonstruktSceneSchema>());
}

} // namespace GameEngine::KonstruktJs
