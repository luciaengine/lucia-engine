#include "AjianMotionSceneSchema.h"

#include "AjianMotionComponent.h"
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
        outLines.push_back(std::string("AjianMotion.useClipPlayback = ") + (comp->UseClipPlayback ? "true" : "false"));
        outLines.push_back("AjianMotion.mode = " + std::to_string(static_cast<int>(comp->Mode)));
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

        std::string key;
        key.reserve(property.size());
        for (unsigned char c : property)
            key.push_back(static_cast<char>(std::tolower(c)));

        bool ok = true;
        if (key == "enabled") ok = ParseBool(value, comp.Enabled, outError);
        else if (key == "playing") ok = ParseBool(value, comp.Playing, outError);
        else if (key == "useclipplayback") ok = ParseBool(value, comp.UseClipPlayback, outError);
        else if (key == "mode")
        {
            int raw = 0;
            ok = ParseInt(value, raw, outError);
            if (ok) comp.Mode = static_cast<Components::AjianGaitModeId>(std::clamp(raw, 0, 6));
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
