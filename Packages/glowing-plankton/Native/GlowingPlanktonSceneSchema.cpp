#include "GlowingPlanktonSceneSchema.h"

#include "GlowingPlanktonComponent.h"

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

namespace GameEngine::GlowingPlankton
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

class GlowingPlanktonSceneSchema final : public Scene::ISceneComponentSchema
{
public:
    std::string_view GetComponentName() const override { return "GlowingPlankton"; }

    ECS::ComponentTypeId GetOwnedComponentType() const override
    {
        return ECS::GetComponentTypeId<Components::GlowingPlankton>();
    }

    bool IsPresent(const ECS::World& world, ECS::EntityHandle entity) const override
    {
        return world.HasComponent<Components::GlowingPlankton>(entity);
    }

    void Serialize(const ECS::World& world,
                   ECS::EntityHandle entity,
                   const Scene::SceneWriteContext& /*ctx*/,
                   std::vector<std::string>& outLines) const override
    {
        const auto* c = world.GetComponent<Components::GlowingPlankton>(entity);
        if (!c)
            return;

        auto pushBool = [&](const char* k, bool v) {
            outLines.push_back(std::string("GlowingPlankton.") + k + " = " + (v ? "true" : "false"));
        };
        auto pushInt = [&](const char* k, int v) {
            outLines.push_back(std::string("GlowingPlankton.") + k + " = " + std::to_string(v));
        };
        auto pushFloat = [&](const char* k, float v) {
            outLines.push_back(std::string("GlowingPlankton.") + k + " = " + std::to_string(v));
        };

        pushBool("enabled", c->Enabled);
        pushBool("renderInSceneView", c->RenderInSceneView);
        pushBool("paused", c->Paused);
        pushBool("welcomeSwirl", c->WelcomeSwirl);
        pushInt("quality", static_cast<int>(c->Quality));
        pushInt("activity", static_cast<int>(c->Activity));
        pushFloat("playbackSpeed", c->PlaybackSpeed);
        pushFloat("resolutionScale", c->ResolutionScale);

        pushFloat("glowColorR", c->GlowColorR);
        pushFloat("glowColorG", c->GlowColorG);
        pushFloat("glowColorB", c->GlowColorB);
        pushFloat("glowIntensity", c->GlowIntensity);
        pushFloat("flashDuration", c->FlashDuration);
        pushFloat("afterglowDuration", c->AfterglowDuration);
        pushFloat("reserveRefillSeconds", c->ReserveRefillSeconds);
        pushFloat("particleGain", c->ParticleGain);
        pushFloat("filamentDensity", c->FilamentDensity);

        pushFloat("swellScale", c->SwellScale);
        pushFloat("interactiveWaveScale", c->InteractiveWaveScale);
        pushFloat("hollowDepth", c->HollowDepth);
        pushFloat("waveDamping", c->WaveDamping);
        pushFloat("vorticityStrength", c->VorticityStrength);
        pushFloat("rollerStrength", c->RollerStrength);
        pushInt("fishCount", c->FishCount);
        pushFloat("fishFleeRadius", c->FishFleeRadius);

        pushBool("includeSky", c->IncludeSky);
        pushBool("upstreamFilmicLook", c->UpstreamFilmicLook);
        pushFloat("exposure", c->Exposure);
        pushFloat("bloomStrength", c->BloomStrength);
        pushFloat("milkyWayIntensity", c->MilkyWayIntensity);
        pushFloat("starBrightness", c->StarBrightness);
        pushFloat("coastalLampsIntensity", c->CoastalLampsIntensity);
        pushFloat("waterAbsorption", c->WaterAbsorption);

        pushBool("enableAudio", c->EnableAudio);
        pushFloat("masterVolume", c->MasterVolume);
        pushFloat("ambienceVolume", c->AmbienceVolume);
        pushFloat("interactionVolume", c->InteractionVolume);
    }

    bool ApplyProperty(ECS::World& world,
                       ECS::EntityHandle entity,
                       const Scene::SceneReadContext& ctx,
                       std::string_view property,
                       std::string_view value,
                       std::string* outError) const override
    {
        Components::GlowingPlankton comp{};
        if (const auto* existing = world.GetComponent<Components::GlowingPlankton>(entity))
            comp = *existing;

        std::string key;
        key.reserve(property.size());
        for (char ch : property)
            key.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));

        bool ok = true;
        int intVal = 0;
        if (key == "enabled") ok = ParseBool(value, comp.Enabled, outError);
        else if (key == "renderinsceneview") ok = ParseBool(value, comp.RenderInSceneView, outError);
        else if (key == "paused") ok = ParseBool(value, comp.Paused, outError);
        else if (key == "welcomeswirl") ok = ParseBool(value, comp.WelcomeSwirl, outError);
        else if (key == "quality")
        {
            ok = ParseInt(value, intVal, outError);
            if (ok) comp.Quality = static_cast<QualityTier>(std::clamp(intVal, 0, 1));
        }
        else if (key == "activity")
        {
            ok = ParseInt(value, intVal, outError);
            if (ok) comp.Activity = static_cast<AmbientActivity>(std::clamp(intVal, 0, 2));
        }
        else if (key == "playbackspeed") ok = ParseFloat(value, comp.PlaybackSpeed, outError);
        else if (key == "resolutionscale") ok = ParseFloat(value, comp.ResolutionScale, outError);
        else if (key == "glowcolorr") ok = ParseFloat(value, comp.GlowColorR, outError);
        else if (key == "glowcolorg") ok = ParseFloat(value, comp.GlowColorG, outError);
        else if (key == "glowcolorb") ok = ParseFloat(value, comp.GlowColorB, outError);
        else if (key == "glowintensity") ok = ParseFloat(value, comp.GlowIntensity, outError);
        else if (key == "flashduration") ok = ParseFloat(value, comp.FlashDuration, outError);
        else if (key == "afterglowduration") ok = ParseFloat(value, comp.AfterglowDuration, outError);
        else if (key == "reserverefillseconds") ok = ParseFloat(value, comp.ReserveRefillSeconds, outError);
        else if (key == "particlegain") ok = ParseFloat(value, comp.ParticleGain, outError);
        else if (key == "filamentdensity") ok = ParseFloat(value, comp.FilamentDensity, outError);
        else if (key == "swellscale") ok = ParseFloat(value, comp.SwellScale, outError);
        else if (key == "interactivewavescale") ok = ParseFloat(value, comp.InteractiveWaveScale, outError);
        else if (key == "hollowdepth") ok = ParseFloat(value, comp.HollowDepth, outError);
        else if (key == "wavedamping") ok = ParseFloat(value, comp.WaveDamping, outError);
        else if (key == "vorticitystrength") ok = ParseFloat(value, comp.VorticityStrength, outError);
        else if (key == "rollerstrength") ok = ParseFloat(value, comp.RollerStrength, outError);
        else if (key == "fishcount")
        {
            ok = ParseInt(value, intVal, outError);
            if (ok) comp.FishCount = std::clamp(intVal, 0, 3);
        }
        else if (key == "fishfleeradius") ok = ParseFloat(value, comp.FishFleeRadius, outError);
        else if (key == "includesky") ok = ParseBool(value, comp.IncludeSky, outError);
        else if (key == "upstreamfilmiclook") ok = ParseBool(value, comp.UpstreamFilmicLook, outError);
        else if (key == "exposure") ok = ParseFloat(value, comp.Exposure, outError);
        else if (key == "bloomstrength") ok = ParseFloat(value, comp.BloomStrength, outError);
        else if (key == "milkywayintensity") ok = ParseFloat(value, comp.MilkyWayIntensity, outError);
        else if (key == "starbrightness") ok = ParseFloat(value, comp.StarBrightness, outError);
        else if (key == "coastallampsintensity") ok = ParseFloat(value, comp.CoastalLampsIntensity, outError);
        else if (key == "waterabsorption") ok = ParseFloat(value, comp.WaterAbsorption, outError);
        else if (key == "enableaudio") ok = ParseBool(value, comp.EnableAudio, outError);
        else if (key == "mastervolume") ok = ParseFloat(value, comp.MasterVolume, outError);
        else if (key == "ambiencevolume") ok = ParseFloat(value, comp.AmbienceVolume, outError);
        else if (key == "interactionvolume") ok = ParseFloat(value, comp.InteractionVolume, outError);
        else return Scene::ReportUnknownField(ctx, GetComponentName(), property, outError);

        if (!ok)
            return false;
        world.AddComponentImmediate(entity, comp);
        return true;
    }

    bool AddDefault(ECS::World& world, ECS::EntityHandle entity, std::string* /*outError*/) const override
    {
        world.AddComponentImmediate(entity, Components::GlowingPlankton{});
        return true;
    }

    bool Remove(ECS::World& world, ECS::EntityHandle entity) const override
    {
        world.RemoveComponentImmediate<Components::GlowingPlankton>(entity);
        return true;
    }
};

} // namespace

void RegisterGlowingPlanktonSceneSchemas()
{
    ECS::ComponentRegistry::RegisterComponent<Components::GlowingPlankton>("GlowingPlankton");
    if (Scene::SceneSchemaRegistry::HasRegistered("GlowingPlankton"))
        return;
    Scene::SceneSchemaRegistry::Register(std::make_unique<GlowingPlanktonSceneSchema>());
}

} // namespace GameEngine::GlowingPlankton
