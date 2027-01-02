#include "Audio2FaceSceneSchema.h"

#include "Audio2FaceComponent.h"

#include "ECS/Component/ComponentRegistry.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "Scene/SceneSchemaRegistry.h"
#include "Scene/SceneValue.h"

#include <cctype>
#include <memory>
#include <string>
#include <string_view>

namespace GameEngine::Audio2Face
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

class Audio2FaceSceneSchema final : public Scene::ISceneComponentSchema
{
  public:
    std::string_view GetComponentName() const override { return "Audio2Face"; }

    ECS::ComponentTypeId GetOwnedComponentType() const override
    {
        return ECS::GetComponentTypeId<Components::Audio2Face>();
    }

    bool IsPresent(const ECS::World& world, ECS::EntityHandle entity) const override
    {
        return world.HasComponent<Components::Audio2Face>(entity);
    }

    void Serialize(const ECS::World& world,
                   ECS::EntityHandle entity,
                   const Scene::SceneWriteContext& /*ctx*/,
                   std::vector<std::string>& outLines) const override
    {
        const auto* comp = world.GetComponent<Components::Audio2Face>(entity);
        if (!comp)
            return;

        outLines.push_back(std::string("Audio2Face.enabled = ") + (comp->Enabled ? "true" : "false"));
        outLines.push_back(std::string("Audio2Face.useSyntheticSpeech = ") + (comp->UseSyntheticSpeech ? "true" : "false"));
        outLines.push_back(std::string("Audio2Face.driveChildFaceRig = ") + (comp->DriveChildFaceRig ? "true" : "false"));
        outLines.push_back(std::string("Audio2Face.enableMicroSaccades = ") + (comp->EnableMicroSaccades ? "true" : "false"));
        outLines.push_back("Audio2Face.gain = " + Scene::FormatFloat(comp->Gain));
        outLines.push_back("Audio2Face.attackSmoothing = " + Scene::FormatFloat(comp->AttackSmoothing));
        outLines.push_back("Audio2Face.releaseSmoothing = " + Scene::FormatFloat(comp->ReleaseSmoothing));
        outLines.push_back("Audio2Face.regularizationL2 = " + Scene::FormatFloat(comp->RegularizationL2));
        outLines.push_back("Audio2Face.symmetryCoupling = " + Scene::FormatFloat(comp->SymmetryCoupling));
        outLines.push_back("Audio2Face.blinkRatePerMin = " + Scene::FormatFloat(comp->BlinkRatePerMin));
        outLines.push_back("Audio2Face.emotionBlend = " + Scene::FormatFloat(comp->EmotionBlend));
        outLines.push_back("Audio2Face.emotionNeutral = " + Scene::FormatFloat(comp->EmotionNeutral));
        outLines.push_back("Audio2Face.emotionJoy = " + Scene::FormatFloat(comp->EmotionJoy));
        outLines.push_back("Audio2Face.emotionAnger = " + Scene::FormatFloat(comp->EmotionAnger));
        outLines.push_back("Audio2Face.emotionSadness = " + Scene::FormatFloat(comp->EmotionSadness));
        outLines.push_back("Audio2Face.emotionFear = " + Scene::FormatFloat(comp->EmotionFear));
        outLines.push_back("Audio2Face.emotionSurprise = " + Scene::FormatFloat(comp->EmotionSurprise));
        outLines.push_back("Audio2Face.wavPath = " + Scene::FormatQuoted(comp->GetWavPathView()));
        outLines.push_back("Audio2Face.endpointUrl = " + Scene::FormatQuoted(comp->GetEndpointView()));
    }

    bool ApplyProperty(ECS::World& world,
                       ECS::EntityHandle entity,
                       const Scene::SceneReadContext& ctx,
                       std::string_view property,
                       std::string_view value,
                       std::string* outError) const override
    {
        Components::Audio2Face comp{};
        Scene::CopyStoredComponent(comp, world.GetComponent<Components::Audio2Face>(entity));

        std::string key;
        key.reserve(property.size());
        for (unsigned char c : property)
            key.push_back(static_cast<char>(std::tolower(c)));

        bool ok = true;
        if (key == "enabled") ok = ParseBool(value, comp.Enabled, outError);
        else if (key == "usesyntheticspeech") ok = ParseBool(value, comp.UseSyntheticSpeech, outError);
        else if (key == "drivechildfacerig") ok = ParseBool(value, comp.DriveChildFaceRig, outError);
        else if (key == "enablemicrosaccades") ok = ParseBool(value, comp.EnableMicroSaccades, outError);
        else if (key == "gain") ok = ParseFloat(value, comp.Gain, outError);
        else if (key == "attacksmoothing") ok = ParseFloat(value, comp.AttackSmoothing, outError);
        else if (key == "releasesmoothing") ok = ParseFloat(value, comp.ReleaseSmoothing, outError);
        else if (key == "regularizationl2") ok = ParseFloat(value, comp.RegularizationL2, outError);
        else if (key == "symmetrycoupling") ok = ParseFloat(value, comp.SymmetryCoupling, outError);
        else if (key == "blinkratepermin") ok = ParseFloat(value, comp.BlinkRatePerMin, outError);
        else if (key == "emotionblend") ok = ParseFloat(value, comp.EmotionBlend, outError);
        else if (key == "emotionneutral") ok = ParseFloat(value, comp.EmotionNeutral, outError);
        else if (key == "emotionjoy") ok = ParseFloat(value, comp.EmotionJoy, outError);
        else if (key == "emotionanger") ok = ParseFloat(value, comp.EmotionAnger, outError);
        else if (key == "emotionsadness") ok = ParseFloat(value, comp.EmotionSadness, outError);
        else if (key == "emotionfear") ok = ParseFloat(value, comp.EmotionFear, outError);
        else if (key == "emotionsurprise") ok = ParseFloat(value, comp.EmotionSurprise, outError);
        else if (key == "wavpath")
        {
            std::string str;
            ok = ParseString(value, str, outError);
            if (ok) comp.SetWavPath(str);
        }
        else if (key == "endpointurl")
        {
            std::string str;
            ok = ParseString(value, str, outError);
            if (ok) comp.SetEndpoint(str);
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
        world.AddComponentImmediate(entity, Components::Audio2Face{});
        return true;
    }

    bool Remove(ECS::World& world, ECS::EntityHandle entity) const override
    {
        world.RemoveComponentImmediate<Components::Audio2Face>(entity);
        return true;
    }
};

} // namespace

void RegisterAudio2FaceSceneSchemas()
{
    ECS::ComponentRegistry::RegisterComponent<Components::Audio2Face>("Audio2Face");
    if (Scene::SceneSchemaRegistry::HasRegistered("Audio2Face"))
        return;
    Scene::SceneSchemaRegistry::Register(std::make_unique<Audio2FaceSceneSchema>());
}

} // namespace GameEngine::Audio2Face
