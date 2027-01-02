#include "KimodoMotionSceneSchema.h"

#include "KimodoMotionComponent.h"

#include "ECS/Component/ComponentRegistry.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "Scene/SceneSchemaRegistry.h"
#include "Scene/SceneValue.h"
#include "Types/StringUtils.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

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

// Compact semicolon-delimited record per constraint:
// "kind,effector,hasHeading,posePreset,time,x,y,z,headingDeg,weight"
std::string EncodeConstraintsList(const Components::KimodoMotion& comp)
{
    const uint32 count = std::min(comp.ConstraintCount, kMaxKimodoConstraints);
    std::ostringstream out;
    for (uint32 i = 0u; i < count; ++i)
    {
        const KimodoStoredConstraint& c = comp.Constraints[i];
        if (i > 0u)
            out << ';';
        out << static_cast<int>(c.Kind) << ','
            << static_cast<int>(c.Effector) << ','
            << static_cast<int>(c.HasHeading) << ','
            << static_cast<int>(c.PosePreset) << ','
            << Scene::FormatFloat(c.TimeSeconds) << ','
            << Scene::FormatFloat(c.PosX) << ','
            << Scene::FormatFloat(c.PosY) << ','
            << Scene::FormatFloat(c.PosZ) << ','
            << Scene::FormatFloat(c.HeadingDeg) << ','
            << Scene::FormatFloat(c.Weight);
    }
    return out.str();
}

bool DecodeConstraintsList(std::string_view encoded, Components::KimodoMotion& comp, std::string* outError)
{
    comp.ConstraintCount = 0u;
    comp.ActiveConstraintIndex = 0u;
    const std::string_view trimmed = TrimWhitespaceView(encoded);
    if (trimmed.empty())
        return true;

    const std::vector<std::string_view> records = Split(trimmed, ';');
    for (std::string_view rec : records)
    {
        const std::string_view cleanRec = TrimWhitespaceView(rec);
        if (cleanRec.empty())
            continue;
        if (comp.ConstraintCount >= kMaxKimodoConstraints)
            break;

        const std::vector<std::string_view> parts = Split(cleanRec, ',');
        if (parts.size() < 10u)
        {
            if (outError) *outError = "Malformed KimodoMotion constraint entry";
            return false;
        }

        int kind = 0;
        int eff = 0;
        int hasH = 0;
        int preset = 0;
        KimodoStoredConstraint c{};
        if (!Scene::ParseInteger(parts[0], kind, outError) ||
            !Scene::ParseInteger(parts[1], eff, outError) ||
            !Scene::ParseInteger(parts[2], hasH, outError) ||
            !Scene::ParseInteger(parts[3], preset, outError) ||
            !Scene::ParseFiniteFloat(parts[4], c.TimeSeconds, outError) ||
            !Scene::ParseFiniteFloat(parts[5], c.PosX, outError) ||
            !Scene::ParseFiniteFloat(parts[6], c.PosY, outError) ||
            !Scene::ParseFiniteFloat(parts[7], c.PosZ, outError) ||
            !Scene::ParseFiniteFloat(parts[8], c.HeadingDeg, outError) ||
            !Scene::ParseFiniteFloat(parts[9], c.Weight, outError))
        {
            return false;
        }

        c.Kind = static_cast<KimodoConstraintKind>(std::clamp(kind, 0, 3));
        c.Effector = static_cast<KimodoEffectorSlot>(std::clamp(eff, 0, 3));
        c.HasHeading = (hasH != 0) ? 1u : 0u;
        c.PosePreset = static_cast<uint8>(std::clamp(preset, 0, 8));
        c.TimeSeconds = std::max(0.0f, c.TimeSeconds);
        c.Weight = std::clamp(c.Weight, 0.0f, 1.0f);
        comp.Constraints[comp.ConstraintCount++] = c;
    }
    return true;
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
        outLines.push_back(std::string("KimodoMotion.applyRootMotion = ") + (comp->ApplyRootMotion ? "true" : "false"));
        outLines.push_back(std::string("KimodoMotion.driveChildTransforms = ") + (comp->DriveChildTransforms ? "true" : "false"));

        outLines.push_back("KimodoMotion.dataset = " + std::to_string(static_cast<int>(comp->Dataset)));
        outLines.push_back("KimodoMotion.skeletonKind = " + std::to_string(static_cast<int>(comp->SkeletonKind)));
        outLines.push_back(std::string("KimodoMotion.core30Only = ") + (comp->Core30Only ? "true" : "false"));
        outLines.push_back("KimodoMotion.modelVersion = " + std::to_string(static_cast<int>(comp->ModelVersion)));
        outLines.push_back("KimodoMotion.activeExampleIndex = " + std::to_string(static_cast<int>(comp->ActiveExampleIndex)));

        outLines.push_back("KimodoMotion.playbackTime = " + Scene::FormatFloat(comp->PlaybackTime));
        outLines.push_back("KimodoMotion.playbackSpeed = " + Scene::FormatFloat(comp->PlaybackSpeed));
        outLines.push_back("KimodoMotion.durationSeconds = " + Scene::FormatFloat(comp->DurationSeconds));
        outLines.push_back("KimodoMotion.targetSpeedMps = " + Scene::FormatFloat(comp->TargetSpeedMps));
        outLines.push_back("KimodoMotion.modelFps = " + Scene::FormatFloat(comp->ModelFps));

        outLines.push_back("KimodoMotion.seed = " + std::to_string(comp->Seed));
        outLines.push_back("KimodoMotion.numSamples = " + std::to_string(comp->NumSamples));
        outLines.push_back("KimodoMotion.activeSampleIndex = " + std::to_string(comp->ActiveSampleIndex));
        outLines.push_back("KimodoMotion.diffusionSteps = " + std::to_string(comp->DiffusionSteps));
        outLines.push_back(std::string("KimodoMotion.useCfg = ") + (comp->UseCfg ? "true" : "false"));
        outLines.push_back("KimodoMotion.cfgTextWeight = " + Scene::FormatFloat(comp->CfgTextWeight));
        outLines.push_back("KimodoMotion.cfgConstraintWeight = " + Scene::FormatFloat(comp->CfgConstraintWeight));
        outLines.push_back("KimodoMotion.numTransitionFrames = " + std::to_string(comp->NumTransitionFrames));
        outLines.push_back(std::string("KimodoMotion.useSomaLayerSkin = ") + (comp->UseSomaLayerSkin ? "true" : "false"));

        outLines.push_back(std::string("KimodoMotion.footLockEnabled = ") + (comp->FootLockEnabled ? "true" : "false"));
        outLines.push_back("KimodoMotion.rootMargin = " + Scene::FormatFloat(comp->RootMargin));
        outLines.push_back(std::string("KimodoMotion.realRobotRotations = ") + (comp->RealRobotRotations ? "true" : "false"));

        outLines.push_back("KimodoMotion.gizmoSpace = " + std::to_string(static_cast<int>(comp->GizmoSpace)));
        outLines.push_back(std::string("KimodoMotion.densePath = ") + (comp->DensePath ? "true" : "false"));
        outLines.push_back(std::string("KimodoMotion.showOnlyCurrentConstraint = ") + (comp->ShowOnlyCurrentConstraint ? "true" : "false"));
        outLines.push_back("KimodoMotion.waypointEndX = " + Scene::FormatFloat(comp->WaypointEndX));
        outLines.push_back("KimodoMotion.waypointEndZ = " + Scene::FormatFloat(comp->WaypointEndZ));
        outLines.push_back(std::string("KimodoMotion.useHandConstraint = ") + (comp->UseHandConstraint ? "true" : "false"));
        outLines.push_back("KimodoMotion.handTargetX = " + Scene::FormatFloat(comp->HandTargetX));
        outLines.push_back("KimodoMotion.handTargetY = " + Scene::FormatFloat(comp->HandTargetY));
        outLines.push_back("KimodoMotion.handTargetZ = " + Scene::FormatFloat(comp->HandTargetZ));

        outLines.push_back(std::string("KimodoMotion.showSkeleton = ") + (comp->ShowSkeleton ? "true" : "false"));
        outLines.push_back(std::string("KimodoMotion.showFootContacts = ") + (comp->ShowFootContacts ? "true" : "false"));
        outLines.push_back(std::string("KimodoMotion.showSkinnedMesh = ") + (comp->ShowSkinnedMesh ? "true" : "false"));
        outLines.push_back("KimodoMotion.skinnedMeshOpacity = " + Scene::FormatFloat(comp->SkinnedMeshOpacity));
        outLines.push_back(std::string("KimodoMotion.standardTPoseBvh = ") + (comp->StandardTPoseBvh ? "true" : "false"));
        outLines.push_back("KimodoMotion.exportFormat = " + std::to_string(static_cast<int>(comp->ExportFormat)));

        outLines.push_back("KimodoMotion.prompt = " + Scene::FormatQuoted(comp->GetPromptView()));
        outLines.push_back("KimodoMotion.endpointUrl = " + Scene::FormatQuoted(comp->GetEndpointView()));
        outLines.push_back("KimodoMotion.motionIoName = " + Scene::FormatQuoted(comp->GetMotionIoNameView()));
        outLines.push_back("KimodoMotion.constraintsIoName = " + Scene::FormatQuoted(comp->GetConstraintsIoNameView()));
        if (comp->ConstraintCount > 0u)
            outLines.push_back("KimodoMotion.constraints = " + Scene::FormatQuoted(EncodeConstraintsList(*comp)));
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

        const std::string key = GameEngine::ToLowerAscii(property);

        bool ok = true;
        if (key == "enabled") ok = ParseBool(value, comp.Enabled, outError);
        else if (key == "playing") ok = ParseBool(value, comp.Playing, outError);
        else if (key == "looping") ok = ParseBool(value, comp.Looping, outError);
        else if (key == "applyrootmotion") ok = ParseBool(value, comp.ApplyRootMotion, outError);
        else if (key == "drivechildtransforms") ok = ParseBool(value, comp.DriveChildTransforms, outError);
        else if (key == "dataset")
        {
            int raw = 0;
            ok = ParseInt(value, raw, outError);
            if (ok) comp.Dataset = static_cast<KimodoDataset>(std::clamp(raw, 0, 1));
        }
        else if (key == "skeletonkind")
        {
            int raw = 0;
            ok = ParseInt(value, raw, outError);
            if (ok) comp.SkeletonKind = static_cast<KimodoSkeletonKind>(std::clamp(raw, 0, 1));
        }
        else if (key == "core30only") ok = ParseBool(value, comp.Core30Only, outError);
        else if (key == "modelversion")
        {
            int raw = 0;
            ok = ParseInt(value, raw, outError);
            if (ok) comp.ModelVersion = static_cast<KimodoModelVersion>(std::clamp(raw, 0, 1));
        }
        else if (key == "activeexampleindex")
        {
            int raw = 0;
            ok = ParseInt(value, raw, outError);
            if (ok) comp.ActiveExampleIndex = static_cast<uint8>(std::clamp(raw, 0, 6));
        }
        else if (key == "playbacktime") ok = ParseFloat(value, comp.PlaybackTime, outError);
        else if (key == "playbackspeed") ok = ParseFloat(value, comp.PlaybackSpeed, outError);
        else if (key == "durationseconds") ok = ParseFloat(value, comp.DurationSeconds, outError);
        else if (key == "targetspeedmps") ok = ParseFloat(value, comp.TargetSpeedMps, outError);
        else if (key == "modelfps")
        {
            float fps = 30.0f;
            ok = ParseFloat(value, fps, outError);
            if (ok) comp.ModelFps = std::clamp(fps, 15.0f, 60.0f);
        }
        else if (key == "seed")
        {
            int raw = 42;
            ok = ParseInt(value, raw, outError);
            if (ok) comp.Seed = static_cast<uint32>(std::max(0, raw));
        }
        else if (key == "numsamples")
        {
            int raw = 1;
            ok = ParseInt(value, raw, outError);
            if (ok) comp.NumSamples = static_cast<uint32>(std::clamp(raw, 1, 8));
        }
        else if (key == "activesampleindex")
        {
            int raw = 0;
            ok = ParseInt(value, raw, outError);
            if (ok) comp.ActiveSampleIndex = static_cast<uint32>(std::clamp(raw, 0, 7));
        }
        else if (key == "diffusionsteps")
        {
            int raw = 50;
            ok = ParseInt(value, raw, outError);
            if (ok) comp.DiffusionSteps = static_cast<uint32>(std::clamp(raw, 10, 100));
        }
        else if (key == "usecfg") ok = ParseBool(value, comp.UseCfg, outError);
        else if (key == "cfgtextweight")
        {
            float w = 2.0f;
            ok = ParseFloat(value, w, outError);
            if (ok) comp.CfgTextWeight = std::clamp(w, 0.0f, 10.0f);
        }
        else if (key == "cfgconstraintweight")
        {
            float w = 2.0f;
            ok = ParseFloat(value, w, outError);
            if (ok) comp.CfgConstraintWeight = std::clamp(w, 0.0f, 10.0f);
        }
        else if (key == "numtransitionframes")
        {
            int raw = 5;
            ok = ParseInt(value, raw, outError);
            if (ok) comp.NumTransitionFrames = static_cast<uint32>(std::clamp(raw, 1, 30));
        }
        else if (key == "usesomalayerskin") ok = ParseBool(value, comp.UseSomaLayerSkin, outError);
        else if (key == "footlockenabled") ok = ParseBool(value, comp.FootLockEnabled, outError);
        else if (key == "rootmargin")
        {
            float m = 0.04f;
            ok = ParseFloat(value, m, outError);
            if (ok) comp.RootMargin = std::clamp(m, 0.0f, 0.5f);
        }
        else if (key == "realrobotrotations") ok = ParseBool(value, comp.RealRobotRotations, outError);
        else if (key == "gizmspace" || key == "gizmospace")
        {
            int raw = 1;
            ok = ParseInt(value, raw, outError);
            if (ok) comp.GizmoSpace = static_cast<KimodoGizmoSpace>(std::clamp(raw, 0, 1));
        }
        else if (key == "densepath") ok = ParseBool(value, comp.DensePath, outError);
        else if (key == "showonlycurrentconstraint") ok = ParseBool(value, comp.ShowOnlyCurrentConstraint, outError);
        else if (key == "waypointendx") ok = ParseFloat(value, comp.WaypointEndX, outError);
        else if (key == "waypointendz") ok = ParseFloat(value, comp.WaypointEndZ, outError);
        else if (key == "usehandconstraint") ok = ParseBool(value, comp.UseHandConstraint, outError);
        else if (key == "handtargetx") ok = ParseFloat(value, comp.HandTargetX, outError);
        else if (key == "handtargety") ok = ParseFloat(value, comp.HandTargetY, outError);
        else if (key == "handtargetz") ok = ParseFloat(value, comp.HandTargetZ, outError);
        else if (key == "showskeleton") ok = ParseBool(value, comp.ShowSkeleton, outError);
        else if (key == "showfootcontacts") ok = ParseBool(value, comp.ShowFootContacts, outError);
        else if (key == "showskinnedmesh") ok = ParseBool(value, comp.ShowSkinnedMesh, outError);
        else if (key == "skinnedmeshopacity")
        {
            float op = 1.0f;
            ok = ParseFloat(value, op, outError);
            if (ok) comp.SkinnedMeshOpacity = std::clamp(op, 0.0f, 1.0f);
        }
        else if (key == "standardtposebvh") ok = ParseBool(value, comp.StandardTPoseBvh, outError);
        else if (key == "exportformat")
        {
            int raw = 0;
            ok = ParseInt(value, raw, outError);
            if (ok) comp.ExportFormat = static_cast<KimodoMotionExportFormat>(std::clamp(raw, 0, 1));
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
        else if (key == "motionioname")
        {
            std::string str;
            ok = ParseString(value, str, outError);
            if (ok) comp.SetMotionIoName(str);
        }
        else if (key == "constraintsioname")
        {
            std::string str;
            ok = ParseString(value, str, outError);
            if (ok) comp.SetConstraintsIoName(str);
        }
        else if (key == "constraints")
        {
            std::string str;
            ok = ParseString(value, str, outError);
            if (ok) ok = DecodeConstraintsList(str, comp, outError);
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
