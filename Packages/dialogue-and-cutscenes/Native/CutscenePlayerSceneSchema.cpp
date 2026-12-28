#include "CutscenePlayerSceneSchema.h"

#include "CutscenePlayerComponent.h"
#include "DialogueComponent.h"
#include "ECS/Component/ComponentRegistry.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "Scene/SceneSchemaRegistry.h"
#include "Scene/SceneValue.h"

#include <cctype>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::DialogueAndCutscenes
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

bool ParseString(std::string_view value, std::string& out, std::string* outError)
{
    Scene::SceneValue v;
    if (!Scene::ParseValue(value, v, outError))
        return false;
    if (v.Kind == Scene::SceneValueKind::String || v.Kind == Scene::SceneValueKind::Identifier)
    {
        out = std::move(v.StringValue);
        return true;
    }
    if (outError)
        *outError = "Expected string";
    return false;
}

bool ParseUint64(std::string_view value, std::uint64_t& out, std::string* outError)
{
    std::string text;
    if (!ParseString(value, text, nullptr))
    {
        Scene::SceneValue v;
        if (!Scene::ParseValue(value, v, outError))
            return false;
        if (v.Kind == Scene::SceneValueKind::Int && v.IntValue >= 0)
        {
            out = static_cast<std::uint64_t>(v.IntValue);
            return true;
        }
        if (outError)
            *outError = "Expected unsigned integer";
        return false;
    }
    try
    {
        std::size_t idx = 0;
        const std::uint64_t parsed = std::stoull(text, &idx, 10);
        if (idx != text.size())
        {
            if (outError)
                *outError = "Expected unsigned integer";
            return false;
        }
        out = parsed;
        return true;
    }
    catch (...)
    {
        if (outError)
            *outError = "Expected unsigned integer";
        return false;
    }
}

class CutscenePlayerSceneSchema final : public Scene::ISceneComponentSchema
{
public:
    std::string_view GetComponentName() const override { return "CutscenePlayer"; }

    ECS::ComponentTypeId GetOwnedComponentType() const override
    {
        return ECS::GetComponentTypeId<Components::CutscenePlayer>();
    }

    bool IsPresent(const ECS::World& world, ECS::EntityHandle entity) const override
    {
        return world.HasComponent<Components::CutscenePlayer>(entity);
    }

    void Serialize(const ECS::World& world, ECS::EntityHandle entity,
                   const Scene::SceneWriteContext& /*ctx*/,
                   std::vector<std::string>& outLines) const override
    {
        const auto* comp = world.GetComponent<Components::CutscenePlayer>(entity);
        if (!comp)
            return;

        outLines.push_back(std::string("CutscenePlayer.playing = ") + (comp->Playing ? "true" : "false"));
        outLines.push_back(std::string("CutscenePlayer.looping = ") + (comp->Looping ? "true" : "false"));
        outLines.push_back("CutscenePlayer.currentTimeSec = " + Scene::FormatFloat(comp->CurrentTimeSec));
        outLines.push_back("CutscenePlayer.durationSec = " + Scene::FormatFloat(comp->DurationSec));
        outLines.push_back("CutscenePlayer.playbackRate = " + Scene::FormatFloat(comp->PlaybackRate));
        outLines.push_back("CutscenePlayer.cutsceneId = \"" +
                           std::string(ReadFixedString(comp->CutsceneId, sizeof(comp->CutsceneId))) + "\"");
        outLines.push_back("CutscenePlayer.targetEntityBits = \"" +
                           std::to_string(comp->TargetEntityBits) + "\"");
    }

    bool ApplyProperty(ECS::World& world, ECS::EntityHandle entity,
                       const Scene::SceneReadContext& ctx,
                       std::string_view property, std::string_view value,
                       std::string* outError) const override
    {
        Components::CutscenePlayer comp{};
        Scene::CopyStoredComponent(comp, world.GetComponent<Components::CutscenePlayer>(entity));

        std::string key;
        key.reserve(property.size());
        for (unsigned char c : property)
            key.push_back(static_cast<char>(std::tolower(c)));

        bool ok = true;
        if (key == "playing")
            ok = ParseBool(value, comp.Playing, outError);
        else if (key == "looping")
            ok = ParseBool(value, comp.Looping, outError);
        else if (key == "currenttimesec")
            ok = ParseFloatValue(value, comp.CurrentTimeSec, 0.0f, 86400.0f, outError);
        else if (key == "durationsec")
            ok = ParseFloatValue(value, comp.DurationSec, 0.0f, 86400.0f, outError);
        else if (key == "playbackrate")
            ok = ParseFloatValue(value, comp.PlaybackRate, 0.0f, 16.0f, outError);
        else if (key == "cutsceneid")
        {
            std::string str;
            ok = ParseString(value, str, outError);
            if (ok)
                CopyFixedString(comp.CutsceneId, str);
        }
        else if (key == "targetentitybits")
            ok = ParseUint64(value, comp.TargetEntityBits, outError);
        else
            return Scene::ReportUnknownField(ctx, GetComponentName(), property, outError);

        if (!ok)
            return false;
        world.AddComponentImmediate(entity, comp);
        return true;
    }

    bool AddDefault(ECS::World& world, ECS::EntityHandle entity, std::string* /*outError*/) const override
    {
        world.AddComponentImmediate(entity, Components::CutscenePlayer{});
        return true;
    }

    bool Remove(ECS::World& world, ECS::EntityHandle entity) const override
    {
        world.RemoveComponentImmediate<Components::CutscenePlayer>(entity);
        return true;
    }
};

} // namespace

void RegisterCutscenePlayerSceneSchemas()
{
    ECS::ComponentRegistry::RegisterComponent<Components::CutscenePlayer>("CutscenePlayer");
    if (Scene::SceneSchemaRegistry::HasRegistered("CutscenePlayer"))
        return;
    Scene::SceneSchemaRegistry::Register(std::make_unique<CutscenePlayerSceneSchema>());
}

} // namespace GameEngine::DialogueAndCutscenes
