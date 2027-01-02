#include "AjianMotionSceneSchema.h"

#include "AjianGaitController.h"
#include "AjianMotionComponent.h"
#include "ECS/Component/ComponentRegistry.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "Scene/SceneSchemaRegistry.h"
#include "Scene/SceneValue.h"
#include "Types/StringUtils.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <string>
#include <string_view>

namespace GameEngine::AjianMotion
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
    Scene::Float3 f3;
    if (!Scene::ParseFloat3(value, f3))
    {
        if (outError) *outError = "Expected (x, y, z) vector";
        return false;
    }
    if (!std::isfinite(f3.X) || !std::isfinite(f3.Y) || !std::isfinite(f3.Z))
    {
        if (outError) *outError = "Vector components must be finite";
        return false;
    }
    out = Mathematics::Vector3(f3.X, f3.Y, f3.Z);
    return true;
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

class AjianMotionSceneSchema final : public Scene::ISceneComponentSchema
{
  public:
    std::string_view GetComponentName() const override { return "AjianMotion"; }

    ECS::ComponentTypeId GetOwnedComponentType() const override
    {
        return ECS::GetComponentTypeId<Components::AjianMotion>();
    }

    bool IsPresent(const ECS::World& world, ECS::EntityHandle entity) const override
    {
        return world.HasComponent<Components::AjianMotion>(entity);
    }

    void Serialize(const ECS::World& world,
                   ECS::EntityHandle entity,
                   const Scene::SceneWriteContext& /*ctx*/,
                   std::vector<std::string>& outLines) const override
    {
        const auto* comp = world.GetComponent<Components::AjianMotion>(entity);
        if (!comp)
            return;

        outLines.push_back(std::string("AjianMotion.enabled = ") + (comp->Enabled ? "true" : "false"));
        outLines.push_back(std::string("AjianMotion.playing = ") + (comp->Playing ? "true" : "false"));
        outLines.push_back(std::string("AjianMotion.looping = ") + (comp->Looping ? "true" : "false"));
        outLines.push_back(std::string("AjianMotion.useClipPlayback = ") + (comp->UseClipPlayback ? "true" : "false"));
        outLines.push_back(std::string("AjianMotion.useSkillPreset = ") + (comp->UseSkillPreset ? "true" : "false"));
        outLines.push_back(std::string("AjianMotion.sparseReconstructionMode = ") +
                           (comp->SparseReconstructionMode ? "true" : "false"));
        outLines.push_back(std::string("AjianMotion.showSkeleton = ") + (comp->ShowSkeleton ? "true" : "false"));
        outLines.push_back(std::string("AjianMotion.showActor = ") + (comp->ShowActor ? "true" : "false"));
        outLines.push_back(std::string("AjianMotion.showSceneryPath = ") + (comp->ShowSceneryPath ? "true" : "false"));
        outLines.push_back(std::string("AjianMotion.showPropTrail = ") + (comp->ShowPropTrail ? "true" : "false"));
        outLines.push_back(std::string("AjianMotion.focusMode = ") + (comp->FocusMode ? "true" : "false"));
        outLines.push_back("AjianMotion.mode = " + std::to_string(static_cast<int>(comp->Mode)));
        outLines.push_back("AjianMotion.travelDirection = " + std::to_string(static_cast<int>(comp->TravelDirection)));
        outLines.push_back("AjianMotion.gesturePreset = " + std::to_string(static_cast<int>(comp->GesturePreset)));
        outLines.push_back("AjianMotion.sparsePoseCount = " + std::to_string(static_cast<int>(comp->SparsePoseCount)));
        outLines.push_back("AjianMotion.cameraPreset = " + std::to_string(static_cast<int>(comp->CameraPreset)));
        outLines.push_back("AjianMotion.skillPresetIndex = " + std::to_string(comp->SkillPresetIndex));

        outLines.push_back("AjianMotion.strideLength = " + Scene::FormatFloat(comp->StrideLength));
        outLines.push_back("AjianMotion.cadenceHz = " + Scene::FormatFloat(comp->CadenceHz));
        outLines.push_back("AjianMotion.stepHeight = " + Scene::FormatFloat(comp->StepHeight));
        outLines.push_back("AjianMotion.armSwing = " + Scene::FormatFloat(comp->ArmSwing));
        outLines.push_back("AjianMotion.hipBounce = " + Scene::FormatFloat(comp->HipBounce));
        outLines.push_back("AjianMotion.hipSway = " + Scene::FormatFloat(comp->HipSway));
        outLines.push_back("AjianMotion.torsoLeanDegrees = " + Scene::FormatFloat(comp->TorsoLeanDegrees));
        outLines.push_back("AjianMotion.gestureWeight = " + Scene::FormatFloat(comp->GestureWeight));
        outLines.push_back("AjianMotion.gestureSpeed = " + Scene::FormatFloat(comp->GestureSpeed));
        outLines.push_back("AjianMotion.turnRateDegreesPerSec = " + Scene::FormatFloat(comp->TurnRateDegreesPerSec));
        outLines.push_back("AjianMotion.playbackSpeed = " + Scene::FormatFloat(comp->PlaybackSpeed));
        outLines.push_back("AjianMotion.exportFps = " + Scene::FormatFloat(comp->ExportFps));
        outLines.push_back("AjianMotion.durationSeconds = " + Scene::FormatFloat(comp->DurationSeconds));

        outLines.push_back("AjianMotion.sparseHeadTarget = " +
                           Scene::FormatFloat3(comp->SparseHeadTarget.x, comp->SparseHeadTarget.y, comp->SparseHeadTarget.z));
        outLines.push_back("AjianMotion.sparseLeftHandTarget = " +
                           Scene::FormatFloat3(comp->SparseLeftHandTarget.x, comp->SparseLeftHandTarget.y, comp->SparseLeftHandTarget.z));
        outLines.push_back("AjianMotion.sparseRightHandTarget = " +
                           Scene::FormatFloat3(comp->SparseRightHandTarget.x, comp->SparseRightHandTarget.y, comp->SparseRightHandTarget.z));
        outLines.push_back("AjianMotion.sparseLeftFootTarget = " +
                           Scene::FormatFloat3(comp->SparseLeftFootTarget.x, comp->SparseLeftFootTarget.y, comp->SparseLeftFootTarget.z));
        outLines.push_back("AjianMotion.sparseRightFootTarget = " +
                           Scene::FormatFloat3(comp->SparseRightFootTarget.x, comp->SparseRightFootTarget.y, comp->SparseRightFootTarget.z));

        if (!comp->GetClipPathView().empty())
            outLines.push_back("AjianMotion.clipAssetPath = " + Scene::FormatQuoted(comp->GetClipPathView()));
    }

    bool ApplyProperty(ECS::World& world,
                       ECS::EntityHandle entity,
                       const Scene::SceneReadContext& ctx,
                       std::string_view property,
                       std::string_view value,
                       std::string* outError) const override
    {
        Components::AjianMotion comp{};
        Scene::CopyStoredComponent(comp, world.GetComponent<Components::AjianMotion>(entity));

        const std::string key = ToLowerAscii(property);
        const int maxSkillIndex = static_cast<int>(GetAjianSkillLibrary().size()) - 1;

        bool ok = true;
        if (key == "enabled") ok = ParseBool(value, comp.Enabled, outError);
        else if (key == "playing") ok = ParseBool(value, comp.Playing, outError);
        else if (key == "looping") ok = ParseBool(value, comp.Looping, outError);
        else if (key == "useclipplayback") ok = ParseBool(value, comp.UseClipPlayback, outError);
        else if (key == "useskillpreset") ok = ParseBool(value, comp.UseSkillPreset, outError);
        else if (key == "sparsereconstructionmode") ok = ParseBool(value, comp.SparseReconstructionMode, outError);
        else if (key == "showskeleton") ok = ParseBool(value, comp.ShowSkeleton, outError);
        else if (key == "showactor") ok = ParseBool(value, comp.ShowActor, outError);
        else if (key == "showscenerypath") ok = ParseBool(value, comp.ShowSceneryPath, outError);
        else if (key == "showproptrail") ok = ParseBool(value, comp.ShowPropTrail, outError);
        else if (key == "focusmode") ok = ParseBool(value, comp.FocusMode, outError);
        else if (key == "mode")
        {
            int raw = 0;
            ok = ParseInt(value, raw, outError);
            if (ok) comp.Mode = static_cast<Components::AjianGaitModeId>(std::clamp(raw, 0, 6));
        }
        else if (key == "traveldirection")
        {
            int raw = 0;
            ok = ParseInt(value, raw, outError);
            if (ok) comp.TravelDirection = static_cast<Components::AjianTravelDirection>(std::clamp(raw, 0, 2));
        }
        else if (key == "gesturepreset")
        {
            int raw = 0;
            ok = ParseInt(value, raw, outError);
            if (ok) comp.GesturePreset = static_cast<Components::AjianGesturePreset>(std::clamp(raw, 0, 7));
        }
        else if (key == "sparseposecount")
        {
            int raw = 21;
            ok = ParseInt(value, raw, outError);
            if (ok)
            {
                if (raw <= 7) comp.SparsePoseCount = Components::AjianSparseInputDensity::Poses7;
                else if (raw <= 13) comp.SparsePoseCount = Components::AjianSparseInputDensity::Poses13;
                else comp.SparsePoseCount = Components::AjianSparseInputDensity::Poses21;
            }
        }
        else if (key == "camerapreset")
        {
            int raw = 1;
            ok = ParseInt(value, raw, outError);
            if (ok) comp.CameraPreset = static_cast<Components::AjianCameraPreset>(std::clamp(raw, 0, 3));
        }
        else if (key == "skillpresetindex")
        {
            int raw = -1;
            ok = ParseInt(value, raw, outError);
            if (ok) comp.SkillPresetIndex = std::clamp(raw, -1, maxSkillIndex);
        }
        else if (key == "stridelength") ok = ParseFloat(value, comp.StrideLength, outError);
        else if (key == "cadencehz") ok = ParseFloat(value, comp.CadenceHz, outError);
        else if (key == "stepheight") ok = ParseFloat(value, comp.StepHeight, outError);
        else if (key == "armswing") ok = ParseFloat(value, comp.ArmSwing, outError);
        else if (key == "hipbounce") ok = ParseFloat(value, comp.HipBounce, outError);
        else if (key == "hipsway") ok = ParseFloat(value, comp.HipSway, outError);
        else if (key == "torsoleandegrees") ok = ParseFloat(value, comp.TorsoLeanDegrees, outError);
        else if (key == "gestureweight") ok = ParseFloat(value, comp.GestureWeight, outError);
        else if (key == "gesturespeed") ok = ParseFloat(value, comp.GestureSpeed, outError);
        else if (key == "turnratedegreespersec") ok = ParseFloat(value, comp.TurnRateDegreesPerSec, outError);
        else if (key == "playbackspeed") ok = ParseFloat(value, comp.PlaybackSpeed, outError);
        else if (key == "exportfps") ok = ParseFloat(value, comp.ExportFps, outError);
        else if (key == "durationseconds") ok = ParseFloat(value, comp.DurationSeconds, outError);
        else if (key == "sparseheadtarget") ok = ParseVec3(value, comp.SparseHeadTarget, outError);
        else if (key == "sparselefthandtarget") ok = ParseVec3(value, comp.SparseLeftHandTarget, outError);
        else if (key == "sparserighthandtarget") ok = ParseVec3(value, comp.SparseRightHandTarget, outError);
        else if (key == "sparseleftfoottarget") ok = ParseVec3(value, comp.SparseLeftFootTarget, outError);
        else if (key == "sparserightfoottarget") ok = ParseVec3(value, comp.SparseRightFootTarget, outError);
        else if (key == "clipassetpath")
        {
            std::string path;
            ok = ParseString(value, path, outError);
            if (ok) comp.SetClipPath(path);
        }
        else return Scene::ReportUnknownField(ctx, GetComponentName(), property, outError);

        if (!ok)
            return false;
        world.AddComponentImmediate(entity, comp);
        return true;
    }

    bool AddDefault(ECS::World& world, ECS::EntityHandle entity, std::string* /*outError*/) const override
    {
        world.AddComponentImmediate(entity, Components::AjianMotion{});
        return true;
    }

    bool Remove(ECS::World& world, ECS::EntityHandle entity) const override
    {
        world.RemoveComponentImmediate<Components::AjianMotion>(entity);
        return true;
    }
};

} // namespace

void RegisterAjianMotionSceneSchemas()
{
    ECS::ComponentRegistry::RegisterComponent<Components::AjianMotion>("AjianMotion");
    if (Scene::SceneSchemaRegistry::HasRegistered("AjianMotion"))
        return;
    Scene::SceneSchemaRegistry::Register(std::make_unique<AjianMotionSceneSchema>());
}

} // namespace GameEngine::AjianMotion
