#include "NedoBakerSceneSchema.h"
#include "NedoBakerComponent.h"

#include "ECS/Component/ComponentRegistry.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "Scene/SceneSchemaRegistry.h"
#include "Scene/SceneValue.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::NedoBaker
{
namespace
{

std::string ToLowerAscii(std::string_view s)
{
    std::string out(s);
    std::transform(out.begin(), out.end(), out.begin(),
                   [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    return out;
}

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

void CopyCString(char* dst, std::size_t dstSize, std::string_view raw)
{
    if (dstSize == 0)
        return;
    std::string text(raw);
    Scene::SceneValue v;
    if (Scene::ParseValue(raw, v, nullptr) && v.Kind == Scene::SceneValueKind::String)
        text = v.StringValue;
    const std::size_t n = std::min(text.size(), dstSize - 1u);
    std::memcpy(dst, text.data(), n);
    dst[n] = '\0';
}

class NedoBakerSceneSchema final : public Scene::ISceneComponentSchema
{
  public:
    std::string_view GetComponentName() const override { return "NedoBaker"; }

    ECS::ComponentTypeId GetOwnedComponentType() const override
    {
        return ECS::GetComponentTypeId<Components::NedoBaker>();
    }

    bool IsPresent(const ECS::World& world, ECS::EntityHandle entity) const override
    {
        return world.HasComponent<Components::NedoBaker>(entity);
    }

    void Serialize(const ECS::World& world,
                   ECS::EntityHandle entity,
                   const Scene::SceneWriteContext& /*ctx*/,
                   std::vector<std::string>& outLines) const override
    {
        const auto* comp = world.GetComponent<Components::NedoBaker>(entity);
        if (!comp)
            return;
        outLines.push_back("NedoBaker.preset = " + std::to_string(static_cast<int>(comp->Preset)));
        outLines.push_back("NedoBaker.checkpoint = " + std::to_string(static_cast<int>(comp->Checkpoint)));
        outLines.push_back("NedoBaker.precision = " + std::to_string(static_cast<int>(comp->Precision)));
        outLines.push_back("NedoBaker.deterministic = " + std::string(comp->Deterministic ? "true" : "false"));
        outLines.push_back("NedoBaker.loopPlayback = " + std::string(comp->LoopPlayback ? "true" : "false"));
        outLines.push_back("NedoBaker.playing = " + std::string(comp->Playing ? "true" : "false"));
        outLines.push_back("NedoBaker.castsShadows = " + std::string(comp->CastsShadows ? "true" : "false"));
        outLines.push_back("NedoBaker.playbackSpeed = " + Scene::FormatFloat(comp->PlaybackSpeed));
        outLines.push_back("NedoBaker.currentFrame = " + Scene::FormatFloat(comp->CurrentFrame));
        outLines.push_back("NedoBaker.fps = " + Scene::FormatFloat(comp->Fps));
        if (comp->CustomScenePath[0] != '\0')
            outLines.push_back("NedoBaker.customScenePath = " + std::string(comp->CustomScenePath));
        if (comp->LastOutputDir[0] != '\0')
            outLines.push_back("NedoBaker.lastOutputDir = " + std::string(comp->LastOutputDir));
    }

    bool ApplyProperty(ECS::World& world,
                       ECS::EntityHandle entity,
                       const Scene::SceneReadContext& ctx,
                       std::string_view property,
                       std::string_view value,
                       std::string* outError) const override
    {
        Components::NedoBaker comp = world.HasComponent<Components::NedoBaker>(entity)
                                         ? *world.GetComponent<Components::NedoBaker>(entity)
                                         : Components::NedoBaker{};
        const std::string key = ToLowerAscii(property);
        bool ok = true;
        int intVal = 0;
        if (key == "preset")
        {
            ok = ParseInt(value, intVal, outError);
            if (ok)
                comp.Preset = static_cast<Components::NedoPresetId>(std::clamp(intVal, 0, 4));
        }
        else if (key == "checkpoint")
        {
            ok = ParseInt(value, intVal, outError);
            if (ok)
                comp.Checkpoint = static_cast<Components::NedoCheckpointId>(std::clamp(intVal, 0, 1));
        }
        else if (key == "precision")
        {
            ok = ParseInt(value, intVal, outError);
            if (ok)
                comp.Precision = static_cast<Components::NedoPrecisionId>(std::clamp(intVal, 0, 1));
        }
        else if (key == "deterministic")
        {
            ok = ParseBool(value, comp.Deterministic, outError);
        }
        else if (key == "loopplayback")
        {
            ok = ParseBool(value, comp.LoopPlayback, outError);
        }
        else if (key == "playing")
        {
            ok = ParseBool(value, comp.Playing, outError);
        }
        else if (key == "castsshadows")
        {
            ok = ParseBool(value, comp.CastsShadows, outError);
        }
        else if (key == "playbackspeed")
        {
            ok = ParseFloat(value, comp.PlaybackSpeed, outError);
        }
        else if (key == "currentframe")
        {
            ok = ParseFloat(value, comp.CurrentFrame, outError);
        }
        else if (key == "fps")
        {
            ok = ParseFloat(value, comp.Fps, outError);
        }
        else if (key == "customscenepath")
        {
            CopyCString(comp.CustomScenePath, sizeof(comp.CustomScenePath), value);
        }
        else if (key == "lastoutputdir")
        {
            CopyCString(comp.LastOutputDir, sizeof(comp.LastOutputDir), value);
        }
        else
        {
            return Scene::ReportUnknownField(ctx, GetComponentName(), property, outError);
        }

        if (!ok)
            return false;
        world.AddComponentImmediate(entity, comp);
        return true;
    }

    bool AddDefault(ECS::World& world, ECS::EntityHandle entity, std::string* /*outError*/) const override
    {
        world.AddComponentImmediate(entity, Components::NedoBaker{});
        return true;
    }

    bool Remove(ECS::World& world, ECS::EntityHandle entity) const override
    {
        world.RemoveComponentImmediate<Components::NedoBaker>(entity);
        return true;
    }
};

} // namespace

void RegisterNedoBakerSceneSchema()
{
    ECS::ComponentRegistry::RegisterComponent<Components::NedoBaker>("NedoBaker");
    if (Scene::SceneSchemaRegistry::HasRegistered("NedoBaker"))
        return;
    Scene::SceneSchemaRegistry::Register(std::make_unique<NedoBakerSceneSchema>());
}

} // namespace GameEngine::NedoBaker
