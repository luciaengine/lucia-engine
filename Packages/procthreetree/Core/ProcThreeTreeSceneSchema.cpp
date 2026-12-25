#include "ProcThreeTreeSceneSchema.h"

#include "ECS/Component/ComponentRegistry.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ProcThreeTreeComponent.h"
#include "Scene/SceneSchemaRegistry.h"
#include "Scene/SceneValue.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <memory>
#include <string>
#include <string_view>

namespace GameEngine::ProcThreeTree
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

class ProcThreeTreeSceneSchema final : public Scene::ISceneComponentSchema
{
public:
    std::string_view GetComponentName() const override { return "ProcThreeTree"; }

    ECS::ComponentTypeId GetOwnedComponentType() const override
    {
        return ECS::GetComponentTypeId<Components::ProcThreeTree>();
    }

    bool IsPresent(const ECS::World& world, ECS::EntityHandle entity) const override
    {
        return world.HasComponent<Components::ProcThreeTree>(entity);
    }

    void Serialize(const ECS::World& world, ECS::EntityHandle entity,
                   const Scene::SceneWriteContext& /*ctx*/,
                   std::vector<std::string>& outLines) const override
    {
        const auto* comp = world.GetComponent<Components::ProcThreeTree>(entity);
        if (!comp)
            return;

        const std::string recipeJson = GetRecipeJson(*comp);
        outLines.push_back("ProcThreeTree.recipeJson = " + Scene::FormatQuoted(recipeJson));
        outLines.push_back(std::string("ProcThreeTree.windEnabled = ") + (comp->WindEnabled ? "true" : "false"));
        outLines.push_back(std::string("ProcThreeTree.useSceneWindVolumes = ") + (comp->UseSceneWindVolumes ? "true" : "false"));
        outLines.push_back("ProcThreeTree.windStrength = " + Scene::FormatFloat(comp->WindStrength));
        outLines.push_back("ProcThreeTree.windSpeed = " + Scene::FormatFloat(comp->WindSpeed));
        outLines.push_back("ProcThreeTree.windFlutter = " + Scene::FormatFloat(comp->WindFlutter));
        outLines.push_back("ProcThreeTree.windFlutterHz = " + Scene::FormatFloat(comp->WindFlutterHz));
        outLines.push_back("ProcThreeTree.windDirectionDeg = " + Scene::FormatFloat(comp->WindDirectionDeg));
        outLines.push_back(std::string("ProcThreeTree.generateLODs = ") + (comp->GenerateLODs ? "true" : "false"));
        outLines.push_back("ProcThreeTree.lodProfile = " + std::to_string(static_cast<int>(comp->LodProfile)));
        outLines.push_back(std::string("ProcThreeTree.generateColliders = ") + (comp->GenerateColliders ? "true" : "false"));
        outLines.push_back("ProcThreeTree.colliderMode = " + std::to_string(static_cast<int>(comp->ColliderMode)));
        outLines.push_back(std::string("ProcThreeTree.impostorEnabled = ") + (comp->ImpostorEnabled ? "true" : "false"));
        outLines.push_back("ProcThreeTree.impostorScreenHeightPercent = " +
                           std::to_string(static_cast<int>(comp->ImpostorScreenHeightPercent)));
    }

    bool ApplyProperty(ECS::World& world, ECS::EntityHandle entity,
                       const Scene::SceneReadContext& ctx,
                       std::string_view property, std::string_view value,
                       std::string* outError) const override
    {
        Components::ProcThreeTree comp{};
        if (const auto* existing = world.GetComponent<Components::ProcThreeTree>(entity))
            comp = *existing;

        std::string key;
        key.reserve(property.size());
        for (unsigned char c : property)
            key.push_back(static_cast<char>(std::tolower(c)));

        bool ok = true;
        if (key == "recipejson")
        {
            std::string json;
            ok = ParseString(value, json, outError);
            if (ok) SetRecipeJson(comp, json);
        }
        else if (key == "windenabled")
            ok = ParseBool(value, comp.WindEnabled, outError);
        else if (key == "usescenewindvolumes")
            ok = ParseBool(value, comp.UseSceneWindVolumes, outError);
        else if (key == "windstrength")
            ok = ParseFloat(value, comp.WindStrength, outError);
        else if (key == "windspeed")
            ok = ParseFloat(value, comp.WindSpeed, outError);
        else if (key == "windflutter")
            ok = ParseFloat(value, comp.WindFlutter, outError);
        else if (key == "windflutterhz")
            ok = ParseFloat(value, comp.WindFlutterHz, outError);
        else if (key == "winddirectiondeg")
            ok = ParseFloat(value, comp.WindDirectionDeg, outError);
        else if (key == "generatelods")
            ok = ParseBool(value, comp.GenerateLODs, outError);
        else if (key == "lodprofile")
        {
            int raw = 0;
            ok = ParseInt(value, raw, outError);
            if (ok)
                comp.LodProfile = static_cast<Components::ProcThreeTreeLodProfile>(std::clamp(raw, 0, 2));
        }
        else if (key == "generatecolliders")
            ok = ParseBool(value, comp.GenerateColliders, outError);
        else if (key == "collidermode")
        {
            int raw = 0;
            std::string modeStr;
            if (ParseInt(value, raw, nullptr))
            {
                comp.ColliderMode = static_cast<Components::ProcThreeTreeColliderMode>(std::clamp(raw, 0, 1));
            }
            else if (ParseString(value, modeStr, outError))
            {
                for (char& ch : modeStr)
                    ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
                if (modeStr == "branches")
                    comp.ColliderMode = Components::ProcThreeTreeColliderMode::Branches;
                else
                    comp.ColliderMode = Components::ProcThreeTreeColliderMode::Trunk;
                ok = true;
            }
            else
            {
                ok = false;
            }
        }
        else if (key == "impostorenabled")
            ok = ParseBool(value, comp.ImpostorEnabled, outError);
        else if (key == "impostorscreenheightpercent")
        {
            int raw = 0;
            ok = ParseInt(value, raw, outError);
            if (ok)
                comp.ImpostorScreenHeightPercent = static_cast<uint8_t>(std::clamp(raw, 0, 100));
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
        world.AddComponentImmediate(entity, Components::ProcThreeTree{});
        return true;
    }

    bool Remove(ECS::World& world, ECS::EntityHandle entity) const override
    {
        world.RemoveComponentImmediate<Components::ProcThreeTree>(entity);
        return true;
    }
};

} // namespace

void RegisterProcThreeTreeSceneSchemas()
{
    ECS::ComponentRegistry::RegisterComponent<Components::ProcThreeTree>("ProcThreeTree");
    if (Scene::SceneSchemaRegistry::HasRegistered("ProcThreeTree"))
        return;
    Scene::SceneSchemaRegistry::Register(std::make_unique<ProcThreeTreeSceneSchema>());
}

} // namespace GameEngine::ProcThreeTree
