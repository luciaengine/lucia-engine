#include "CrayonCharacterSceneSchema.h"

#include "CrayonCharacterComponent.h"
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

namespace GameEngine::CrayonHumans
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
    if (outError) *outError = "Expected number";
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
    if (outError) *outError = "Expected integer";
    return false;
}

class CrayonCharacterSceneSchema final : public Scene::ISceneComponentSchema
{
  public:
    std::string_view GetComponentName() const override { return "CrayonCharacter"; }

    ECS::ComponentTypeId GetOwnedComponentType() const override
    {
        return ECS::GetComponentTypeId<Components::CrayonCharacter>();
    }

    bool IsPresent(const ECS::World& world, ECS::EntityHandle entity) const override
    {
        return world.HasComponent<Components::CrayonCharacter>(entity);
    }

    void Serialize(const ECS::World& world,
                   ECS::EntityHandle entity,
                   const Scene::SceneWriteContext& /*ctx*/,
                   std::vector<std::string>& outLines) const override
    {
        const auto* c = world.GetComponent<Components::CrayonCharacter>(entity);
        if (!c)
            return;
        outLines.push_back(std::string("CrayonCharacter.enabled = ") + (c->Enabled ? "true" : "false"));
        outLines.push_back(std::string("CrayonCharacter.animatePreview = ") + (c->AnimatePreview ? "true" : "false"));
        outLines.push_back(std::string("CrayonCharacter.requiresAttribution = ") + (c->RequiresAttribution ? "true" : "false"));
        outLines.push_back("CrayonCharacter.archetypeIndex = " + std::to_string(c->ArchetypeIndex));
        outLines.push_back("CrayonCharacter.sourceRestPose = " + std::to_string(c->SourceRestPose));
        outLines.push_back("CrayonCharacter.targetRestPose = " + std::to_string(c->TargetRestPose));
        outLines.push_back("CrayonCharacter.shadingStyle = " + std::to_string(c->ShadingStyle));
        outLines.push_back("CrayonCharacter.previewPose = " + std::to_string(c->PreviewPose));
        outLines.push_back("CrayonCharacter.previewSpeed = " + Scene::FormatFloat(c->PreviewSpeed));
        outLines.push_back("CrayonCharacter.heightMeters = " + Scene::FormatFloat(c->HeightMeters));
        outLines.push_back("CrayonCharacter.headScale = " + Scene::FormatFloat(c->HeadScale));
        outLines.push_back("CrayonCharacter.neckLength = " + Scene::FormatFloat(c->NeckLength));
        outLines.push_back("CrayonCharacter.shoulderWidth = " + Scene::FormatFloat(c->ShoulderWidth));
        outLines.push_back("CrayonCharacter.chestDepth = " + Scene::FormatFloat(c->ChestDepth));
        outLines.push_back("CrayonCharacter.waistWidth = " + Scene::FormatFloat(c->WaistWidth));
        outLines.push_back("CrayonCharacter.hipWidth = " + Scene::FormatFloat(c->HipWidth));
        outLines.push_back("CrayonCharacter.armLength = " + Scene::FormatFloat(c->ArmLength));
        outLines.push_back("CrayonCharacter.legLength = " + Scene::FormatFloat(c->LegLength));
        outLines.push_back("CrayonCharacter.limbBulk = " + Scene::FormatFloat(c->LimbBulk));
        outLines.push_back("CrayonCharacter.handFootScale = " + Scene::FormatFloat(c->HandFootScale));
        outLines.push_back("CrayonCharacter.rimIntensity = " + Scene::FormatFloat(c->RimIntensity));
        outLines.push_back("CrayonCharacter.hatchDensity = " + Scene::FormatFloat(c->HatchDensity));
        outLines.push_back("CrayonCharacter.clothStiffness = " + Scene::FormatFloat(c->ClothStiffness));
        outLines.push_back("CrayonCharacter.clothDrape = " + Scene::FormatFloat(c->ClothDrape));
        outLines.push_back("CrayonCharacter.clothDamping = " + Scene::FormatFloat(c->ClothDamping));
    }

    bool ApplyProperty(ECS::World& world,
                       ECS::EntityHandle entity,
                       const Scene::SceneReadContext& ctx,
                       std::string_view property,
                       std::string_view value,
                       std::string* outError) const override
    {
        Components::CrayonCharacter c{};
        Scene::CopyStoredComponent(c, world.GetComponent<Components::CrayonCharacter>(entity));

        std::string key;
        key.reserve(property.size());
        for (unsigned char ch : property)
            key.push_back(static_cast<char>(std::tolower(ch)));

        bool ok = true;
        int rawInt = 0;
        if (key == "enabled") ok = ParseBool(value, c.Enabled, outError);
        else if (key == "animatepreview") ok = ParseBool(value, c.AnimatePreview, outError);
        else if (key == "requiresattribution") ok = ParseBool(value, c.RequiresAttribution, outError);
        else if (key == "archetypeindex")
        {
            ok = ParseInt(value, rawInt, outError);
            if (ok) c.ArchetypeIndex = static_cast<std::uint8_t>(std::clamp(rawInt, 0, 4));
        }
        else if (key == "sourcerestpose")
        {
            ok = ParseInt(value, rawInt, outError);
            if (ok) c.SourceRestPose = static_cast<std::uint8_t>(std::clamp(rawInt, 0, 1));
        }
        else if (key == "targetrestpose")
        {
            ok = ParseInt(value, rawInt, outError);
            if (ok) c.TargetRestPose = static_cast<std::uint8_t>(std::clamp(rawInt, 0, 1));
        }
        else if (key == "shadingstyle")
        {
            ok = ParseInt(value, rawInt, outError);
            if (ok) c.ShadingStyle = static_cast<std::uint8_t>(std::clamp(rawInt, 0, 2));
        }
        else if (key == "previewpose")
        {
            ok = ParseInt(value, rawInt, outError);
            if (ok) c.PreviewPose = static_cast<std::uint8_t>(std::clamp(rawInt, 0, 4));
        }
        else if (key == "previewspeed") ok = ParseFloat(value, c.PreviewSpeed, outError);
        else if (key == "heightmeters") ok = ParseFloat(value, c.HeightMeters, outError);
        else if (key == "headscale") ok = ParseFloat(value, c.HeadScale, outError);
        else if (key == "necklength") ok = ParseFloat(value, c.NeckLength, outError);
        else if (key == "shoulderwidth") ok = ParseFloat(value, c.ShoulderWidth, outError);
        else if (key == "chestdepth") ok = ParseFloat(value, c.ChestDepth, outError);
        else if (key == "waistwidth") ok = ParseFloat(value, c.WaistWidth, outError);
        else if (key == "hipwidth") ok = ParseFloat(value, c.HipWidth, outError);
        else if (key == "armlength") ok = ParseFloat(value, c.ArmLength, outError);
        else if (key == "leglength") ok = ParseFloat(value, c.LegLength, outError);
        else if (key == "limbbulk") ok = ParseFloat(value, c.LimbBulk, outError);
        else if (key == "handfootscale") ok = ParseFloat(value, c.HandFootScale, outError);
        else if (key == "rimintensity") ok = ParseFloat(value, c.RimIntensity, outError);
        else if (key == "hatchdensity") ok = ParseFloat(value, c.HatchDensity, outError);
        else if (key == "clothstiffness") ok = ParseFloat(value, c.ClothStiffness, outError);
        else if (key == "clothdrape") ok = ParseFloat(value, c.ClothDrape, outError);
        else if (key == "clothdamping") ok = ParseFloat(value, c.ClothDamping, outError);
        else return Scene::ReportUnknownField(ctx, GetComponentName(), property, outError);

        if (!ok)
            return false;
        world.AddComponentImmediate(entity, c);
        return true;
    }

    bool AddDefault(ECS::World& world, ECS::EntityHandle entity, std::string* /*outError*/) const override
    {
        world.AddComponentImmediate(entity, Components::CrayonCharacter{});
        return true;
    }

    bool Remove(ECS::World& world, ECS::EntityHandle entity) const override
    {
        world.RemoveComponentImmediate<Components::CrayonCharacter>(entity);
        return true;
    }
};

} // namespace

void RegisterCrayonHumansSceneSchemas()
{
    ECS::ComponentRegistry::RegisterComponent<Components::CrayonCharacter>("CrayonCharacter");
    if (Scene::SceneSchemaRegistry::HasRegistered("CrayonCharacter"))
        return;
    Scene::SceneSchemaRegistry::Register(std::make_unique<CrayonCharacterSceneSchema>());
}

} // namespace GameEngine::CrayonHumans
