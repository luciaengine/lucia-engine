#include "IntertidalSceneSchema.h"

#include "IntertidalComponent.h"

#include "ECS/Component/ComponentRegistry.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "Scene/SceneSchemaRegistry.h"
#include "Scene/SceneValue.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <string>
#include <string_view>

namespace GameEngine::Intertidal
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
        return Scene::ClampFiniteFloat(static_cast<float>(v.FloatValue), out, -1.0e6f, 1.0e6f, outError);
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

class IntertidalWaterSceneSchema final : public Scene::ISceneComponentSchema
{
public:
    std::string_view GetComponentName() const override { return "IntertidalWater"; }

    ECS::ComponentTypeId GetOwnedComponentType() const override
    {
        return ECS::GetComponentTypeId<Components::IntertidalWater>();
    }

    bool IsPresent(const ECS::World& world, ECS::EntityHandle entity) const override
    {
        return world.HasComponent<Components::IntertidalWater>(entity);
    }

    void Serialize(const ECS::World& world,
                   ECS::EntityHandle entity,
                   const Scene::SceneWriteContext& /*ctx*/,
                   std::vector<std::string>& outLines) const override
    {
        const auto* c = world.GetComponent<Components::IntertidalWater>(entity);
        if (!c)
            return;

        auto pushBool = [&](const char* k, bool v) {
            outLines.push_back(std::string("IntertidalWater.") + k + " = " + (v ? "true" : "false"));
        };
        auto pushInt = [&](const char* k, int v) {
            outLines.push_back(std::string("IntertidalWater.") + k + " = " + std::to_string(v));
        };
        auto pushFloat = [&](const char* k, float v) {
            outLines.push_back(std::string("IntertidalWater.") + k + " = " + std::to_string(v));
        };

        pushBool("enabled", c->Enabled);
        pushBool("renderInSceneView", c->RenderInSceneView);
        pushBool("paused", c->Paused);
        pushBool("dayCycle", c->DayCycle);
        pushInt("mode", static_cast<int>(c->Mode));
        pushInt("solver", static_cast<int>(c->Solver));
        pushInt("quality", static_cast<int>(c->Quality));
        pushInt("viewMode", static_cast<int>(c->ViewMode));
        pushFloat("splitRatio", c->SplitRatio);
        pushFloat("playbackSpeed", c->PlaybackSpeed);
        pushFloat("resolutionScale", c->ResolutionScale);
        pushFloat("boundaryFeather", c->BoundaryFeather);
        pushFloat("seabedDepth", c->SeabedDepth);
        pushFloat("obstaclePadding", c->ObstaclePadding);
        pushBool("includeFoamOnObstacles", c->IncludeFoamOnObstacles);
        pushFloat("waterColorR", c->WaterColorR);
        pushFloat("waterColorG", c->WaterColorG);
        pushFloat("waterColorB", c->WaterColorB);
        pushFloat("waterClarity", c->WaterClarity);
        pushFloat("waterRipples", c->WaterRipples);
        pushFloat("waterReflections", c->WaterReflections);
        pushBool("useSceneLighting", c->UseSceneLighting);
        pushFloat("lightDirectionDeg", c->LightDirectionDeg);
        pushFloat("lightHeightDeg", c->LightHeightDeg);
        pushFloat("lightSun", c->LightSun);
        pushFloat("lightSky", c->LightSky);
        pushBool("useSceneWind", c->UseSceneWind);
        pushFloat("motionWaves", c->MotionWaves);
        pushFloat("motionApic", c->MotionApic);
        pushFloat("motionStiffness", c->MotionStiffness);
        pushFloat("motionViscosity", c->MotionViscosity);
        pushFloat("emissionAmount", c->EmissionAmount);
        pushFloat("emissionOpenSea", c->EmissionOpenSea);
        pushFloat("emissionShear", c->EmissionShear);
        pushFloat("emissionSpeed", c->EmissionSpeed);
        pushFloat("foamColorR", c->FoamColorR);
        pushFloat("foamColorG", c->FoamColorG);
        pushFloat("foamColorB", c->FoamColorB);
        pushFloat("foamCoverage", c->FoamCoverage);
        pushFloat("foamSize", c->FoamSize);
        pushFloat("foamBubbles", c->FoamBubbles);
        pushFloat("foamCohesion", c->FoamCohesion);
        pushFloat("foamLifetime", c->FoamLifetime);
        pushFloat("foamSpread", c->FoamSpread);
        pushFloat("bubblesBrightness", c->BubblesBrightness);
        pushFloat("bubblesRise", c->BubblesRise);
        pushFloat("bubblesLifetime", c->BubblesLifetime);
        pushFloat("sprayAmount", c->SprayAmount);
        pushFloat("spraySize", c->SpraySize);
        pushFloat("sprayDrag", c->SprayDrag);
        pushFloat("oceanHorizonMeters", c->OceanHorizonMeters);
        pushFloat("openSeaWaveHeight", c->OpenSeaWaveHeight);
        pushFloat("underwaterFogDensity", c->UnderwaterFogDensity);
        pushBool("followCamera", c->FollowCamera);
        pushBool("enableUnderwater", c->EnableUnderwater);
    }

    bool ApplyProperty(ECS::World& world,
                       ECS::EntityHandle entity,
                       const Scene::SceneReadContext& ctx,
                       std::string_view property,
                       std::string_view value,
                       std::string* outError) const override
    {
        Components::IntertidalWater comp{};
        if (const auto* existing = world.GetComponent<Components::IntertidalWater>(entity))
            comp = *existing;

        std::string key;
        key.reserve(property.size());
        for (char ch : property)
            key.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));

        bool ok = true;
        int intVal = 0;
        if (key == "enabled")
            ok = ParseBool(value, comp.Enabled, outError);
        else if (key == "renderinsceneview")
            ok = ParseBool(value, comp.RenderInSceneView, outError);
        else if (key == "paused")
            ok = ParseBool(value, comp.Paused, outError);
        else if (key == "daycycle")
            ok = ParseBool(value, comp.DayCycle, outError);
        else if (key == "mode")
        {
            ok = ParseInt(value, intVal, outError);
            if (ok)
                comp.Mode = static_cast<IntertidalMode>(std::clamp(intVal, 0, 2));
        }
        else if (key == "solver")
        {
            ok = ParseInt(value, intVal, outError);
            if (ok)
                comp.Solver = static_cast<IntertidalSolver>(std::clamp(intVal, 0, 2));
        }
        else if (key == "quality")
        {
            ok = ParseInt(value, intVal, outError);
            if (ok)
                comp.Quality = static_cast<IntertidalQuality>(std::clamp(intVal, 0, 4));
        }
        else if (key == "viewmode")
        {
            ok = ParseInt(value, intVal, outError);
            if (ok)
                comp.ViewMode = static_cast<IntertidalViewMode>(std::clamp(intVal, 0, 4));
        }
        else if (key == "splitratio")
            ok = ParseFloat(value, comp.SplitRatio, outError);
        else if (key == "playbackspeed")
            ok = ParseFloat(value, comp.PlaybackSpeed, outError);
        else if (key == "resolutionscale")
            ok = ParseFloat(value, comp.ResolutionScale, outError);
        else if (key == "boundaryfeather")
            ok = ParseFloat(value, comp.BoundaryFeather, outError);
        else if (key == "seabeddepth")
            ok = ParseFloat(value, comp.SeabedDepth, outError);
        else if (key == "obstaclepadding")
            ok = ParseFloat(value, comp.ObstaclePadding, outError);
        else if (key == "includefoamonobstacles")
            ok = ParseBool(value, comp.IncludeFoamOnObstacles, outError);
        else if (key == "watercolorr")
            ok = ParseFloat(value, comp.WaterColorR, outError);
        else if (key == "watercolorg")
            ok = ParseFloat(value, comp.WaterColorG, outError);
        else if (key == "watercolorb")
            ok = ParseFloat(value, comp.WaterColorB, outError);
        else if (key == "waterclarity")
            ok = ParseFloat(value, comp.WaterClarity, outError);
        else if (key == "waterripples")
            ok = ParseFloat(value, comp.WaterRipples, outError);
        else if (key == "waterreflections")
            ok = ParseFloat(value, comp.WaterReflections, outError);
        else if (key == "usescenelighting")
            ok = ParseBool(value, comp.UseSceneLighting, outError);
        else if (key == "lightdirectiondeg")
            ok = ParseFloat(value, comp.LightDirectionDeg, outError);
        else if (key == "lightheightdeg")
            ok = ParseFloat(value, comp.LightHeightDeg, outError);
        else if (key == "lightsun")
            ok = ParseFloat(value, comp.LightSun, outError);
        else if (key == "lightsky")
            ok = ParseFloat(value, comp.LightSky, outError);
        else if (key == "usescenewind")
            ok = ParseBool(value, comp.UseSceneWind, outError);
        else if (key == "motionwaves")
            ok = ParseFloat(value, comp.MotionWaves, outError);
        else if (key == "motionapic")
            ok = ParseFloat(value, comp.MotionApic, outError);
        else if (key == "motionstiffness")
            ok = ParseFloat(value, comp.MotionStiffness, outError);
        else if (key == "motionviscosity")
            ok = ParseFloat(value, comp.MotionViscosity, outError);
        else if (key == "emissionamount")
            ok = ParseFloat(value, comp.EmissionAmount, outError);
        else if (key == "emissionopensea")
            ok = ParseFloat(value, comp.EmissionOpenSea, outError);
        else if (key == "emissionshear")
            ok = ParseFloat(value, comp.EmissionShear, outError);
        else if (key == "emissionspeed")
            ok = ParseFloat(value, comp.EmissionSpeed, outError);
        else if (key == "foamcolorr")
            ok = ParseFloat(value, comp.FoamColorR, outError);
        else if (key == "foamcolorg")
            ok = ParseFloat(value, comp.FoamColorG, outError);
        else if (key == "foamcolorb")
            ok = ParseFloat(value, comp.FoamColorB, outError);
        else if (key == "foamcoverage")
            ok = ParseFloat(value, comp.FoamCoverage, outError);
        else if (key == "foamsize")
            ok = ParseFloat(value, comp.FoamSize, outError);
        else if (key == "foambubbles")
            ok = ParseFloat(value, comp.FoamBubbles, outError);
        else if (key == "foamcohesion")
            ok = ParseFloat(value, comp.FoamCohesion, outError);
        else if (key == "foamlifetime")
            ok = ParseFloat(value, comp.FoamLifetime, outError);
        else if (key == "foamspread")
            ok = ParseFloat(value, comp.FoamSpread, outError);
        else if (key == "bubblesbrightness")
            ok = ParseFloat(value, comp.BubblesBrightness, outError);
        else if (key == "bubblesrise")
            ok = ParseFloat(value, comp.BubblesRise, outError);
        else if (key == "bubbleslifetime")
            ok = ParseFloat(value, comp.BubblesLifetime, outError);
        else if (key == "sprayamount")
            ok = ParseFloat(value, comp.SprayAmount, outError);
        else if (key == "spraysize")
            ok = ParseFloat(value, comp.SpraySize, outError);
        else if (key == "spraydrag")
            ok = ParseFloat(value, comp.SprayDrag, outError);
        else if (key == "oceanhorizonmeters")
            ok = ParseFloat(value, comp.OceanHorizonMeters, outError);
        else if (key == "openseawaveheight")
            ok = ParseFloat(value, comp.OpenSeaWaveHeight, outError);
        else if (key == "underwaterfogdensity")
            ok = ParseFloat(value, comp.UnderwaterFogDensity, outError);
        else if (key == "followcamera")
            ok = ParseBool(value, comp.FollowCamera, outError);
        else if (key == "enableunderwater")
            ok = ParseBool(value, comp.EnableUnderwater, outError);
        else
            return Scene::ReportUnknownField(ctx, GetComponentName(), property, outError);

        if (!ok)
            return false;
        world.AddComponentImmediate(entity, comp);
        return true;
    }

    bool AddDefault(ECS::World& world, ECS::EntityHandle entity, std::string* /*outError*/) const override
    {
        world.AddComponentImmediate(entity, Components::IntertidalWater{});
        return true;
    }

    bool Remove(ECS::World& world, ECS::EntityHandle entity) const override
    {
        world.RemoveComponentImmediate<Components::IntertidalWater>(entity);
        return true;
    }
};

} // namespace

void RegisterIntertidalSceneSchemas()
{
    ECS::ComponentRegistry::RegisterComponent<Components::IntertidalWater>("IntertidalWater");
    if (Scene::SceneSchemaRegistry::HasRegistered("IntertidalWater"))
        return;
    Scene::SceneSchemaRegistry::Register(std::make_unique<IntertidalWaterSceneSchema>());
}

} // namespace GameEngine::Intertidal
