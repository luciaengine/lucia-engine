#pragma once

#include <cstdint>
#include <type_traits>

namespace GameEngine::Components
{

struct CrayonCharacter
{
    // Core & playback toggles
    bool Enabled = true;
    bool AnimatePreview = true;
    bool LoopAnimation = true;
    bool MirrorPose = false;
    bool RequiresAttribution = true;
    bool ShowSkeleton = false;
    bool MovingHair = true;
    bool MovingCloth = true;

    // Archetype, build, pose, surface, wardrobe, motion & export selectors
    std::uint8_t ArchetypeIndex = 1u;     // 0=Athlete, 1=Stylized Adult, 2=Compact, 3=Tall, 4=Heroic, 5=Chibi, 6=Slender, 7=Heavy
    std::uint8_t BaseBuild = 0u;          // 0=Neutral, 1=Feminine, 2=Masculine
    std::uint8_t SourceRestPose = 1u;     // 0=APose, 1=TPose
    std::uint8_t TargetRestPose = 1u;     // 0=APose, 1=TPose
    std::uint8_t DisplayMode = 0u;        // 0=Dressed/Textured, 1=Body/Clay, 2=Weights, 3=Wireframe/Mesh
    std::uint8_t ShadingStyle = 0u;       // 0=MatteClay, 1=ToonRim, 2=CrayonHatch
    std::uint8_t SkinTonePreset = 2u;     // 0..7 skin tone presets
    std::uint8_t LodQuality = 1u;         // 0=LOD0, 1=LOD1, 2=LOD2, 3=LOD3, 4=Source
    std::uint8_t ExpressionPreset = 0u;   // 0=Neutral, 1=Smile, 2=Laugh, 3=Frown, 4=Surprised, 5=Angry, 6=Focused, 7=Sleepy
    std::uint8_t HairStyle = 0u;          // 0=SweptBack, 1=HalfUpBun, 2=Short, 3=Long, 4=Shaved, 5=Bob, 6=Ponytail
    std::uint8_t OutfitLook = 0u;         // 0=OffDuty, 1=Riviera, 2=Gallery, 3=Workwear, 4=Weekend, 5=Studio, 6=Training, 7=Jacket, 8=Suit
    std::uint8_t TopGarment = 0u;         // 0=T-shirt, 1=BoxyTee, 2=LongSleeve, 3=Hoodie, 4=Jumper, 5=Shirt, 6=Jacket
    std::uint8_t BottomGarment = 0u;      // 0=StraightJeans, 1=SlimJeans, 2=Chinos, 3=Cargos, 4=Joggers, 5=Shorts, 6=MidiSkirt
    std::uint8_t Footwear = 0u;           // 0=LeatherSneaker, 1=Runner, 2=CanvasHighTop, 3=ChelseaBoot, 4=Barefoot
    std::uint8_t FabricType = 0u;         // 0=Cotton, 1=Denim, 2=Silk, 3=Leather, 4=Wool, 5=Knit
    std::uint8_t PreviewPose = 0u;        // 0..32 procedural motion library (0..4 match CrayonPreviewPose)
    std::uint8_t ExportFormat = 0u;       // 0=GLB, 1=VRM, 2=FBX, 3=glTF, 4=BVH, 5=OBJ
    std::uint8_t CameraFocus = 0u;        // 0=Full, 1=Face, 2=Hands, 3=Feet

    // Playback timing
    float PreviewSpeed = 1.0f;
    float ScrubTime = 0.0f;               // Normalized [0, 1] cycle scrub when paused

    // Macro character build sliders (neutral at Age=0.30, Weight=0.50, Muscle=0.45)
    float Age = 0.30f;
    float Weight = 0.50f;
    float Muscle = 0.45f;

    // Body proportion sculpting
    float HeightMeters = 1.68f;
    float HeadScale = 1.15f;
    float NeckLength = 1.0f;
    float ShoulderWidth = 0.98f;
    float ChestDepth = 1.0f;
    float WaistWidth = 1.0f;
    float HipWidth = 1.0f;
    float ArmLength = 1.0f;
    float LegLength = 1.0f;
    float LimbBulk = 1.0f;
    float HandFootScale = 1.0f;

    // Face regions (Brows, Eyes, Cheeks, Nose, Jaw, Mouth, Tongue) & expression blend
    float BrowHeight = 0.0f;
    float BrowTilt = 0.0f;
    float EyeSize = 0.0f;
    float EyeSpacing = 0.0f;
    float NoseLength = 0.0f;
    float NoseWidth = 0.0f;
    float CheekFullness = 0.0f;
    float JawWidth = 0.0f;
    float MouthWidth = 0.0f;
    float MouthSmile = 0.0f;
    float TongueOut = 0.0f;
    float ExpressionStrength = 1.0f;

    // Surface & stylized shading
    float RimIntensity = 0.18f;
    float HatchDensity = 8.0f;

    // Hair & groom controls
    float HairLength = 0.45f;
    float HairVolume = 0.55f;
    float HairCurl = 0.20f;
    float HairStiffness = 0.50f;
    float HairGravity = 0.65f;

    // Wardrobe tailoring & cloth physics
    float GarmentFit = 0.50f;
    float ClothStiffness = 0.48f;
    float ClothDrape = 0.62f;
    float ClothDamping = 0.35f;
    float ClothWindStrength = 0.25f;
    float ClothWindDirectionDeg = 45.0f;
};

static_assert(std::is_trivially_copyable_v<CrayonCharacter>,
              "CrayonCharacter must remain trivially copyable for ECS");
static_assert(sizeof(CrayonCharacter) <= 256,
              "CrayonCharacter must stay compact (<= 256 bytes) for ECS chunks");

} // namespace GameEngine::Components
