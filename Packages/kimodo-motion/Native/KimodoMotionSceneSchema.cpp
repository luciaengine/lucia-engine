#include "KimodoMotionSceneSchema.h"

#include "KimodoMotionComponent.h"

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

namespace GameEngine::KimodoMotion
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

bool ParseString(std::string_view value, std::string& out, std::string* outError)
{
    Scene::SceneValue v;
    if (!Scene::ParseValue(value, v, outError))
        return false;
    if (v.Kind == Scene::SceneValueKind::String || v.Kind == Scene::SceneValueKind::Identifier)
    {
        out = v.StringValue;
        return true;
    }
    if (outError) *outError = "Expected string";
    return false;
}

class KimodoMotionSceneSchema final : public Scene::ISceneComponentSchema
{
  public:
    std::string_view GetComponentName() const override { return "KimodoMotion"; }

    ECS::ComponentTypeId GetOwnedComponentType() const override
    {
        return ECS::GetComponentTypeId<Components::KimodoMotion>();
    }

    bool IsPresent(const ECS::World& world, ECS::EntityHandle entity) const override
    {
        return world.HasComponent<Components::KimodoMotion>(entity);
    }

    void Serialize(const ECS::World& world,
                   ECS::EntityHandle entity,
                   const Scene::SceneWriteContext& /*ctx*/,
                   std::vector<std::string>& outLines) const override
    {
        const auto* comp = world.GetComponent<Components::KimodoMotion>(entity);
        if (!comp)
            return;

        outLines.push_back(std::string("KimodoMotion.enabled = ") + (comp->Enabled ? "true" : "false"));
        outLines.push_back(std::string("KimodoMotion.playing = ") + (comp->Playing ? "true" : "false"));
        outLines.push_back(std::string("KimodoMotion.looping = ") + (comp->Looping ? "true" : "false"));
        outLines.push_back(std::string("KimodoMotion.footLockEnabled = ") + (comp->FootLockEnabled ? "true" : "false"));
        outLines.push_back(std::string("KimodoMotion.applyRootMotion = ") + (comp->ApplyRootMotion ? "true" : "false"));
        outLines.push_back(std::string("KimodoMotion.driveChildTransforms = ") + (comp->DriveChildTransforms ? "true" : "false"));
        outLines.push_back(std::string("KimodoMotion.core30Only = ") + (comp->Core30Only ? "true" : "false"));
        outLines.push_back("KimodoMotion.skeletonKind = " + std::to_string(static_cast<int>(comp->SkeletonKind)));
        outLines.push_back("KimodoMotion.playbackTime = " + Scene::FormatFloat(comp->PlaybackTime));
        outLines.push_back("KimodoMotion.playbackSpeed = " + Scene::FormatFloat(comp->PlaybackSpeed));
        outLines.push_back("KimodoMotion.durationSeconds = " + Scene::FormatFloat(comp->DurationSeconds));
        outLines.push_back("KimodoMotion.targetSpeedMps = " + Scene::FormatFloat(comp->TargetSpeedMps));
        outLines.push_back("KimodoMotion.waypointEndX = " + Scene::FormatFloat(comp->WaypointEndX));
        outLines.push_back("KimodoMotion.waypointEndZ = " + Scene::FormatFloat(comp->WaypointEndZ));
        outLines.push_back(std::string("KimodoMotion.useHandConstraint = ") + (comp->UseHandConstraint ? "true" : "false"));
        outLines.push_back("KimodoMotion.handTargetX = " + Scene::FormatFloat(comp->HandTargetX));
        outLines.push_back("KimodoMotion.handTargetY = " + Scene::FormatFloat(comp->HandTargetY));
        outLines.push_back("KimodoMotion.handTargetZ = " + Scene::FormatFloat(comp->HandTargetZ));
        outLines.push_back("KimodoMotion.seed = " + std::to_string(comp->Seed));
        outLines.push_back("KimodoMotion.prompt = " + Scene::FormatQuoted(comp->GetPromptView()));
        outLines.push_back("KimodoMotion.endpointUrl = " + Scene::FormatQuoted(comp->GetEndpointView()));
    }

    bool ApplyProperty(ECS::World& world,
                       ECS::EntityHandle entity,
                       const Scene::SceneReadContext& ctx,
                       std::string_view property,
                       std::string_view value,
                       std::string* outError) const override
    {
        Components::KimodoMotion comp{};
        Scene::CopyStoredComponent(comp, world.GetComponent<Components::KimodoMotion>(entity));

        std::string key;
        key.reserve(property.size());
        for (unsigned char c : property)
            key.push_back(static_cast<char>(std::tolower(c)));

        bool ok = true;
        if (key == "enabled") ok = ParseBool(value, comp.Enabled, outError);
        else if (key == "playing") ok = ParseBool(value, comp.Playing, outError);
        else if (key == "looping") ok = ParseBool(value, comp.Looping, outError);
        else if (key == "footlockenabled") ok = ParseBool(value, comp.FootLockEnabled, outError);
        else if (key == "applyrootmotion") ok = ParseBool(value, comp.ApplyRootMotion, outError);
        else if (key == "drivechildtransforms") ok = ParseBool(value, comp.DriveChildTransforms, outError);
        else if (key == "core30only") ok = ParseBool(value, comp.Core30Only, outError);
        else if (key == "skeletonkind")
        {
            int raw = 0;
            ok = ParseInt(value, raw, outError);
            if (ok) comp.SkeletonKind = static_cast<KimodoSkeletonKind>(std::clamp(raw, 0, 1));
        }
        else if (key == "playbacktime") ok = ParseFloat(value, comp.PlaybackTime, outError);
        else if (key == "playbackspeed") ok = ParseFloat(value, comp.PlaybackSpeed, outError);
        else if (key == "durationseconds") ok = ParseFloat(value, comp.DurationSeconds, outError);
        else if (key == "targetspeedmps") ok = ParseFloat(value, comp.TargetSpeedMps, outError);
        else if (key == "waypointendx") ok = ParseFloat(value, comp.WaypointEndX, outError);
        else if (key == "waypointendz") ok = ParseFloat(value, comp.WaypointEndZ, outError);
        else if (key == "usehandconstraint") ok = ParseBool(value, comp.UseHandConstraint, outError);
        else if (key == "handtargetx") ok = ParseFloat(value, comp.HandTargetX, outError);
        else if (key == "handtargety") ok = ParseFloat(value, comp.HandTargetY, outError);
        else if (key == "handtargetz") ok = ParseFloat(value, comp.HandTargetZ, outError);
        else if (key == "seed")
        {
            int raw = 1;
            ok = ParseInt(value, raw, outError);
            if (ok) comp.Seed = static_cast<uint32>(std::max(0, raw));
        }
        else if (key == "prompt")
        {
            std::string str;
            ok = ParseString(value, str, outError);
            if (ok) comp.SetPrompt(str);
        }
        else if (key == "endpointurl")
        {
            std::string str;
            ok = ParseString(value, str, outError);
            if (ok) comp.SetEndpoint(str);
        }
        else
        {
            return Scene::ReportUnknownField(ctx, GetComponentName(), property, outError);
        }

        if (!ok)
            return false;
        ++comp.DirtyRevision;
        world.AddComponentImmediate(entity, comp);
        return true;
    }

    bool AddDefault(ECS::World& world, ECS::EntityHandle entity, std::string* /*outError*/) const override
    {
        world.AddComponentImmediate(entity, Components::KimodoMotion{});
        return true;
    }

    bool Remove(ECS::World& world, ECS::EntityHandle entity) const override
    {
        world.RemoveComponentImmediate<Components::KimodoMotion>(entity);
        return true;
    }
};

} // namespace

void RegisterKimodoMotionSceneSchemas()
{
    ECS::ComponentRegistry::RegisterComponent<Components::KimodoMotion>("KimodoMotion");
    if (Scene::SceneSchemaRegistry::HasRegistered("KimodoMotion"))
        return;
    Scene::SceneSchemaRegistry::Register(std::make_unique<KimodoMotionSceneSchema>());
}

} // namespace GameEngine::KimodoMotion
