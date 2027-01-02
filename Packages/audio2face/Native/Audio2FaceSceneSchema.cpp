#include "Audio2FaceSceneSchema.h"

#include "Audio2FaceComponent.h"

#include "ECS/Component/ComponentRegistry.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "Scene/SceneSchemaRegistry.h"
#include "Scene/SceneValue.h"
#include "Types/StringUtils.h"

#include <algorithm>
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

        // Transport & Audio Input
        outLines.push_back(std::string("Audio2Face.enabled = ") + (comp->Enabled ? "true" : "false"));
        outLines.push_back(std::string("Audio2Face.playing = ") + (comp->Playing ? "true" : "false"));
        outLines.push_back(std::string("Audio2Face.looping = ") + (comp->Looping ? "true" : "false"));
        outLines.push_back(std::string("Audio2Face.useSyntheticSpeech = ") + (comp->UseSyntheticSpeech ? "true" : "false"));
        outLines.push_back(std::string("Audio2Face.driveChildFaceRig = ") + (comp->DriveChildFaceRig ? "true" : "false"));
        outLines.push_back("Audio2Face.playbackTime = " + Scene::FormatFloat(comp->PlaybackTime));
        outLines.push_back("Audio2Face.exportFps = " + Scene::FormatFloat(comp->ExportFps));
        outLines.push_back("Audio2Face.wavPath = " + Scene::FormatQuoted(comp->GetWavPathView()));
        outLines.push_back("Audio2Face.endpointUrl = " + Scene::FormatQuoted(comp->GetEndpointView()));

        // Skin Post-Processing
        outLines.push_back("Audio2Face.skinStrength = " + Scene::FormatFloat(comp->SkinStrength));
        outLines.push_back("Audio2Face.upperFaceStrength = " + Scene::FormatFloat(comp->UpperFaceStrength));
        outLines.push_back("Audio2Face.lowerFaceStrength = " + Scene::FormatFloat(comp->LowerFaceStrength));
        outLines.push_back("Audio2Face.upperFaceSmoothing = " + Scene::FormatFloat(comp->UpperFaceSmoothing));
        outLines.push_back("Audio2Face.lowerFaceSmoothing = " + Scene::FormatFloat(comp->LowerFaceSmoothing));
        outLines.push_back("Audio2Face.faceMaskLevel = " + Scene::FormatFloat(comp->FaceMaskLevel));
        outLines.push_back("Audio2Face.faceMaskSoftness = " + Scene::FormatFloat(comp->FaceMaskSoftness));
        outLines.push_back("Audio2Face.blinkStrength = " + Scene::FormatFloat(comp->BlinkStrength));
        outLines.push_back("Audio2Face.blinkOffset = " + Scene::FormatFloat(comp->BlinkOffset));
        outLines.push_back("Audio2Face.eyelidOpenOffset = " + Scene::FormatFloat(comp->EyelidOpenOffset));
        outLines.push_back("Audio2Face.lipOpenOffset = " + Scene::FormatFloat(comp->LipOpenOffset));

        // Tongue & Teeth
        outLines.push_back("Audio2Face.tongueStrength = " + Scene::FormatFloat(comp->TongueStrength));
        outLines.push_back("Audio2Face.tongueHeightOffset = " + Scene::FormatFloat(comp->TongueHeightOffset));
        outLines.push_back("Audio2Face.tongueDepthOffset = " + Scene::FormatFloat(comp->TongueDepthOffset));
        outLines.push_back("Audio2Face.lowerTeethStrength = " + Scene::FormatFloat(comp->LowerTeethStrength));
        outLines.push_back("Audio2Face.lowerTeethHeightOffset = " + Scene::FormatFloat(comp->LowerTeethHeightOffset));
        outLines.push_back("Audio2Face.lowerTeethDepthOffset = " + Scene::FormatFloat(comp->LowerTeethDepthOffset));

        // Eyes
        outLines.push_back("Audio2Face.eyeballsStrength = " + Scene::FormatFloat(comp->EyeballsStrength));
        outLines.push_back("Audio2Face.saccadeStrength = " + Scene::FormatFloat(comp->SaccadeStrength));
        outLines.push_back("Audio2Face.leftEyeRotOffsetX = " + Scene::FormatFloat(comp->LeftEyeRotOffsetX));
        outLines.push_back("Audio2Face.leftEyeRotOffsetY = " + Scene::FormatFloat(comp->LeftEyeRotOffsetY));
        outLines.push_back("Audio2Face.rightEyeRotOffsetX = " + Scene::FormatFloat(comp->RightEyeRotOffsetX));
        outLines.push_back("Audio2Face.rightEyeRotOffsetY = " + Scene::FormatFloat(comp->RightEyeRotOffsetY));
        outLines.push_back("Audio2Face.saccadeSeed = " + std::to_string(comp->SaccadeSeed));
        outLines.push_back("Audio2Face.blinkRatePerMin = " + Scene::FormatFloat(comp->BlinkRatePerMin));
        outLines.push_back(std::string("Audio2Face.enableMicroSaccades = ") + (comp->EnableMicroSaccades ? "true" : "false"));

        // Audio2Emotion Post-Processing + 10 Emotions
        outLines.push_back("Audio2Face.emotionStrength = " + Scene::FormatFloat(comp->EmotionStrength));
        outLines.push_back("Audio2Face.emotionContrast = " + Scene::FormatFloat(comp->EmotionContrast));
        outLines.push_back("Audio2Face.maxEmotions = " + std::to_string(comp->MaxEmotions));
        outLines.push_back("Audio2Face.liveBlendCoef = " + Scene::FormatFloat(comp->LiveBlendCoef));
        outLines.push_back("Audio2Face.liveTransitionTime = " + Scene::FormatFloat(comp->LiveTransitionTime));
        outLines.push_back(std::string("Audio2Face.enablePreferredEmotion = ") +
                           (comp->EnablePreferredEmotion ? "true" : "false"));
        outLines.push_back("Audio2Face.preferredEmotionStrength = " + Scene::FormatFloat(comp->PreferredEmotionStrength));

        outLines.push_back("Audio2Face.emotionAmazement = " + Scene::FormatFloat(comp->EmotionAmazement));
        outLines.push_back("Audio2Face.emotionAnger = " + Scene::FormatFloat(comp->EmotionAnger));
        outLines.push_back("Audio2Face.emotionCheekiness = " + Scene::FormatFloat(comp->EmotionCheekiness));
        outLines.push_back("Audio2Face.emotionDisgust = " + Scene::FormatFloat(comp->EmotionDisgust));
        outLines.push_back("Audio2Face.emotionFear = " + Scene::FormatFloat(comp->EmotionFear));
        outLines.push_back("Audio2Face.emotionGrief = " + Scene::FormatFloat(comp->EmotionGrief));
        outLines.push_back("Audio2Face.emotionJoy = " + Scene::FormatFloat(comp->EmotionJoy));
        outLines.push_back("Audio2Face.emotionOutOfBreath = " + Scene::FormatFloat(comp->EmotionOutOfBreath));
        outLines.push_back("Audio2Face.emotionPain = " + Scene::FormatFloat(comp->EmotionPain));
        outLines.push_back("Audio2Face.emotionSadness = " + Scene::FormatFloat(comp->EmotionSadness));

        // Blendshape Solver
        outLines.push_back("Audio2Face.gain = " + Scene::FormatFloat(comp->Gain));
        outLines.push_back("Audio2Face.regularizationL1 = " + Scene::FormatFloat(comp->RegularizationL1));
        outLines.push_back("Audio2Face.regularizationL2 = " + Scene::FormatFloat(comp->RegularizationL2));
        outLines.push_back("Audio2Face.symmetryCoupling = " + Scene::FormatFloat(comp->SymmetryCoupling));
        outLines.push_back("Audio2Face.temporalSmoothing = " + Scene::FormatFloat(comp->TemporalSmoothing));
        outLines.push_back("Audio2Face.templateBBSize = " + Scene::FormatFloat(comp->TemplateBBSize));
        outLines.push_back("Audio2Face.strengthLiveliness = " + Scene::FormatFloat(comp->StrengthLiveliness));
        outLines.push_back("Audio2Face.attackSmoothing = " + Scene::FormatFloat(comp->AttackSmoothing));
        outLines.push_back("Audio2Face.releaseSmoothing = " + Scene::FormatFloat(comp->ReleaseSmoothing));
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

        const std::string key = ToLowerAscii(property);

        bool ok = true;
        // Transport & Audio Input
        if (key == "enabled") ok = ParseBool(value, comp.Enabled, outError);
        else if (key == "playing") ok = ParseBool(value, comp.Playing, outError);
        else if (key == "looping") ok = ParseBool(value, comp.Looping, outError);
        else if (key == "usesyntheticspeech") ok = ParseBool(value, comp.UseSyntheticSpeech, outError);
        else if (key == "drivechildfacerig") ok = ParseBool(value, comp.DriveChildFaceRig, outError);
        else if (key == "playbacktime") ok = ParseFloat(value, comp.PlaybackTime, outError);
        else if (key == "exportfps") ok = ParseFloat(value, comp.ExportFps, outError);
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
        // Skin Post-Processing
        else if (key == "skinstrength") ok = ParseFloat(value, comp.SkinStrength, outError);
        else if (key == "upperfacestrength") ok = ParseFloat(value, comp.UpperFaceStrength, outError);
        else if (key == "lowerfacestrength") ok = ParseFloat(value, comp.LowerFaceStrength, outError);
        else if (key == "upperfacesmoothing") ok = ParseFloat(value, comp.UpperFaceSmoothing, outError);
        else if (key == "lowerfacesmoothing") ok = ParseFloat(value, comp.LowerFaceSmoothing, outError);
        else if (key == "facemasklevel") ok = ParseFloat(value, comp.FaceMaskLevel, outError);
        else if (key == "facemasksoftness") ok = ParseFloat(value, comp.FaceMaskSoftness, outError);
        else if (key == "blinkstrength") ok = ParseFloat(value, comp.BlinkStrength, outError);
        else if (key == "blinkoffset") ok = ParseFloat(value, comp.BlinkOffset, outError);
        else if (key == "eyelidopenoffset") ok = ParseFloat(value, comp.EyelidOpenOffset, outError);
        else if (key == "lipopenoffset") ok = ParseFloat(value, comp.LipOpenOffset, outError);
        // Tongue & Teeth
        else if (key == "tonguestrength") ok = ParseFloat(value, comp.TongueStrength, outError);
        else if (key == "tongueheightoffset") ok = ParseFloat(value, comp.TongueHeightOffset, outError);
        else if (key == "tonguedepthoffset") ok = ParseFloat(value, comp.TongueDepthOffset, outError);
        else if (key == "lowerteethstrength") ok = ParseFloat(value, comp.LowerTeethStrength, outError);
        else if (key == "lowerteethheightoffset") ok = ParseFloat(value, comp.LowerTeethHeightOffset, outError);
        else if (key == "lowerteethdepthoffset") ok = ParseFloat(value, comp.LowerTeethDepthOffset, outError);
        // Eyes
        else if (key == "eyeballsstrength") ok = ParseFloat(value, comp.EyeballsStrength, outError);
        else if (key == "saccadestrength") ok = ParseFloat(value, comp.SaccadeStrength, outError);
        else if (key == "lefteyerotoffsetx") ok = ParseFloat(value, comp.LeftEyeRotOffsetX, outError);
        else if (key == "lefteyerotoffsety") ok = ParseFloat(value, comp.LeftEyeRotOffsetY, outError);
        else if (key == "righteyerotoffsetx") ok = ParseFloat(value, comp.RightEyeRotOffsetX, outError);
        else if (key == "righteyerotoffsety") ok = ParseFloat(value, comp.RightEyeRotOffsetY, outError);
        else if (key == "saccadeseed")
        {
            ok = Scene::ParseInteger(value, comp.SaccadeSeed, outError);
            if (ok) comp.SaccadeSeed = std::clamp(comp.SaccadeSeed, 0, 4999);
        }
        else if (key == "blinkratepermin") ok = ParseFloat(value, comp.BlinkRatePerMin, outError);
        else if (key == "enablemicrosaccades") ok = ParseBool(value, comp.EnableMicroSaccades, outError);
        // Audio2Emotion Post-Processing + 10 Emotions
        else if (key == "emotionstrength" || key == "emotionblend") ok = ParseFloat(value, comp.EmotionStrength, outError);
        else if (key == "emotioncontrast") ok = ParseFloat(value, comp.EmotionContrast, outError);
        else if (key == "maxemotions")
        {
            ok = Scene::ParseInteger(value, comp.MaxEmotions, outError);
            if (ok) comp.MaxEmotions = std::clamp(comp.MaxEmotions, 1, 10);
        }
        else if (key == "liveblendcoef") ok = ParseFloat(value, comp.LiveBlendCoef, outError);
        else if (key == "livetransitiontime") ok = ParseFloat(value, comp.LiveTransitionTime, outError);
        else if (key == "enablepreferredemotion") ok = ParseBool(value, comp.EnablePreferredEmotion, outError);
        else if (key == "preferredemotionstrength") ok = ParseFloat(value, comp.PreferredEmotionStrength, outError);
        else if (key == "emotionamazement" || key == "emotionsurprise") ok = ParseFloat(value, comp.EmotionAmazement, outError);
        else if (key == "emotionanger") ok = ParseFloat(value, comp.EmotionAnger, outError);
        else if (key == "emotioncheekiness") ok = ParseFloat(value, comp.EmotionCheekiness, outError);
        else if (key == "emotiondisgust") ok = ParseFloat(value, comp.EmotionDisgust, outError);
        else if (key == "emotionfear") ok = ParseFloat(value, comp.EmotionFear, outError);
        else if (key == "emotiongrief") ok = ParseFloat(value, comp.EmotionGrief, outError);
        else if (key == "emotionjoy") ok = ParseFloat(value, comp.EmotionJoy, outError);
        else if (key == "emotionoutofbreath") ok = ParseFloat(value, comp.EmotionOutOfBreath, outError);
        else if (key == "emotionpain") ok = ParseFloat(value, comp.EmotionPain, outError);
        else if (key == "emotionsadness") ok = ParseFloat(value, comp.EmotionSadness, outError);
        else if (key == "emotionneutral")
        {
            // Legacy 6-axis neutral weight accepted for backward compatibility.
            float ignored = 0.0f;
            ok = ParseFloat(value, ignored, outError);
        }
        // Blendshape Solver
        else if (key == "gain") ok = ParseFloat(value, comp.Gain, outError);
        else if (key == "regularizationl1") ok = ParseFloat(value, comp.RegularizationL1, outError);
        else if (key == "regularizationl2") ok = ParseFloat(value, comp.RegularizationL2, outError);
        else if (key == "symmetrycoupling") ok = ParseFloat(value, comp.SymmetryCoupling, outError);
        else if (key == "temporalsmoothing") ok = ParseFloat(value, comp.TemporalSmoothing, outError);
        else if (key == "templatebbsize") ok = ParseFloat(value, comp.TemplateBBSize, outError);
        else if (key == "strengthliveliness") ok = ParseFloat(value, comp.StrengthLiveliness, outError);
        else if (key == "attacksmoothing") ok = ParseFloat(value, comp.AttackSmoothing, outError);
        else if (key == "releasesmoothing") ok = ParseFloat(value, comp.ReleaseSmoothing, outError);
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
