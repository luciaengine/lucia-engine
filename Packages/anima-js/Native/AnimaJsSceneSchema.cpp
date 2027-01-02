#include "AnimaJsSceneSchema.h"

#include "AnimaJsCatalog.h"
#include "AnimaJsComponent.h"
#include "ECS/Component/ComponentRegistry.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "Scene/SceneSchemaRegistry.h"
#include "Scene/SceneValue.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <memory>
#include <string>
#include <string_view>

namespace GameEngine::AnimaJs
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

class AnimaCreatureSceneSchema final : public Scene::ISceneComponentSchema
{
public:
    std::string_view GetComponentName() const override { return "AnimaCreature"; }

    ECS::ComponentTypeId GetOwnedComponentType() const override
    {
        return ECS::GetComponentTypeId<Components::AnimaCreature>();
    }

    bool IsPresent(const ECS::World& world, ECS::EntityHandle entity) const override
    {
        return world.HasComponent<Components::AnimaCreature>(entity);
    }

    void Serialize(const ECS::World& world, ECS::EntityHandle entity,
                   const Scene::SceneWriteContext& /*ctx*/,
                   std::vector<std::string>& outLines) const override
    {
        const auto* comp = world.GetComponent<Components::AnimaCreature>(entity);
        if (!comp)
            return;

        const SpeciesInfo& sp = GetSpeciesByIndex(comp->SpeciesIndex);
        outLines.push_back(std::string("AnimaCreature.speciesKey = \"") + sp.Key + "\"");
        outLines.push_back("AnimaCreature.speciesIndex = " + std::to_string(comp->SpeciesIndex));
        outLines.push_back("AnimaCreature.activity = " + std::to_string(static_cast<int>(comp->Activity)));
        outLines.push_back("AnimaCreature.detailLevel = " + std::to_string(static_cast<int>(comp->DetailLevel)));
        outLines.push_back("AnimaCreature.seed = " + std::to_string(comp->Seed));
        outLines.push_back("AnimaCreature.scale = " + Scene::FormatFloat(comp->Scale));
        outLines.push_back("AnimaCreature.phase = " + Scene::FormatFloat(comp->Phase));
        outLines.push_back("AnimaCreature.animationSpeed = " + Scene::FormatFloat(comp->AnimationSpeed));
        outLines.push_back("AnimaCreature.wingbeatScale = " + Scene::FormatFloat(comp->WingbeatScale));
        outLines.push_back("AnimaCreature.strideAmplitude = " + Scene::FormatFloat(comp->StrideAmplitude));
        outLines.push_back("AnimaCreature.bodyTilt = " + Scene::FormatFloat(comp->BodyTilt));
        outLines.push_back("AnimaCreature.wingSpread = " + Scene::FormatFloat(comp->WingSpread));
        outLines.push_back("AnimaCreature.tailSway = " + Scene::FormatFloat(comp->TailSway));
        outLines.push_back("AnimaCreature.gaitDuty = " + Scene::FormatFloat(comp->GaitDuty));
        outLines.push_back("AnimaCreature.colorTintR = " + Scene::FormatFloat(comp->ColorTintR));
        outLines.push_back("AnimaCreature.colorTintG = " + Scene::FormatFloat(comp->ColorTintG));
        outLines.push_back("AnimaCreature.colorTintB = " + Scene::FormatFloat(comp->ColorTintB));
        outLines.push_back("AnimaCreature.roughness = " + Scene::FormatFloat(comp->Roughness));
        outLines.push_back("AnimaCreature.metallic = " + Scene::FormatFloat(comp->Metallic));
        outLines.push_back(std::string("AnimaCreature.playing = ") + (comp->Playing ? "true" : "false"));
        outLines.push_back(std::string("AnimaCreature.castsShadows = ") + (comp->CastsShadows ? "true" : "false"));
        outLines.push_back(std::string("AnimaCreature.preferSculpted = ") + (comp->PreferSculpted ? "true" : "false"));
        outLines.push_back("AnimaCreature.revision = " + std::to_string(comp->Revision));
    }

    bool ApplyProperty(ECS::World& world, ECS::EntityHandle entity,
                       const Scene::SceneReadContext& ctx,
                       std::string_view property, std::string_view value,
                       std::string* outError) const override
    {
        Components::AnimaCreature comp{};
        if (const auto* existing = world.GetComponent<Components::AnimaCreature>(entity))
            comp = *existing;

        std::string key;
        key.reserve(property.size());
        for (unsigned char c : property)
            key.push_back(static_cast<char>(std::tolower(c)));

        bool ok = true;
        int64_t tmpInt = 0;

        if (key == "specieskey")
        {
            Scene::SceneValue v;
            if (!Scene::ParseValue(value, v, outError) || v.Kind != Scene::SceneValueKind::String)
            {
                if (outError && outError->empty()) *outError = "Expected string species key";
                return false;
            }
            const int32_t idx = FindSpeciesIndexByKey(v.StringValue);
            if (idx < 0)
            {
                if (outError) *outError = "Unknown animaJS species key: " + v.StringValue;
                return false;
            }
            comp.SpeciesIndex = static_cast<uint16_t>(idx);
        }
        else if (key == "speciesindex")
        {
            ok = ParseInt(value, tmpInt, outError);
            if (ok)
            {
                const int64_t maxIdx = static_cast<int64_t>(GetSpeciesCount() > 0u ? GetSpeciesCount() - 1u : 0u);
                comp.SpeciesIndex = static_cast<uint16_t>(std::clamp<int64_t>(tmpInt, 0, maxIdx));
            }
        }
        else if (key == "activity")
        {
            ok = ParseInt(value, tmpInt, outError);
            if (ok) comp.Activity = static_cast<uint8_t>(std::clamp<int64_t>(tmpInt, 0, static_cast<int64_t>(AnimalActivity::Count) - 1));
        }
        else if (key == "detaillevel")
        {
            ok = ParseInt(value, tmpInt, outError);
            if (ok) comp.DetailLevel = static_cast<uint8_t>(std::clamp<int64_t>(tmpInt, 0, static_cast<int64_t>(AnimalDetailLevel::Count) - 1));
        }
        else if (key == "seed")
        {
            ok = ParseInt(value, tmpInt, outError);
            if (ok) comp.Seed = static_cast<uint32_t>(std::max<int64_t>(0, tmpInt));
        }
        else if (key == "scale") ok = ParseFloat(value, comp.Scale, outError);
        else if (key == "phase") ok = ParseFloat(value, comp.Phase, outError);
        else if (key == "animationspeed") ok = ParseFloat(value, comp.AnimationSpeed, outError);
        else if (key == "wingbeatscale") ok = ParseFloat(value, comp.WingbeatScale, outError);
        else if (key == "strideamplitude") ok = ParseFloat(value, comp.StrideAmplitude, outError);
        else if (key == "bodytilt") ok = ParseFloat(value, comp.BodyTilt, outError);
        else if (key == "wingspread") ok = ParseFloat(value, comp.WingSpread, outError);
        else if (key == "tailsway") ok = ParseFloat(value, comp.TailSway, outError);
        else if (key == "gaitduty") ok = ParseFloat(value, comp.GaitDuty, outError);
        else if (key == "colortintr") ok = ParseFloat(value, comp.ColorTintR, outError);
        else if (key == "colortintg") ok = ParseFloat(value, comp.ColorTintG, outError);
        else if (key == "colortintb") ok = ParseFloat(value, comp.ColorTintB, outError);
        else if (key == "roughness") ok = ParseFloat(value, comp.Roughness, outError);
        else if (key == "metallic") ok = ParseFloat(value, comp.Metallic, outError);
        else if (key == "playing") ok = ParseBool(value, comp.Playing, outError);
        else if (key == "castsshadows") ok = ParseBool(value, comp.CastsShadows, outError);
        else if (key == "prefersculpted") ok = ParseBool(value, comp.PreferSculpted, outError);
        else if (key == "revision")
        {
            ok = ParseInt(value, tmpInt, outError);
            if (ok && tmpInt > 0) comp.Revision = static_cast<uint32_t>(tmpInt);
        }
        else
            return Scene::ReportUnknownField(ctx, GetComponentName(), property, outError);

        if (!ok)
            return false;
        SanitizeAnimaCreature(comp);
        world.AddComponentImmediate(entity, comp);
        return true;
    }

    bool AddDefault(ECS::World& world, ECS::EntityHandle entity, std::string* /*outError*/) const override
    {
        Components::AnimaCreature defaults{};
        const int32_t robinIdx = FindSpeciesIndexByKey("robin");
        if (robinIdx >= 0) defaults.SpeciesIndex = static_cast<uint16_t>(robinIdx);
        world.AddComponentImmediate(entity, defaults);
        return true;
    }

    bool Remove(ECS::World& world, ECS::EntityHandle entity) const override
    {
        world.RemoveComponentImmediate<Components::AnimaCreature>(entity);
        return true;
    }
};

} // namespace

void RegisterAnimaJsSceneSchemas()
{
    ECS::ComponentRegistry::RegisterComponent<Components::AnimaCreature>("AnimaCreature");
    if (Scene::SceneSchemaRegistry::HasRegistered("AnimaCreature"))
        return;
    Scene::SceneSchemaRegistry::Register(std::make_unique<AnimaCreatureSceneSchema>());
}

} // namespace GameEngine::AnimaJs
