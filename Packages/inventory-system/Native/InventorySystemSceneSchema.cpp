#include "InventorySystemSceneSchema.h"

#include "ECS/Component/ComponentRegistry.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "InventorySystemComponent.h"
#include "Scene/SceneSchemaRegistry.h"
#include "Scene/SceneValue.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::InventorySystem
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

bool ParseFloatValue(std::string_view value, float& out, std::string* outError)
{
    Scene::SceneValue v;
    if (!Scene::ParseValue(value, v, outError))
        return false;
    if (v.Kind == Scene::SceneValueKind::Float)
        return Scene::ClampFiniteFloat(static_cast<float>(v.FloatValue), out, 0.0f, 100000.0f, outError);
    if (v.Kind == Scene::SceneValueKind::Int)
        return Scene::ClampFiniteFloat(static_cast<float>(v.IntValue), out, 0.0f, 100000.0f, outError);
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

class InventorySystemSceneSchema final : public Scene::ISceneComponentSchema
{
public:
    std::string_view GetComponentName() const override { return "InventorySystem"; }

    ECS::ComponentTypeId GetOwnedComponentType() const override
    {
        return ECS::GetComponentTypeId<Components::InventorySystem>();
    }

    bool IsPresent(const ECS::World& world, ECS::EntityHandle entity) const override
    {
        return world.HasComponent<Components::InventorySystem>(entity);
    }

    void Serialize(const ECS::World& world, ECS::EntityHandle entity,
                   const Scene::SceneWriteContext& /*ctx*/,
                   std::vector<std::string>& outLines) const override
    {
        const auto* comp = world.GetComponent<Components::InventorySystem>(entity);
        if (!comp)
            return;

        outLines.push_back("InventorySystem.gridWidth = " + std::to_string(comp->GridWidth));
        outLines.push_back("InventorySystem.gridHeight = " + std::to_string(comp->GridHeight));
        outLines.push_back("InventorySystem.maxWeight = " + Scene::FormatFloat(comp->MaxWeight));
        outLines.push_back("InventorySystem.maxStackOverride = " + std::to_string(comp->MaxStackOverride));
        outLines.push_back(std::string("InventorySystem.allowRotation = ") + (comp->AllowRotation ? "true" : "false"));
        outLines.push_back(std::string("InventorySystem.enforceWeightLimit = ") + (comp->EnforceWeightLimit ? "true" : "false"));
        outLines.push_back(std::string("InventorySystem.autoPackLargestFirst = ") + (comp->AutoPackLargestFirst ? "true" : "false"));
        outLines.push_back(std::string("InventorySystem.seedDefaultLoadout = ") + (comp->SeedDefaultLoadout ? "true" : "false"));
        outLines.push_back(std::string("InventorySystem.hasPrimarySlot = ") + (comp->HasPrimarySlot ? "true" : "false"));
        outLines.push_back(std::string("InventorySystem.hasSecondarySlot = ") + (comp->HasSecondarySlot ? "true" : "false"));
        outLines.push_back(std::string("InventorySystem.hasTorsoSlot = ") + (comp->HasTorsoSlot ? "true" : "false"));
        outLines.push_back(std::string("InventorySystem.hasUtilitySlot = ") + (comp->HasUtilitySlot ? "true" : "false"));
        outLines.push_back(std::string("InventorySystem.hasOpticSlot = ") + (comp->HasOpticSlot ? "true" : "false"));
        outLines.push_back("InventorySystem.defaultPrototypeId = " +
                           Scene::FormatQuoted(ReadFixedString(comp->DefaultPrototypeId, sizeof(comp->DefaultPrototypeId))));
        outLines.push_back("InventorySystem.tagFilter = " +
                           Scene::FormatQuoted(ReadFixedString(comp->TagFilter, sizeof(comp->TagFilter))));
        outLines.push_back("InventorySystem.containerLabel = " +
                           Scene::FormatQuoted(ReadFixedString(comp->ContainerLabel, sizeof(comp->ContainerLabel))));
    }

    bool ApplyProperty(ECS::World& world, ECS::EntityHandle entity,
                       const Scene::SceneReadContext& ctx,
                       std::string_view property, std::string_view value,
                       std::string* outError) const override
    {
        Components::InventorySystem comp{};
        Scene::CopyStoredComponent(comp, world.GetComponent<Components::InventorySystem>(entity));

        std::string key;
        key.reserve(property.size());
        for (unsigned char c : property)
            key.push_back(static_cast<char>(std::tolower(c)));

        bool ok = true;
        if (key == "gridwidth")
        {
            int raw = 8;
            ok = ParseIntValue(value, raw, outError);
            if (ok) comp.GridWidth = std::clamp(raw, 1, 32);
        }
        else if (key == "gridheight")
        {
            int raw = 5;
            ok = ParseIntValue(value, raw, outError);
            if (ok) comp.GridHeight = std::clamp(raw, 1, 32);
        }
        else if (key == "maxweight")
            ok = ParseFloatValue(value, comp.MaxWeight, outError);
        else if (key == "maxstackoverride")
        {
            int raw = 0;
            ok = ParseIntValue(value, raw, outError);
            if (ok) comp.MaxStackOverride = std::clamp(raw, 0, 9999);
        }
        else if (key == "allowrotation")
            ok = ParseBool(value, comp.AllowRotation, outError);
        else if (key == "enforceweightlimit")
            ok = ParseBool(value, comp.EnforceWeightLimit, outError);
        else if (key == "autopacklargestfirst")
            ok = ParseBool(value, comp.AutoPackLargestFirst, outError);
        else if (key == "seeddefaultloadout")
            ok = ParseBool(value, comp.SeedDefaultLoadout, outError);
        else if (key == "hasprimaryslot")
            ok = ParseBool(value, comp.HasPrimarySlot, outError);
        else if (key == "hassecondaryslot")
            ok = ParseBool(value, comp.HasSecondarySlot, outError);
        else if (key == "hastorsoslot")
            ok = ParseBool(value, comp.HasTorsoSlot, outError);
        else if (key == "hasutilityslot")
            ok = ParseBool(value, comp.HasUtilitySlot, outError);
        else if (key == "hasopticslot")
            ok = ParseBool(value, comp.HasOpticSlot, outError);
        else if (key == "defaultprototypeid")
        {
            std::string str;
            ok = ParseString(value, str, outError);
            if (ok) CopyFixedString(comp.DefaultPrototypeId, str);
        }
        else if (key == "tagfilter")
        {
            std::string str;
            ok = ParseString(value, str, outError);
            if (ok) CopyFixedString(comp.TagFilter, str);
        }
        else if (key == "containerlabel")
        {
            std::string str;
            ok = ParseString(value, str, outError);
            if (ok) CopyFixedString(comp.ContainerLabel, str);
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
        world.AddComponentImmediate(entity, Components::InventorySystem{});
        return true;
    }

    bool Remove(ECS::World& world, ECS::EntityHandle entity) const override
    {
        world.RemoveComponentImmediate<Components::InventorySystem>(entity);
        return true;
    }
};

} // namespace

void RegisterInventorySystemSceneSchemas()
{
    ECS::ComponentRegistry::RegisterComponent<Components::InventorySystem>("InventorySystem");
    if (Scene::SceneSchemaRegistry::HasRegistered("InventorySystem"))
        return;
    Scene::SceneSchemaRegistry::Register(std::make_unique<InventorySystemSceneSchema>());
}

} // namespace GameEngine::InventorySystem
