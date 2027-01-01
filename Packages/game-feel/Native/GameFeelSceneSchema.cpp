#include "GameFeelSceneSchema.h"

#include "ECS/Component/ComponentFieldRegistry.h"
#include "ECS/Component/ComponentRegistry.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "GameFeelComponent.h"
#include "Scene/SceneSchemaRegistry.h"
#include "Scene/SceneValue.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::GameFeel
{
namespace
{

bool ParseFloatValue(std::string_view value, float& out, float minVal, float maxVal, std::string* outError)
{
    Scene::SceneValue v;
    if (!Scene::ParseValue(value, v, outError))
        return false;
    if (v.Kind == Scene::SceneValueKind::Float)
        return Scene::ClampFiniteFloat(static_cast<float>(v.FloatValue), out, minVal, maxVal, outError);
    if (v.Kind == Scene::SceneValueKind::Int)
        return Scene::ClampFiniteFloat(static_cast<float>(v.IntValue), out, minVal, maxVal, outError);
    if (outError)
        *outError = "Expected number";
    return false;
}

bool ParseIntValue(std::string_view value, int& out, std::string* outError)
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

class GameFeelSceneSchema final : public Scene::ISceneComponentSchema
{
public:
    std::string_view GetComponentName() const override { return "GameFeel"; }

    ECS::ComponentTypeId GetOwnedComponentType() const override
    {
        return ECS::GetComponentTypeId<Components::GameFeel>();
    }

    bool IsPresent(const ECS::World& world, ECS::EntityHandle entity) const override
    {
        return world.HasComponent<Components::GameFeel>(entity);
    }

    void Serialize(const ECS::World& world, ECS::EntityHandle entity,
                   const Scene::SceneWriteContext& /*ctx*/,
                   std::vector<std::string>& outLines) const override
    {
        const auto* comp = world.GetComponent<Components::GameFeel>(entity);
        if (!comp)
            return;

        outLines.push_back("GameFeel.preset = " + std::to_string(static_cast<int>(comp->Preset)));
        outLines.push_back("GameFeel.hitstopPolicy = " + std::to_string(static_cast<int>(comp->HitstopPolicy)));
        outLines.push_back("GameFeel.hitstopMs = " + Scene::FormatFloat(comp->HitstopMs));
        outLines.push_back("GameFeel.hitstopRecoveryMs = " + Scene::FormatFloat(comp->HitstopRecoveryMs));
        outLines.push_back("GameFeel.hitstopTimeScale = " + Scene::FormatFloat(comp->HitstopTimeScale));
        outLines.push_back("GameFeel.coyoteMs = " + Scene::FormatFloat(comp->CoyoteMs));
        outLines.push_back("GameFeel.bufferMs = " + Scene::FormatFloat(comp->BufferMs));
        outLines.push_back("GameFeel.springStiffness = " + Scene::FormatFloat(comp->SpringStiffness));
        outLines.push_back("GameFeel.springDamping = " + Scene::FormatFloat(comp->SpringDamping));
        outLines.push_back("GameFeel.minScale = " + Scene::FormatFloat(comp->MinScale));
        outLines.push_back("GameFeel.maxScale = " + Scene::FormatFloat(comp->MaxScale));
        outLines.push_back("GameFeel.shakeTrauma = " + Scene::FormatFloat(comp->ShakeTrauma));
        outLines.push_back("GameFeel.shakeAmplitude = " + Scene::FormatFloat(comp->ShakeAmplitude));
        outLines.push_back("GameFeel.shakeDecayPerSecond = " + Scene::FormatFloat(comp->ShakeDecayPerSecond));
        outLines.push_back("GameFeel.shakeFrequencyHz = " + Scene::FormatFloat(comp->ShakeFrequencyHz));
        outLines.push_back("GameFeel.recoilStiffness = " + Scene::FormatFloat(comp->RecoilStiffness));
        outLines.push_back("GameFeel.recoilDamping = " + Scene::FormatFloat(comp->RecoilDamping));
        outLines.push_back("GameFeel.flashDurationMs = " + Scene::FormatFloat(comp->FlashDurationMs));
        outLines.push_back(std::string("GameFeel.enabled = ") + (comp->Enabled ? "true" : "false"));
    }

    bool ApplyProperty(ECS::World& world, ECS::EntityHandle entity,
                       const Scene::SceneReadContext& ctx,
                       std::string_view property, std::string_view value,
                       std::string* outError) const override
    {
        Components::GameFeel comp{};
        Scene::CopyStoredComponent(comp, world.GetComponent<Components::GameFeel>(entity));

        std::string key;
        key.reserve(property.size());
        for (unsigned char c : property)
            key.push_back(static_cast<char>(std::tolower(c)));

        bool ok = true;
        if (key == "preset")
        {
            int raw = 0;
            ok = ParseIntValue(value, raw, outError);
            if (ok) comp.Preset = static_cast<GameFeelPreset>(std::clamp(raw, 0, 2));
        }
        else if (key == "hitstoppolicy")
        {
            int raw = 1;
            ok = ParseIntValue(value, raw, outError);
            if (ok) comp.HitstopPolicy = static_cast<HitstopStackPolicy>(std::clamp(raw, 0, 2));
        }
        else if (key == "hitstopms")
            ok = ParseFloatValue(value, comp.HitstopMs, 0.0f, 500.0f, outError);
        else if (key == "hitstoprecoveryms")
            ok = ParseFloatValue(value, comp.HitstopRecoveryMs, 0.0f, 500.0f, outError);
        else if (key == "hitstoptimescale")
            ok = ParseFloatValue(value, comp.HitstopTimeScale, 0.0f, 1.0f, outError);
        else if (key == "coyotems")
            ok = ParseFloatValue(value, comp.CoyoteMs, 0.0f, 500.0f, outError);
        else if (key == "bufferms")
            ok = ParseFloatValue(value, comp.BufferMs, 0.0f, 500.0f, outError);
        else if (key == "springstiffness")
            ok = ParseFloatValue(value, comp.SpringStiffness, 10.0f, 1200.0f, outError);
        else if (key == "springdamping")
            ok = ParseFloatValue(value, comp.SpringDamping, 0.5f, 120.0f, outError);
        else if (key == "minscale")
            ok = ParseFloatValue(value, comp.MinScale, 0.25f, 0.95f, outError);
        else if (key == "maxscale")
            ok = ParseFloatValue(value, comp.MaxScale, 1.05f, 4.0f, outError);
        else if (key == "shaketrauma")
            ok = ParseFloatValue(value, comp.ShakeTrauma, 0.0f, 1.0f, outError);
        else if (key == "shakeamplitude")
            ok = ParseFloatValue(value, comp.ShakeAmplitude, 0.0f, 2.0f, outError);
        else if (key == "shakedecaypersecond")
            ok = ParseFloatValue(value, comp.ShakeDecayPerSecond, 0.1f, 20.0f, outError);
        else if (key == "shakefrequencyhz")
            ok = ParseFloatValue(value, comp.ShakeFrequencyHz, 1.0f, 90.0f, outError);
        else if (key == "recoilstiffness")
            ok = ParseFloatValue(value, comp.RecoilStiffness, 10.0f, 1200.0f, outError);
        else if (key == "recoildamping")
            ok = ParseFloatValue(value, comp.RecoilDamping, 0.5f, 120.0f, outError);
        else if (key == "flashdurationms")
            ok = ParseFloatValue(value, comp.FlashDurationMs, 0.0f, 500.0f, outError);
        else if (key == "enabled")
        {
            Scene::SceneValue v;
            ok = Scene::ParseValue(value, v, outError);
            if (ok && v.Kind == Scene::SceneValueKind::Bool)
                comp.Enabled = v.BoolValue;
            else if (ok)
            {
                ok = false;
                if (outError)
                    *outError = "Expected true or false";
            }
        }
        else
            return Scene::ReportUnknownField(ctx, GetComponentName(), property, outError);

        if (!ok)
            return false;
        world.AddComponentImmediate(entity, comp);
        return true;
    }

    bool AddDefault(ECS::World& world, ECS::EntityHandle entity, std::string* /*outError*/) const override
    {
        world.AddComponentImmediate(entity, Components::GameFeel{});
        return true;
    }

    bool Remove(ECS::World& world, ECS::EntityHandle entity) const override
    {
        world.RemoveComponentImmediate<Components::GameFeel>(entity);
        return true;
    }
};

} // namespace

void RegisterGameFeelSceneSchemas()
{
    ECS::ComponentRegistry::RegisterComponent<Components::GameFeel>("GameFeel");
    const auto type = ECS::GetComponentTypeId<Components::GameFeel>();
    ECS::ComponentFieldRegistry::Register(type, ECS::GetReflectedFields<Components::GameFeel>(),
                                          ECS::ComponentTypeName<Components::GameFeel>());
    ECS::ComponentFieldRegistry::SetFieldRange(type, "HitstopMs", 0.0f, 500.0f);
    if (Scene::SceneSchemaRegistry::HasRegistered("GameFeel"))
        return;
    Scene::SceneSchemaRegistry::Register(std::make_unique<GameFeelSceneSchema>());
}

} // namespace GameEngine::GameFeel
