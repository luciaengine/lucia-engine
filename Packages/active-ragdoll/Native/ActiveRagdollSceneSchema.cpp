#include "ActiveRagdollSceneSchema.h"

#include "ActiveRagdollComponent.h"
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

namespace GameEngine::ActiveRagdoll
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

class ActiveRagdollSceneSchema final : public Scene::ISceneComponentSchema
{
public:
    std::string_view GetComponentName() const override { return "ActiveRagdoll"; }

    ECS::ComponentTypeId GetOwnedComponentType() const override
    {
        return ECS::GetComponentTypeId<Components::ActiveRagdoll>();
    }

    bool IsPresent(const ECS::World& world, ECS::EntityHandle entity) const override
    {
        return world.HasComponent<Components::ActiveRagdoll>(entity);
    }

    void Serialize(const ECS::World& world,
                   ECS::EntityHandle entity,
                   const Scene::SceneWriteContext& /*ctx*/,
                   std::vector<std::string>& outLines) const override
    {
        const auto* comp = world.GetComponent<Components::ActiveRagdoll>(entity);
        if (!comp)
            return;

        outLines.push_back(std::string("ActiveRagdoll.enabled = ") + (comp->Enabled ? "true" : "false"));
        outLines.push_back("ActiveRagdoll.rigMode = " + std::to_string(static_cast<int>(comp->RigMode)));
        outLines.push_back("ActiveRagdoll.previewImpulse = " + std::to_string(static_cast<int>(comp->PreviewImpulse)));
        outLines.push_back("ActiveRagdoll.previewWalkSpeed = " + Scene::FormatFloat(comp->PreviewWalkSpeed));

        outLines.push_back("ActiveRagdoll.stepTriggerDistance = " + Scene::FormatFloat(comp->StepTriggerDistance));
        outLines.push_back("ActiveRagdoll.stepHeight = " + Scene::FormatFloat(comp->StepHeight));
        outLines.push_back("ActiveRagdoll.stepDuration = " + Scene::FormatFloat(comp->StepDuration));
        outLines.push_back("ActiveRagdoll.strideLength = " + Scene::FormatFloat(comp->StrideLength));
        outLines.push_back("ActiveRagdoll.stanceWidth = " + Scene::FormatFloat(comp->StanceWidth));
        outLines.push_back("ActiveRagdoll.hipHeight = " + Scene::FormatFloat(comp->HipHeight));
        outLines.push_back("ActiveRagdoll.hipBobAmplitude = " + Scene::FormatFloat(comp->HipBobAmplitude));
        outLines.push_back("ActiveRagdoll.hipSwayAmplitude = " + Scene::FormatFloat(comp->HipSwayAmplitude));
        outLines.push_back("ActiveRagdoll.maxSlopeDegrees = " + Scene::FormatFloat(comp->MaxSlopeDegrees));

        outLines.push_back("ActiveRagdoll.massKg = " + Scene::FormatFloat(comp->MassKg));
        outLines.push_back("ActiveRagdoll.centerOfMassHeight = " + Scene::FormatFloat(comp->CenterOfMassHeight));
        outLines.push_back("ActiveRagdoll.stanceWidthHalf = " + Scene::FormatFloat(comp->StanceWidthHalf));
        outLines.push_back("ActiveRagdoll.recoverableCaptureMargin = " + Scene::FormatFloat(comp->RecoverableCaptureMargin));
        outLines.push_back("ActiveRagdoll.tripCaptureMargin = " + Scene::FormatFloat(comp->TripCaptureMargin));
        outLines.push_back("ActiveRagdoll.tripDelaySeconds = " + Scene::FormatFloat(comp->TripDelaySeconds));
        outLines.push_back("ActiveRagdoll.velocityDecayRate = " + Scene::FormatFloat(comp->VelocityDecayRate));
        outLines.push_back("ActiveRagdoll.footChaseRate = " + Scene::FormatFloat(comp->FootChaseRate));

        outLines.push_back("ActiveRagdoll.armReachLength = " + Scene::FormatFloat(comp->ArmReachLength));
        outLines.push_back("ActiveRagdoll.wristActivationDistance = " + Scene::FormatFloat(comp->WristActivationDistance));
        outLines.push_back("ActiveRagdoll.maxBrakingForce = " + Scene::FormatFloat(comp->MaxBrakingForce));
        outLines.push_back("ActiveRagdoll.velocityMotorGain = " + Scene::FormatFloat(comp->VelocityMotorGain));
        outLines.push_back("ActiveRagdoll.handFlattenSpeed = " + Scene::FormatFloat(comp->HandFlattenSpeed));
    }

    bool ApplyProperty(ECS::World& world,
                       ECS::EntityHandle entity,
                       const Scene::SceneReadContext& ctx,
                       std::string_view property,
                       std::string_view value,
                       std::string* outError) const override
    {
        Components::ActiveRagdoll comp{};
        Scene::CopyStoredComponent(comp, world.GetComponent<Components::ActiveRagdoll>(entity));

        std::string key;
        key.reserve(property.size());
        for (unsigned char c : property)
            key.push_back(static_cast<char>(std::tolower(c)));

        bool ok = true;
        if (key == "enabled")
            ok = ParseBool(value, comp.Enabled, outError);
        else if (key == "rigmode")
        {
            int raw = 0;
            ok = ParseInt(value, raw, outError);
            if (ok)
                comp.RigMode = static_cast<Components::ActiveRagdollRigMode>(std::clamp(raw, 0, 1));
        }
        else if (key == "previewimpulse")
        {
            int raw = 0;
            ok = ParseInt(value, raw, outError);
            if (ok)
                comp.PreviewImpulse = static_cast<Components::ActiveRagdollImpulsePreset>(std::clamp(raw, 0, 3));
        }
        else if (key == "previewwalkspeed")
            ok = ParseFloat(value, comp.PreviewWalkSpeed, outError);
        else if (key == "steptriggerdistance")
            ok = ParseFloat(value, comp.StepTriggerDistance, outError);
        else if (key == "stepheight")
            ok = ParseFloat(value, comp.StepHeight, outError);
        else if (key == "stepduration")
            ok = ParseFloat(value, comp.StepDuration, outError);
        else if (key == "stridelength")
            ok = ParseFloat(value, comp.StrideLength, outError);
        else if (key == "stancewidth")
            ok = ParseFloat(value, comp.StanceWidth, outError);
        else if (key == "hipheight")
            ok = ParseFloat(value, comp.HipHeight, outError);
        else if (key == "hipbobamplitude")
            ok = ParseFloat(value, comp.HipBobAmplitude, outError);
        else if (key == "hipswayamplitude")
            ok = ParseFloat(value, comp.HipSwayAmplitude, outError);
        else if (key == "maxslopedegrees")
            ok = ParseFloat(value, comp.MaxSlopeDegrees, outError);
        else if (key == "masskg")
            ok = ParseFloat(value, comp.MassKg, outError);
        else if (key == "centerofmassheight")
            ok = ParseFloat(value, comp.CenterOfMassHeight, outError);
        else if (key == "stancewidthhalf")
            ok = ParseFloat(value, comp.StanceWidthHalf, outError);
        else if (key == "recoverablecapturemargin")
            ok = ParseFloat(value, comp.RecoverableCaptureMargin, outError);
        else if (key == "tripcapturemargin")
            ok = ParseFloat(value, comp.TripCaptureMargin, outError);
        else if (key == "tripdelayseconds")
            ok = ParseFloat(value, comp.TripDelaySeconds, outError);
        else if (key == "velocitydecayrate")
            ok = ParseFloat(value, comp.VelocityDecayRate, outError);
        else if (key == "footchaserate")
            ok = ParseFloat(value, comp.FootChaseRate, outError);
        else if (key == "armreachlength")
            ok = ParseFloat(value, comp.ArmReachLength, outError);
        else if (key == "wristactivationdistance")
            ok = ParseFloat(value, comp.WristActivationDistance, outError);
        else if (key == "maxbrakingforce")
            ok = ParseFloat(value, comp.MaxBrakingForce, outError);
        else if (key == "velocitymotorgain")
            ok = ParseFloat(value, comp.VelocityMotorGain, outError);
        else if (key == "handflattenspeed")
            ok = ParseFloat(value, comp.HandFlattenSpeed, outError);
        else
            return Scene::ReportUnknownField(ctx, GetComponentName(), property, outError);

        if (!ok)
            return false;
        world.AddComponentImmediate(entity, comp);
        return true;
    }

    bool AddDefault(ECS::World& world, ECS::EntityHandle entity, std::string* /*outError*/) const override
    {
        world.AddComponentImmediate(entity, Components::ActiveRagdoll{});
        return true;
    }

    bool Remove(ECS::World& world, ECS::EntityHandle entity) const override
    {
        world.RemoveComponentImmediate<Components::ActiveRagdoll>(entity);
        return true;
    }
};

} // namespace

void RegisterActiveRagdollSceneSchemas()
{
    ECS::ComponentRegistry::RegisterComponent<Components::ActiveRagdoll>("ActiveRagdoll");
    if (Scene::SceneSchemaRegistry::HasRegistered("ActiveRagdoll"))
        return;
    Scene::SceneSchemaRegistry::Register(std::make_unique<ActiveRagdollSceneSchema>());
}

} // namespace GameEngine::ActiveRagdoll
