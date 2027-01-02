#include "CrayonCharacterSceneSchema.h"

#include "CrayonCharacterComponent.h"
#include "CrayonCharacterPreset.h"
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

namespace GameEngine::CrayonHumans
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

bool ParseClampedU8(std::string_view value, std::uint8_t& out, int maxValue, std::string* outError)
{
    Scene::SceneValue v;
    if (!Scene::ParseValue(value, v, outError))
        return false;
    int raw = 0;
    if (v.Kind == Scene::SceneValueKind::Int)
        raw = static_cast<int>(v.IntValue);
    else if (v.Kind == Scene::SceneValueKind::Float)
        raw = static_cast<int>(std::llround(v.FloatValue));
    else
    {
        if (outError) *outError = "Expected integer";
        return false;
    }
    out = static_cast<std::uint8_t>(std::clamp(raw, 0, maxValue));
    return true;
}

class CrayonCharacterSceneSchema final : public Scene::ISceneComponentSchema
{
  public:
    std::string_view GetComponentName() const override { return "CrayonCharacter"; }

    ECS::ComponentTypeId GetOwnedComponentType() const override
    {
        return ECS::GetComponentTypeId<Components::CrayonCharacter>();
    }

    bool IsPresent(const ECS::World& world, ECS::EntityHandle entity) const override
    {
        return world.HasComponent<Components::CrayonCharacter>(entity);
    }

    void Serialize(const ECS::World& world,
                   ECS::EntityHandle entity,
                   const Scene::SceneWriteContext& /*ctx*/,
                   std::vector<std::string>& outLines) const override
    {
        const auto* c = world.GetComponent<Components::CrayonCharacter>(entity);
        if (!c)
            return;
        auto emitBool = [&](const char* name, bool v) {
            outLines.push_back(std::string("CrayonCharacter.") + name + " = " + (v ? "true" : "false"));
        };
        auto emitU8 = [&](const char* name, std::uint8_t v) {
            outLines.push_back(std::string("CrayonCharacter.") + name + " = " + std::to_string(v));
        };
        auto emitFloat = [&](const char* name, float v) {
            outLines.push_back(std::string("CrayonCharacter.") + name + " = " + Scene::FormatFloat(v));
        };

        emitBool("enabled", c->Enabled);
        emitBool("animatePreview", c->AnimatePreview);
        emitBool("loopAnimation", c->LoopAnimation);
        emitBool("mirrorPose", c->MirrorPose);
        emitBool("requiresAttribution", c->RequiresAttribution);
        emitBool("showSkeleton", c->ShowSkeleton);
        emitBool("movingHair", c->MovingHair);
        emitBool("movingCloth", c->MovingCloth);

        emitU8("archetypeIndex", c->ArchetypeIndex);
        emitU8("baseBuild", c->BaseBuild);
        emitU8("sourceRestPose", c->SourceRestPose);
        emitU8("targetRestPose", c->TargetRestPose);
        emitU8("displayMode", c->DisplayMode);
        emitU8("shadingStyle", c->ShadingStyle);
        emitU8("skinTonePreset", c->SkinTonePreset);
        emitU8("lodQuality", c->LodQuality);
        emitU8("expressionPreset", c->ExpressionPreset);
        emitU8("hairStyle", c->HairStyle);
        emitU8("outfitLook", c->OutfitLook);
        emitU8("topGarment", c->TopGarment);
        emitU8("bottomGarment", c->BottomGarment);
        emitU8("footwear", c->Footwear);
        emitU8("fabricType", c->FabricType);
        emitU8("previewPose", c->PreviewPose);
        emitU8("exportFormat", c->ExportFormat);
        emitU8("cameraFocus", c->CameraFocus);

        emitFloat("previewSpeed", c->PreviewSpeed);
        emitFloat("scrubTime", c->ScrubTime);
        emitFloat("age", c->Age);
        emitFloat("weight", c->Weight);
        emitFloat("muscle", c->Muscle);

        emitFloat("heightMeters", c->HeightMeters);
        emitFloat("headScale", c->HeadScale);
        emitFloat("neckLength", c->NeckLength);
        emitFloat("shoulderWidth", c->ShoulderWidth);
        emitFloat("chestDepth", c->ChestDepth);
        emitFloat("waistWidth", c->WaistWidth);
        emitFloat("hipWidth", c->HipWidth);
        emitFloat("armLength", c->ArmLength);
        emitFloat("legLength", c->LegLength);
        emitFloat("limbBulk", c->LimbBulk);
        emitFloat("handFootScale", c->HandFootScale);

        emitFloat("browHeight", c->BrowHeight);
        emitFloat("browTilt", c->BrowTilt);
        emitFloat("eyeSize", c->EyeSize);
        emitFloat("eyeSpacing", c->EyeSpacing);
        emitFloat("noseLength", c->NoseLength);
        emitFloat("noseWidth", c->NoseWidth);
        emitFloat("cheekFullness", c->CheekFullness);
        emitFloat("jawWidth", c->JawWidth);
        emitFloat("mouthWidth", c->MouthWidth);
        emitFloat("mouthSmile", c->MouthSmile);
        emitFloat("tongueOut", c->TongueOut);
        emitFloat("expressionStrength", c->ExpressionStrength);

        emitFloat("rimIntensity", c->RimIntensity);
        emitFloat("hatchDensity", c->HatchDensity);

        emitFloat("hairLength", c->HairLength);
        emitFloat("hairVolume", c->HairVolume);
        emitFloat("hairCurl", c->HairCurl);
        emitFloat("hairStiffness", c->HairStiffness);
        emitFloat("hairGravity", c->HairGravity);

        emitFloat("garmentFit", c->GarmentFit);
        emitFloat("clothStiffness", c->ClothStiffness);
        emitFloat("clothDrape", c->ClothDrape);
        emitFloat("clothDamping", c->ClothDamping);
        emitFloat("clothWindStrength", c->ClothWindStrength);
        emitFloat("clothWindDirectionDeg", c->ClothWindDirectionDeg);
    }

    bool ApplyProperty(ECS::World& world,
                       ECS::EntityHandle entity,
                       const Scene::SceneReadContext& ctx,
                       std::string_view property,
                       std::string_view value,
                       std::string* outError) const override
    {
        Components::CrayonCharacter c{};
        Scene::CopyStoredComponent(c, world.GetComponent<Components::CrayonCharacter>(entity));

        const std::string key = ToLowerAscii(property);
        const int maxArchetype = static_cast<int>(GetBuiltInCrayonPresets().size()) - 1;
        const int maxSkinTone = static_cast<int>(GetBuiltInCrayonSkinTones().size()) - 1;
        const int maxClip = static_cast<int>(GetBuiltInCrayonMotionClips().size()) - 1;

        bool ok = true;
        if (key == "enabled") ok = ParseBool(value, c.Enabled, outError);
        else if (key == "animatepreview") ok = ParseBool(value, c.AnimatePreview, outError);
        else if (key == "loopanimation") ok = ParseBool(value, c.LoopAnimation, outError);
        else if (key == "mirrorpose") ok = ParseBool(value, c.MirrorPose, outError);
        else if (key == "requiresattribution") ok = ParseBool(value, c.RequiresAttribution, outError);
        else if (key == "showskeleton") ok = ParseBool(value, c.ShowSkeleton, outError);
        else if (key == "movinghair") ok = ParseBool(value, c.MovingHair, outError);
        else if (key == "movingcloth") ok = ParseBool(value, c.MovingCloth, outError);
        else if (key == "archetypeindex") ok = ParseClampedU8(value, c.ArchetypeIndex, maxArchetype, outError);
        else if (key == "basebuild") ok = ParseClampedU8(value, c.BaseBuild, 2, outError);
        else if (key == "sourcerestpose") ok = ParseClampedU8(value, c.SourceRestPose, 1, outError);
        else if (key == "targetrestpose") ok = ParseClampedU8(value, c.TargetRestPose, 1, outError);
        else if (key == "displaymode") ok = ParseClampedU8(value, c.DisplayMode, 3, outError);
        else if (key == "shadingstyle") ok = ParseClampedU8(value, c.ShadingStyle, 2, outError);
        else if (key == "skintonepreset") ok = ParseClampedU8(value, c.SkinTonePreset, maxSkinTone, outError);
        else if (key == "lodquality") ok = ParseClampedU8(value, c.LodQuality, 4, outError);
        else if (key == "expressionpreset") ok = ParseClampedU8(value, c.ExpressionPreset, static_cast<int>(kCrayonExpressionPresetCount) - 1, outError);
        else if (key == "hairstyle") ok = ParseClampedU8(value, c.HairStyle, static_cast<int>(kCrayonHairStyleCount) - 1, outError);
        else if (key == "outfitlook") ok = ParseClampedU8(value, c.OutfitLook, static_cast<int>(kCrayonOutfitLookCount) - 1, outError);
        else if (key == "topgarment") ok = ParseClampedU8(value, c.TopGarment, static_cast<int>(kCrayonTopGarmentCount) - 1, outError);
        else if (key == "bottomgarment") ok = ParseClampedU8(value, c.BottomGarment, static_cast<int>(kCrayonBottomGarmentCount) - 1, outError);
        else if (key == "footwear") ok = ParseClampedU8(value, c.Footwear, static_cast<int>(kCrayonFootwearCount) - 1, outError);
        else if (key == "fabrictype") ok = ParseClampedU8(value, c.FabricType, static_cast<int>(kCrayonFabricTypeCount) - 1, outError);
        else if (key == "previewpose" || key == "motionclipindex") ok = ParseClampedU8(value, c.PreviewPose, maxClip, outError);
        else if (key == "exportformat") ok = ParseClampedU8(value, c.ExportFormat, static_cast<int>(kCrayonExportFormatCount) - 1, outError);
        else if (key == "camerafocus") ok = ParseClampedU8(value, c.CameraFocus, 3, outError);
        else if (key == "previewspeed") ok = ParseFloat(value, c.PreviewSpeed, outError);
        else if (key == "scrubtime") ok = ParseFloat(value, c.ScrubTime, outError);
        else if (key == "age") ok = ParseFloat(value, c.Age, outError);
        else if (key == "weight") ok = ParseFloat(value, c.Weight, outError);
        else if (key == "muscle") ok = ParseFloat(value, c.Muscle, outError);
        else if (key == "heightmeters") ok = ParseFloat(value, c.HeightMeters, outError);
        else if (key == "headscale") ok = ParseFloat(value, c.HeadScale, outError);
        else if (key == "necklength") ok = ParseFloat(value, c.NeckLength, outError);
        else if (key == "shoulderwidth") ok = ParseFloat(value, c.ShoulderWidth, outError);
        else if (key == "chestdepth") ok = ParseFloat(value, c.ChestDepth, outError);
        else if (key == "waistwidth") ok = ParseFloat(value, c.WaistWidth, outError);
        else if (key == "hipwidth") ok = ParseFloat(value, c.HipWidth, outError);
        else if (key == "armlength") ok = ParseFloat(value, c.ArmLength, outError);
        else if (key == "leglength") ok = ParseFloat(value, c.LegLength, outError);
        else if (key == "limbbulk") ok = ParseFloat(value, c.LimbBulk, outError);
        else if (key == "handfootscale") ok = ParseFloat(value, c.HandFootScale, outError);
        else if (key == "browheight") ok = ParseFloat(value, c.BrowHeight, outError);
        else if (key == "browtilt") ok = ParseFloat(value, c.BrowTilt, outError);
        else if (key == "eyesize") ok = ParseFloat(value, c.EyeSize, outError);
        else if (key == "eyespacing") ok = ParseFloat(value, c.EyeSpacing, outError);
        else if (key == "noselength") ok = ParseFloat(value, c.NoseLength, outError);
        else if (key == "nosewidth") ok = ParseFloat(value, c.NoseWidth, outError);
        else if (key == "cheekfullness") ok = ParseFloat(value, c.CheekFullness, outError);
        else if (key == "jawwidth") ok = ParseFloat(value, c.JawWidth, outError);
        else if (key == "mouthwidth") ok = ParseFloat(value, c.MouthWidth, outError);
        else if (key == "mouthsmile") ok = ParseFloat(value, c.MouthSmile, outError);
        else if (key == "tongueout") ok = ParseFloat(value, c.TongueOut, outError);
        else if (key == "expressionstrength") ok = ParseFloat(value, c.ExpressionStrength, outError);
        else if (key == "rimintensity") ok = ParseFloat(value, c.RimIntensity, outError);
        else if (key == "hatchdensity") ok = ParseFloat(value, c.HatchDensity, outError);
        else if (key == "hairlength") ok = ParseFloat(value, c.HairLength, outError);
        else if (key == "hairvolume") ok = ParseFloat(value, c.HairVolume, outError);
        else if (key == "haircurl") ok = ParseFloat(value, c.HairCurl, outError);
        else if (key == "hairstiffness") ok = ParseFloat(value, c.HairStiffness, outError);
        else if (key == "hairgravity") ok = ParseFloat(value, c.HairGravity, outError);
        else if (key == "garmentfit") ok = ParseFloat(value, c.GarmentFit, outError);
        else if (key == "clothstiffness") ok = ParseFloat(value, c.ClothStiffness, outError);
        else if (key == "clothdrape") ok = ParseFloat(value, c.ClothDrape, outError);
        else if (key == "clothdamping") ok = ParseFloat(value, c.ClothDamping, outError);
        else if (key == "clothwindstrength") ok = ParseFloat(value, c.ClothWindStrength, outError);
        else if (key == "clothwinddirectiondeg") ok = ParseFloat(value, c.ClothWindDirectionDeg, outError);
        else return Scene::ReportUnknownField(ctx, GetComponentName(), property, outError);

        if (!ok)
            return false;
        world.AddComponentImmediate(entity, c);
        return true;
    }

    bool AddDefault(ECS::World& world, ECS::EntityHandle entity, std::string* /*outError*/) const override
    {
        world.AddComponentImmediate(entity, Components::CrayonCharacter{});
        return true;
    }

    bool Remove(ECS::World& world, ECS::EntityHandle entity) const override
    {
        world.RemoveComponentImmediate<Components::CrayonCharacter>(entity);
        return true;
    }
};

} // namespace

void RegisterCrayonHumansSceneSchemas()
{
    ECS::ComponentRegistry::RegisterComponent<Components::CrayonCharacter>("CrayonCharacter");
    if (Scene::SceneSchemaRegistry::HasRegistered("CrayonCharacter"))
        return;
    Scene::SceneSchemaRegistry::Register(std::make_unique<CrayonCharacterSceneSchema>());
}

} // namespace GameEngine::CrayonHumans
