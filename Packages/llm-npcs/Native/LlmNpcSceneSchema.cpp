#include "LlmNpcSceneSchema.h"

#include "ECS/Component/ComponentRegistry.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "LlmNpcComponent.h"
#include "Scene/SceneSchemaRegistry.h"
#include "Scene/SceneValue.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::LlmNpcs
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

bool ParseString(std::string_view value, std::string& out, std::string* outError)
{
    Scene::SceneValue v;
    if (!Scene::ParseValue(value, v, outError))
        return false;
    if (v.Kind == Scene::SceneValueKind::String || v.Kind == Scene::SceneValueKind::Identifier)
    {
        out = std::move(v.StringValue);
        return true;
    }
    if (outError)
        *outError = "Expected string";
    return false;
}

bool ParseFloatValue(std::string_view value, float& out, float minVal, float maxVal, std::string* outError)
{
    Scene::SceneValue v;
    if (!Scene::ParseValue(value, v, outError))
        return false;
    if (v.Kind == Scene::SceneValueKind::Float)
        return Scene::ClampFiniteFloat(static_cast<float>(v.FloatValue), out, minVal, maxVal, outError);
    if (v.Kind == Scene::SceneValueKind::Int)
        return Scene::ClampFiniteFloat(static_cast<float>(v.IntValue), out, minVal, maxVal, outError);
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

class LlmNpcSceneSchema final : public Scene::ISceneComponentSchema
{
public:
    std::string_view GetComponentName() const override { return "LlmNpc"; }

    ECS::ComponentTypeId GetOwnedComponentType() const override
    {
        return ECS::GetComponentTypeId<Components::LlmNpc>();
    }

    bool IsPresent(const ECS::World& world, ECS::EntityHandle entity) const override
    {
        return world.HasComponent<Components::LlmNpc>(entity);
    }

    void Serialize(const ECS::World& world, ECS::EntityHandle entity,
                   const Scene::SceneWriteContext& /*ctx*/,
                   std::vector<std::string>& outLines) const override
    {
        const auto* comp = world.GetComponent<Components::LlmNpc>(entity);
        if (!comp)
            return;

        outLines.push_back("LlmNpc.npcId = " +
                           Scene::FormatQuoted(ReadFixedString(comp->NpcId, sizeof(comp->NpcId))));
        outLines.push_back("LlmNpc.name = " +
                           Scene::FormatQuoted(ReadFixedString(comp->Name, sizeof(comp->Name))));
        outLines.push_back("LlmNpc.role = " +
                           Scene::FormatQuoted(ReadFixedString(comp->Role, sizeof(comp->Role))));
        outLines.push_back("LlmNpc.traits = " +
                           Scene::FormatQuoted(ReadFixedString(comp->Traits, sizeof(comp->Traits))));
        outLines.push_back("LlmNpc.homeLocation = " +
                           Scene::FormatQuoted(ReadFixedString(comp->HomeLocation, sizeof(comp->HomeLocation))));
        outLines.push_back("LlmNpc.initialEmotion = " +
                           Scene::FormatQuoted(ReadFixedString(comp->InitialEmotion, sizeof(comp->InitialEmotion))));
        outLines.push_back("LlmNpc.defaultQuery = " +
                           Scene::FormatQuoted(ReadFixedString(comp->DefaultQuery, sizeof(comp->DefaultQuery))));
        outLines.push_back("LlmNpc.recencyWeight = " + Scene::FormatFloat(comp->RecencyWeight));
        outLines.push_back("LlmNpc.importanceWeight = " + Scene::FormatFloat(comp->ImportanceWeight));
        outLines.push_back("LlmNpc.relevanceWeight = " + Scene::FormatFloat(comp->RelevanceWeight));
        outLines.push_back("LlmNpc.recencyDecayRate = " + Scene::FormatFloat(comp->RecencyDecayRate));
        outLines.push_back("LlmNpc.reflectionThreshold = " + Scene::FormatFloat(comp->ReflectionThreshold));
        outLines.push_back("LlmNpc.reflectionWindowCount = " + std::to_string(comp->ReflectionWindowCount));
        outLines.push_back("LlmNpc.reflectionImportance = " + Scene::FormatFloat(comp->ReflectionImportance));
        outLines.push_back("LlmNpc.maxSynthesizedInsights = " + std::to_string(comp->MaxSynthesizedInsights));
        outLines.push_back("LlmNpc.maxPromptTokens = " + std::to_string(comp->MaxPromptTokens));
        outLines.push_back("LlmNpc.retrievalTopK = " + std::to_string(comp->RetrievalTopK));
        outLines.push_back("LlmNpc.maxRecentTurns = " + std::to_string(comp->MaxRecentTurns));
        outLines.push_back("LlmNpc.observationImportance = " + Scene::FormatFloat(comp->ObservationImportance));
        outLines.push_back("LlmNpc.dayStartHour = " + Scene::FormatFloat(comp->DayStartHour));
        outLines.push_back(std::string("LlmNpc.autoGenerateDailyPlan = ") +
                           (comp->AutoGenerateDailyPlan ? "true" : "false"));
    }

    bool ApplyProperty(ECS::World& world, ECS::EntityHandle entity,
                       const Scene::SceneReadContext& ctx,
                       std::string_view property, std::string_view value,
                       std::string* outError) const override
    {
        Components::LlmNpc comp{};
        Scene::CopyStoredComponent(comp, world.GetComponent<Components::LlmNpc>(entity));

        std::string key;
        key.reserve(property.size());
        for (unsigned char c : property)
            key.push_back(static_cast<char>(std::tolower(c)));

        bool ok = true;
        if (key == "npcid")
        {
            std::string str;
            ok = ParseString(value, str, outError);
            if (ok) CopyFixedString(comp.NpcId, str);
        }
        else if (key == "name")
        {
            std::string str;
            ok = ParseString(value, str, outError);
            if (ok) CopyFixedString(comp.Name, str);
        }
        else if (key == "role")
        {
            std::string str;
            ok = ParseString(value, str, outError);
            if (ok) CopyFixedString(comp.Role, str);
        }
        else if (key == "traits")
        {
            std::string str;
            ok = ParseString(value, str, outError);
            if (ok) CopyFixedString(comp.Traits, str);
        }
        else if (key == "homelocation")
        {
            std::string str;
            ok = ParseString(value, str, outError);
            if (ok) CopyFixedString(comp.HomeLocation, str);
        }
        else if (key == "initialemotion")
        {
            std::string str;
            ok = ParseString(value, str, outError);
            if (ok) CopyFixedString(comp.InitialEmotion, str);
        }
        else if (key == "defaultquery")
        {
            std::string str;
            ok = ParseString(value, str, outError);
            if (ok) CopyFixedString(comp.DefaultQuery, str);
        }
        else if (key == "recencyweight")
            ok = ParseFloatValue(value, comp.RecencyWeight, 0.0f, 10.0f, outError);
        else if (key == "importanceweight")
            ok = ParseFloatValue(value, comp.ImportanceWeight, 0.0f, 10.0f, outError);
        else if (key == "relevanceweight")
            ok = ParseFloatValue(value, comp.RelevanceWeight, 0.0f, 10.0f, outError);
        else if (key == "recencydecayrate")
            ok = ParseFloatValue(value, comp.RecencyDecayRate, 0.0f, 5.0f, outError);
        else if (key == "reflectionthreshold")
            ok = ParseFloatValue(value, comp.ReflectionThreshold, 1.0f, 500.0f, outError);
        else if (key == "reflectionwindowcount")
        {
            int raw = 8;
            ok = ParseIntValue(value, raw, outError);
            if (ok) comp.ReflectionWindowCount = std::clamp(raw, 1, 64);
        }
        else if (key == "reflectionimportance")
            ok = ParseFloatValue(value, comp.ReflectionImportance, 1.0f, 10.0f, outError);
        else if (key == "maxsynthesizedinsights")
        {
            int raw = 2;
            ok = ParseIntValue(value, raw, outError);
            if (ok) comp.MaxSynthesizedInsights = std::clamp(raw, 1, 8);
        }
        else if (key == "maxprompttokens")
        {
            int raw = 320;
            ok = ParseIntValue(value, raw, outError);
            if (ok) comp.MaxPromptTokens = std::clamp(raw, 64, 8192);
        }
        else if (key == "retrievaltopk")
        {
            int raw = 4;
            ok = ParseIntValue(value, raw, outError);
            if (ok) comp.RetrievalTopK = std::clamp(raw, 1, 32);
        }
        else if (key == "maxrecentturns")
        {
            int raw = 6;
            ok = ParseIntValue(value, raw, outError);
            if (ok) comp.MaxRecentTurns = std::clamp(raw, 0, 32);
        }
        else if (key == "observationimportance")
            ok = ParseFloatValue(value, comp.ObservationImportance, 1.0f, 10.0f, outError);
        else if (key == "daystarthour")
            ok = ParseFloatValue(value, comp.DayStartHour, 0.0f, 24.0f, outError);
        else if (key == "autogeneratedailyplan")
            ok = ParseBool(value, comp.AutoGenerateDailyPlan, outError);
        else
            return Scene::ReportUnknownField(ctx, GetComponentName(), property, outError);

        if (!ok)
            return false;
        world.AddComponentImmediate(entity, comp);
        return true;
    }

    bool AddDefault(ECS::World& world, ECS::EntityHandle entity, std::string* /*outError*/) const override
    {
        world.AddComponentImmediate(entity, Components::LlmNpc{});
        return true;
    }

    bool Remove(ECS::World& world, ECS::EntityHandle entity) const override
    {
        world.RemoveComponentImmediate<Components::LlmNpc>(entity);
        return true;
    }
};

} // namespace

void RegisterLlmNpcSceneSchemas()
{
    ECS::ComponentRegistry::RegisterComponent<Components::LlmNpc>("LlmNpc");
    if (Scene::SceneSchemaRegistry::HasRegistered("LlmNpc"))
        return;
    Scene::SceneSchemaRegistry::Register(std::make_unique<LlmNpcSceneSchema>());
}

} // namespace GameEngine::LlmNpcs
