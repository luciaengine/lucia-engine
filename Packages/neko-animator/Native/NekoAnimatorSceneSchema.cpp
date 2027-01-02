#include "NekoAnimatorSceneSchema.h"

#include "ECS/Component/ComponentRegistry.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "NekoAnimatorComponent.h"
#include "Scene/SceneSchemaRegistry.h"
#include "Scene/SceneValue.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <memory>
#include <string>
#include <string_view>

namespace GameEngine::NekoAnimator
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

bool ParseVec3(std::string_view value, float out[3], std::string* outError)
{
    Scene::Float3 f3{};
    if (!Scene::ParseFloat3(value, f3))
    {
        if (outError) *outError = "Expected (x, y, z) float tuple";
        return false;
    }
    out[0] = f3.X;
    out[1] = f3.Y;
    out[2] = f3.Z;
    return true;
}

class NekoAnimatorSceneSchema final : public Scene::ISceneComponentSchema
{
  public:
    std::string_view GetComponentName() const override { return "NekoAnimator"; }

    ECS::ComponentTypeId GetOwnedComponentType() const override
    {
        return ECS::GetComponentTypeId<Components::NekoAnimator>();
    }

    bool IsPresent(const ECS::World& world, ECS::EntityHandle entity) const override
    {
        return world.HasComponent<Components::NekoAnimator>(entity);
    }

    void Serialize(const ECS::World& world,
                   ECS::EntityHandle entity,
                   const Scene::SceneWriteContext& /*ctx*/,
                   std::vector<std::string>& outLines) const override
    {
        const auto* c = world.GetComponent<Components::NekoAnimator>(entity);
        if (!c)
            return;
        outLines.push_back(std::string("NekoAnimator.enabled = ") + (c->Enabled ? "true" : "false"));
        outLines.push_back(std::string("NekoAnimator.playing = ") + (c->Playing ? "true" : "false"));
        outLines.push_back(std::string("NekoAnimator.looping = ") + (c->Looping ? "true" : "false"));
        outLines.push_back("NekoAnimator.statePreset = " + std::to_string(static_cast<int>(c->StatePreset)));
        outLines.push_back("NekoAnimator.timelineSpeed = " + Scene::FormatFloat(c->TimelineSpeed));
        outLines.push_back("NekoAnimator.frameRate = " + Scene::FormatFloat(c->FrameRate));
        outLines.push_back("NekoAnimator.crossFadeDuration = " + Scene::FormatFloat(c->CrossFadeDuration));
        outLines.push_back("NekoAnimator.breathingAmplitudeDegrees = " + Scene::FormatFloat(c->BreathingAmplitudeDegrees));
        outLines.push_back("NekoAnimator.breathingFrequencyHz = " + Scene::FormatFloat(c->BreathingFrequencyHz));
        outLines.push_back("NekoAnimator.headYawDegrees = " + Scene::FormatFloat(c->HeadYawDegrees));
        outLines.push_back("NekoAnimator.headPitchDegrees = " + Scene::FormatFloat(c->HeadPitchDegrees));
        outLines.push_back("NekoAnimator.spineLeanDegrees = " + Scene::FormatFloat(c->SpineLeanDegrees));
        outLines.push_back(std::string("NekoAnimator.pinLeftFoot = ") + (c->PinLeftFoot ? "true" : "false"));
        outLines.push_back(std::string("NekoAnimator.pinRightFoot = ") + (c->PinRightFoot ? "true" : "false"));
        outLines.push_back(std::string("NekoAnimator.pinLeftHand = ") + (c->PinLeftHand ? "true" : "false"));
        outLines.push_back(std::string("NekoAnimator.pinRightHand = ") + (c->PinRightHand ? "true" : "false"));
        outLines.push_back("NekoAnimator.pinBlendRate = " + Scene::FormatFloat(c->PinBlendRate));
        outLines.push_back("NekoAnimator.leftHandOffset = " +
                           Scene::FormatFloat3(c->LeftHandOffset[0], c->LeftHandOffset[1], c->LeftHandOffset[2]));
        outLines.push_back("NekoAnimator.rightHandOffset = " +
                           Scene::FormatFloat3(c->RightHandOffset[0], c->RightHandOffset[1], c->RightHandOffset[2]));
        outLines.push_back("NekoAnimator.leftFootOffset = " +
                           Scene::FormatFloat3(c->LeftFootOffset[0], c->LeftFootOffset[1], c->LeftFootOffset[2]));
        outLines.push_back("NekoAnimator.rightFootOffset = " +
                           Scene::FormatFloat3(c->RightFootOffset[0], c->RightFootOffset[1], c->RightFootOffset[2]));
    }

    bool ApplyProperty(ECS::World& world,
                       ECS::EntityHandle entity,
                       const Scene::SceneReadContext& ctx,
                       std::string_view property,
                       std::string_view value,
                       std::string* outError) const override
    {
        Components::NekoAnimator c{};
        Scene::CopyStoredComponent(c, world.GetComponent<Components::NekoAnimator>(entity));

        std::string key;
        key.reserve(property.size());
        for (unsigned char ch : property)
            key.push_back(static_cast<char>(std::tolower(ch)));

        bool ok = true;
        if (key == "enabled") ok = ParseBool(value, c.Enabled, outError);
        else if (key == "playing") ok = ParseBool(value, c.Playing, outError);
        else if (key == "looping") ok = ParseBool(value, c.Looping, outError);
        else if (key == "statepreset")
        {
            int raw = 0;
            ok = ParseInt(value, raw, outError);
            if (ok) c.StatePreset = static_cast<Components::NekoAnimatorStatePreset>(std::clamp(raw, 0, 3));
        }
        else if (key == "timelinespeed") ok = ParseFloat(value, c.TimelineSpeed, outError);
        else if (key == "framerate") ok = ParseFloat(value, c.FrameRate, outError);
        else if (key == "crossfadeduration") ok = ParseFloat(value, c.CrossFadeDuration, outError);
        else if (key == "breathingamplitudedegrees") ok = ParseFloat(value, c.BreathingAmplitudeDegrees, outError);
        else if (key == "breathingfrequencyhz") ok = ParseFloat(value, c.BreathingFrequencyHz, outError);
        else if (key == "headyawdegrees") ok = ParseFloat(value, c.HeadYawDegrees, outError);
        else if (key == "headpitchdegrees") ok = ParseFloat(value, c.HeadPitchDegrees, outError);
        else if (key == "spineleandegrees") ok = ParseFloat(value, c.SpineLeanDegrees, outError);
        else if (key == "pinleftfoot") ok = ParseBool(value, c.PinLeftFoot, outError);
        else if (key == "pinrightfoot") ok = ParseBool(value, c.PinRightFoot, outError);
        else if (key == "pinlefthand") ok = ParseBool(value, c.PinLeftHand, outError);
        else if (key == "pinrighthand") ok = ParseBool(value, c.PinRightHand, outError);
        else if (key == "pinblendrate") ok = ParseFloat(value, c.PinBlendRate, outError);
        else if (key == "lefthandoffset") ok = ParseVec3(value, c.LeftHandOffset, outError);
        else if (key == "righthandoffset") ok = ParseVec3(value, c.RightHandOffset, outError);
        else if (key == "leftfootoffset") ok = ParseVec3(value, c.LeftFootOffset, outError);
        else if (key == "rightfootoffset") ok = ParseVec3(value, c.RightFootOffset, outError);
        else return Scene::ReportUnknownField(ctx, GetComponentName(), property, outError);

        if (!ok)
            return false;
        world.AddComponentImmediate(entity, c);
        return true;
    }

    bool AddDefault(ECS::World& world, ECS::EntityHandle entity, std::string* /*outError*/) const override
    {
        world.AddComponentImmediate(entity, Components::NekoAnimator{});
        return true;
    }

    bool Remove(ECS::World& world, ECS::EntityHandle entity) const override
    {
        world.RemoveComponentImmediate<Components::NekoAnimator>(entity);
        return true;
    }
};

} // namespace

void RegisterNekoAnimatorSceneSchemas()
{
    ECS::ComponentRegistry::RegisterComponent<Components::NekoAnimator>("NekoAnimator");
    if (Scene::SceneSchemaRegistry::HasRegistered("NekoAnimator"))
        return;
    Scene::SceneSchemaRegistry::Register(std::make_unique<NekoAnimatorSceneSchema>());
}

} // namespace GameEngine::NekoAnimator
