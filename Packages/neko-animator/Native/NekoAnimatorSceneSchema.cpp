#include "NekoAnimatorSceneSchema.h"

#include "ECS/Component/ComponentRegistry.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "NekoAnimatorComponent.h"
#include "Scene/SceneSchemaRegistry.h"
#include "Scene/SceneValue.h"
#include "Types/StringUtils.h"

#include <algorithm>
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

bool ParseVec3(std::string_view value, Mathematics::Vector3& out, std::string* outError)
{
    Scene::Float3 f3{};
    if (!Scene::ParseFloat3(value, f3))
    {
        if (outError) *outError = "Expected (x, y, z) float tuple";
        return false;
    }
    out.x = f3.X;
    out.y = f3.Y;
    out.z = f3.Z;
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

        auto pushBool = [&](const char* name, bool v) {
            outLines.push_back(std::string("NekoAnimator.") + name + " = " + (v ? "true" : "false"));
        };
        auto pushInt = [&](const char* name, int v) {
            outLines.push_back(std::string("NekoAnimator.") + name + " = " + std::to_string(v));
        };
        auto pushFloat = [&](const char* name, float v) {
            outLines.push_back(std::string("NekoAnimator.") + name + " = " + Scene::FormatFloat(v));
        };
        auto pushVec3 = [&](const char* name, const Mathematics::Vector3& v) {
            outLines.push_back(std::string("NekoAnimator.") + name + " = " + Scene::FormatFloat3(v.x, v.y, v.z));
        };

        pushBool("enabled", c->Enabled);
        pushBool("playing", c->Playing);
        pushBool("looping", c->Looping);
        pushBool("autoKey", c->AutoKey);
        pushInt("statePreset", static_cast<int>(c->StatePreset));
        pushInt("characterPreset", static_cast<int>(c->CharacterPreset));
        pushInt("propPreset", static_cast<int>(c->PropPreset));
        pushInt("easingMode", static_cast<int>(c->EasingMode));
        pushInt("leftHandShape", static_cast<int>(c->LeftHandShape));
        pushInt("rightHandShape", static_cast<int>(c->RightHandShape));
        pushInt("selectedBoneIndex", static_cast<int>(c->SelectedBoneIndex));
        pushBool("jointLimitsEnabled", c->JointLimitsEnabled);
        pushBool("keepAngleWhileDragging", c->KeepAngleWhileDragging);

        pushBool("ikLeftHand", c->IkLeftHand);
        pushBool("ikRightHand", c->IkRightHand);
        pushBool("ikLeftFoot", c->IkLeftFoot);
        pushBool("ikRightFoot", c->IkRightFoot);

        pushBool("pinLeftFoot", c->PinLeftFoot);
        pushBool("pinRightFoot", c->PinRightFoot);
        pushBool("pinLeftHand", c->PinLeftHand);
        pushBool("pinRightHand", c->PinRightHand);

        pushBool("pinLockRotLeftHand", c->PinLockRotLeftHand);
        pushBool("pinLockRotRightHand", c->PinLockRotRightHand);
        pushBool("pinLockRotLeftFoot", c->PinLockRotLeftFoot);
        pushBool("pinLockRotRightFoot", c->PinLockRotRightFoot);

        pushInt("pinEaseFramesLeftHand", static_cast<int>(c->PinEaseFramesLeftHand));
        pushInt("pinEaseFramesRightHand", static_cast<int>(c->PinEaseFramesRightHand));
        pushInt("pinEaseFramesLeftFoot", static_cast<int>(c->PinEaseFramesLeftFoot));
        pushInt("pinEaseFramesRightFoot", static_cast<int>(c->PinEaseFramesRightFoot));

        pushBool("keepHardPartsRigid", c->KeepHardPartsRigid);
        pushInt("actionBodyPart", static_cast<int>(c->ActionBodyPart));
        pushInt("activeActionTool", static_cast<int>(c->ActiveActionTool));

        pushFloat("timelineSpeed", c->TimelineSpeed);
        pushFloat("frameRate", c->FrameRate);
        pushInt("clipLengthFrames", c->ClipLengthFrames);
        pushFloat("crossFadeDuration", c->CrossFadeDuration);
        pushFloat("breathingAmplitudeDegrees", c->BreathingAmplitudeDegrees);
        pushFloat("breathingFrequencyHz", c->BreathingFrequencyHz);
        pushFloat("headYawDegrees", c->HeadYawDegrees);
        pushFloat("headPitchDegrees", c->HeadPitchDegrees);
        pushFloat("spineLeanDegrees", c->SpineLeanDegrees);
        pushFloat("pinBlendRate", c->PinBlendRate);
        pushFloat("leftHandCurl", c->LeftHandCurl);
        pushFloat("leftHandSpread", c->LeftHandSpread);
        pushFloat("rightHandCurl", c->RightHandCurl);
        pushFloat("rightHandSpread", c->RightHandSpread);
        pushFloat("skinWeightSmoothRadiusCm", c->SkinWeightSmoothRadiusCm);
        pushFloat("referencePictureOpacity", c->ReferencePictureOpacity);
        pushInt("rangeStartFrame", c->RangeStartFrame);
        pushInt("rangeEndFrame", c->RangeEndFrame);
        pushFloat("actionAmount", c->ActionAmount);

        pushVec3("leftHandOffset", c->LeftHandOffset);
        pushVec3("rightHandOffset", c->RightHandOffset);
        pushVec3("leftFootOffset", c->LeftFootOffset);
        pushVec3("rightFootOffset", c->RightFootOffset);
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

        const std::string key = ToLowerAscii(property);
        int raw = 0;
        bool ok = true;

        if (key == "enabled") ok = ParseBool(value, c.Enabled, outError);
        else if (key == "playing") ok = ParseBool(value, c.Playing, outError);
        else if (key == "looping") ok = ParseBool(value, c.Looping, outError);
        else if (key == "autokey") ok = ParseBool(value, c.AutoKey, outError);
        else if (key == "statepreset")
        {
            ok = ParseInt(value, raw, outError);
            if (ok) c.StatePreset = static_cast<Components::NekoAnimatorStatePreset>(std::clamp(raw, 0, 3));
        }
        else if (key == "characterpreset")
        {
            ok = ParseInt(value, raw, outError);
            if (ok) c.CharacterPreset = static_cast<Components::NekoCharacterPreset>(std::clamp(raw, 0, 2));
        }
        else if (key == "proppreset")
        {
            ok = ParseInt(value, raw, outError);
            if (ok) c.PropPreset = static_cast<Components::NekoPropPreset>(std::clamp(raw, 0, 1));
        }
        else if (key == "easingmode")
        {
            ok = ParseInt(value, raw, outError);
            if (ok) c.EasingMode = static_cast<Components::NekoEasingMode>(std::clamp(raw, 0, 4));
        }
        else if (key == "lefthandshape")
        {
            ok = ParseInt(value, raw, outError);
            if (ok) c.LeftHandShape = static_cast<Components::NekoHandShapePreset>(std::clamp(raw, 0, 6));
        }
        else if (key == "righthandshape")
        {
            ok = ParseInt(value, raw, outError);
            if (ok) c.RightHandShape = static_cast<Components::NekoHandShapePreset>(std::clamp(raw, 0, 6));
        }
        else if (key == "selectedboneindex")
        {
            ok = ParseInt(value, raw, outError);
            if (ok) c.SelectedBoneIndex = static_cast<std::uint8_t>(std::clamp(raw, 0, 21));
        }
        else if (key == "jointlimitsenabled") ok = ParseBool(value, c.JointLimitsEnabled, outError);
        else if (key == "keepanglewhiledragging") ok = ParseBool(value, c.KeepAngleWhileDragging, outError);
        else if (key == "iklefthand") ok = ParseBool(value, c.IkLeftHand, outError);
        else if (key == "ikrighthand") ok = ParseBool(value, c.IkRightHand, outError);
        else if (key == "ikleftfoot") ok = ParseBool(value, c.IkLeftFoot, outError);
        else if (key == "ikrightfoot") ok = ParseBool(value, c.IkRightFoot, outError);
        else if (key == "pinleftfoot") ok = ParseBool(value, c.PinLeftFoot, outError);
        else if (key == "pinrightfoot") ok = ParseBool(value, c.PinRightFoot, outError);
        else if (key == "pinlefthand") ok = ParseBool(value, c.PinLeftHand, outError);
        else if (key == "pinrighthand") ok = ParseBool(value, c.PinRightHand, outError);
        else if (key == "pinlockrotlefthand") ok = ParseBool(value, c.PinLockRotLeftHand, outError);
        else if (key == "pinlockrotrighthand") ok = ParseBool(value, c.PinLockRotRightHand, outError);
        else if (key == "pinlockrotleftfoot") ok = ParseBool(value, c.PinLockRotLeftFoot, outError);
        else if (key == "pinlockrotrightfoot") ok = ParseBool(value, c.PinLockRotRightFoot, outError);
        else if (key == "pineaseframeslefthand")
        {
            ok = ParseInt(value, raw, outError);
            if (ok) c.PinEaseFramesLeftHand = static_cast<std::uint8_t>(std::clamp(raw, 0, 60));
        }
        else if (key == "pineaseframesrighthand")
        {
            ok = ParseInt(value, raw, outError);
            if (ok) c.PinEaseFramesRightHand = static_cast<std::uint8_t>(std::clamp(raw, 0, 60));
        }
        else if (key == "pineaseframesleftfoot")
        {
            ok = ParseInt(value, raw, outError);
            if (ok) c.PinEaseFramesLeftFoot = static_cast<std::uint8_t>(std::clamp(raw, 0, 60));
        }
        else if (key == "pineaseframesrightfoot")
        {
            ok = ParseInt(value, raw, outError);
            if (ok) c.PinEaseFramesRightFoot = static_cast<std::uint8_t>(std::clamp(raw, 0, 60));
        }
        else if (key == "keephardpartsrigid") ok = ParseBool(value, c.KeepHardPartsRigid, outError);
        else if (key == "actionbodypart")
        {
            ok = ParseInt(value, raw, outError);
            if (ok) c.ActionBodyPart = static_cast<Components::NekoBodyPart>(std::clamp(raw, 0, 6));
        }
        else if (key == "activeactiontool")
        {
            ok = ParseInt(value, raw, outError);
            if (ok) c.ActiveActionTool = static_cast<Components::NekoActionTool>(std::clamp(raw, 0, 9));
        }
        else if (key == "timelinespeed") ok = ParseFloat(value, c.TimelineSpeed, outError);
        else if (key == "framerate") ok = ParseFloat(value, c.FrameRate, outError);
        else if (key == "cliplengthframes")
        {
            ok = ParseInt(value, raw, outError);
            if (ok) c.ClipLengthFrames = std::clamp(raw, 1, 3600);
        }
        else if (key == "crossfadeduration") ok = ParseFloat(value, c.CrossFadeDuration, outError);
        else if (key == "breathingamplitudedegrees") ok = ParseFloat(value, c.BreathingAmplitudeDegrees, outError);
        else if (key == "breathingfrequencyhz") ok = ParseFloat(value, c.BreathingFrequencyHz, outError);
        else if (key == "headyawdegrees") ok = ParseFloat(value, c.HeadYawDegrees, outError);
        else if (key == "headpitchdegrees") ok = ParseFloat(value, c.HeadPitchDegrees, outError);
        else if (key == "spineleandegrees") ok = ParseFloat(value, c.SpineLeanDegrees, outError);
        else if (key == "pinblendrate") ok = ParseFloat(value, c.PinBlendRate, outError);
        else if (key == "lefthandcurl") ok = ParseFloat(value, c.LeftHandCurl, outError);
        else if (key == "lefthandspread") ok = ParseFloat(value, c.LeftHandSpread, outError);
        else if (key == "righthandcurl") ok = ParseFloat(value, c.RightHandCurl, outError);
        else if (key == "righthandspread") ok = ParseFloat(value, c.RightHandSpread, outError);
        else if (key == "skinweightsmoothradiuscm") ok = ParseFloat(value, c.SkinWeightSmoothRadiusCm, outError);
        else if (key == "referencepictureopacity") ok = ParseFloat(value, c.ReferencePictureOpacity, outError);
        else if (key == "rangestartframe") ok = ParseInt(value, c.RangeStartFrame, outError);
        else if (key == "rangeendframe") ok = ParseInt(value, c.RangeEndFrame, outError);
        else if (key == "actionamount") ok = ParseFloat(value, c.ActionAmount, outError);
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
    ECS::ComponentRegistry::RegisterComponent<Components::NekoAnimatorRuntimeBridge>("NekoAnimatorRuntimeBridge");
    if (Scene::SceneSchemaRegistry::HasRegistered("NekoAnimator"))
        return;
    Scene::SceneSchemaRegistry::Register(std::make_unique<NekoAnimatorSceneSchema>());
}

} // namespace GameEngine::NekoAnimator
