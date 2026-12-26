#include "GameplayAbilitiesSceneSchema.h"

#include "ECS/Component/ComponentRegistry.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "GameplayAbilitiesComponent.h"
#include "Scene/SceneSchemaRegistry.h"
#include "Scene/SceneValue.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::GameplayAbilities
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

template <std::size_t N>
void CopyFixedString(char (&dst)[N], std::string_view src)
{
    const std::size_t len = std::min(src.size(), N - 1u);
    std::memset(dst, 0, N);
    if (len > 0u)
        std::memcpy(dst, src.data(), len);
}

std::string ToLowerCopy(std::string_view text)
{
    std::string out;
    out.reserve(text.size());
    for (unsigned char c : text)
        out.push_back(static_cast<char>(std::tolower(c)));
    return out;
}

class GameplayAbilitiesSceneSchema final : public Scene::ISceneComponentSchema
{
public:
    std::string_view GetComponentName() const override { return "GameplayAbilities"; }

    ECS::ComponentTypeId GetOwnedComponentType() const override
    {
        return ECS::GetComponentTypeId<Components::GameplayAbilities>();
    }

    bool IsPresent(const ECS::World& world, ECS::EntityHandle entity) const override
    {
        return world.HasComponent<Components::GameplayAbilities>(entity);
    }

    void Serialize(const ECS::World& world,
                   ECS::EntityHandle entity,
                   const Scene::SceneWriteContext& /*ctx*/,
                   std::vector<std::string>& outLines) const override
    {
        const auto* comp = world.GetComponent<Components::GameplayAbilities>(entity);
        if (!comp)
            return;

        outLines.push_back("GameplayAbilities.preset = " + std::to_string(static_cast<int>(comp->Preset)));
        outLines.push_back("GameplayAbilities.graphFloatConversionMode = " +
                           std::to_string(static_cast<int>(comp->GraphFloatConversionMode)));
        outLines.push_back(std::string("GameplayAbilities.autoExecuteSampleGraph = ") +
                           (comp->AutoExecuteSampleGraph ? "true" : "false"));
        outLines.push_back("GameplayAbilities.maxHealthOverride = " + Scene::FormatFloat(comp->MaxHealthOverride));
        outLines.push_back("GameplayAbilities.maxManaOverride = " + Scene::FormatFloat(comp->MaxManaOverride));
        outLines.push_back("GameplayAbilities.maxStaminaOverride = " + Scene::FormatFloat(comp->MaxStaminaOverride));
        outLines.push_back("GameplayAbilities.baseArmorOverride = " + Scene::FormatFloat(comp->BaseArmorOverride));
        outLines.push_back("GameplayAbilities.initialTags = " + Scene::FormatQuoted(comp->InitialTags));
        outLines.push_back("GameplayAbilities.abilityLoadoutId = " + Scene::FormatQuoted(comp->AbilityLoadoutId));
    }

    bool ApplyProperty(ECS::World& world,
                       ECS::EntityHandle entity,
                       const Scene::SceneReadContext& ctx,
                       std::string_view property,
                       std::string_view value,
                       std::string* outError) const override
    {
        Components::GameplayAbilities comp{};
        Scene::CopyStoredComponent(comp, world.GetComponent<Components::GameplayAbilities>(entity));

        const std::string key = ToLowerCopy(property);
        bool ok = true;

        if (key == "preset")
        {
            int raw = 0;
            std::string name;
            if (ParseInt(value, raw, nullptr))
            {
                comp.Preset = static_cast<Components::GameplayAbilitiesPreset>(std::clamp(raw, 0, 2));
            }
            else if (ParseString(value, name, outError))
            {
                const std::string lower = ToLowerCopy(name);
                if (lower == "vanguard")
                    comp.Preset = Components::GameplayAbilitiesPreset::Vanguard;
                else if (lower == "ranger")
                    comp.Preset = Components::GameplayAbilitiesPreset::Ranger;
                else
                    comp.Preset = Components::GameplayAbilitiesPreset::Arcanist;
            }
            else
            {
                ok = false;
            }
        }
        else if (key == "graphfloatconversionmode")
        {
            int raw = 0;
            std::string name;
            if (ParseInt(value, raw, nullptr))
            {
                comp.GraphFloatConversionMode =
                    static_cast<Components::GameplayAbilitiesFloatToIntMode>(std::clamp(raw, 0, 1));
            }
            else if (ParseString(value, name, outError))
            {
                const std::string lower = ToLowerCopy(name);
                comp.GraphFloatConversionMode = (lower == "round")
                    ? Components::GameplayAbilitiesFloatToIntMode::Round
                    : Components::GameplayAbilitiesFloatToIntMode::Truncate;
            }
            else
            {
                ok = false;
            }
        }
        else if (key == "autoexecutesamplegraph")
            ok = ParseBool(value, comp.AutoExecuteSampleGraph, outError);
        else if (key == "maxhealthoverride")
            ok = ParseFloat(value, comp.MaxHealthOverride, outError);
        else if (key == "maxmanaoverride")
            ok = ParseFloat(value, comp.MaxManaOverride, outError);
        else if (key == "maxstaminaoverride")
            ok = ParseFloat(value, comp.MaxStaminaOverride, outError);
        else if (key == "basearmoroverride")
            ok = ParseFloat(value, comp.BaseArmorOverride, outError);
        else if (key == "initialtags")
        {
            std::string str;
            ok = ParseString(value, str, outError);
            if (ok)
                CopyFixedString(comp.InitialTags, str);
        }
        else if (key == "abilityloadoutid")
        {
            std::string str;
            ok = ParseString(value, str, outError);
            if (ok)
                CopyFixedString(comp.AbilityLoadoutId, str);
        }
        else
            return Scene::ReportUnknownField(ctx, GetComponentName(), property, outError);

        if (!ok)
            return false;
        world.AddComponentImmediate(entity, comp);
        return true;
    }

    bool AddDefault(ECS::World& world, ECS::EntityHandle entity, std::string* /*outError*/) const override
    {
        world.AddComponentImmediate(entity, Components::GameplayAbilities{});
        return true;
    }

    bool Remove(ECS::World& world, ECS::EntityHandle entity) const override
    {
        world.RemoveComponentImmediate<Components::GameplayAbilities>(entity);
        return true;
    }
};

} // namespace

void RegisterGameplayAbilitiesSceneSchemas()
{
    ECS::ComponentRegistry::RegisterComponent<Components::GameplayAbilities>("GameplayAbilities");
    if (Scene::SceneSchemaRegistry::HasRegistered("GameplayAbilities"))
        return;
    Scene::SceneSchemaRegistry::Register(std::make_unique<GameplayAbilitiesSceneSchema>());
}

} // namespace GameEngine::GameplayAbilities
