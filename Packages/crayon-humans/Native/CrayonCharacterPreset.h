#pragma once

#include "Animation/Facial/FacialPose.h"
#include "Animation/HumanBone.h"
#include "Animation/Humanoid/CanonicalHumanoidPose.h"
#include "CrayonCharacterComponent.h"
#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector3.h"
#include "Types/Types.h"

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::CrayonHumans
{

/// Expected rest posture convention for a stylized humanoid character asset.
enum class CrayonRestPose : uint8
{
    APose = 0,
    TPose = 1
};

const char* CrayonRestPoseToString(CrayonRestPose pose);

/// Base body build blend matching upstream body selector.
enum class CrayonBaseBuild : uint8
{
    Neutral = 0,
    Feminine = 1,
    Masculine = 2
};

const char* CrayonBaseBuildToString(CrayonBaseBuild build);

/// Viewport surface display mode.
enum class CrayonDisplayMode : uint8
{
    DressedTextured = 0,
    BodyClay = 1,
    Weights = 2,
    WireframeMesh = 3
};

const char* CrayonDisplayModeToString(CrayonDisplayMode mode);

/// Stylized shading preset modes.
enum class CrayonShadingStyle : uint8
{
    MatteClay = 0,
    ToonRim = 1,
    CrayonHatch = 2
};

const char* CrayonShadingStyleToString(CrayonShadingStyle style);

/// Mesh level-of-detail export and preview quality levels.
enum class CrayonLodQuality : uint8
{
    Lod0 = 0,
    Lod1 = 1,
    Lod2 = 2,
    Lod3 = 3,
    Source = 4
};

const char* CrayonLodQualityToString(CrayonLodQuality lod);
const char* CrayonLodQualityDescription(CrayonLodQuality lod);
std::uint32_t CrayonLodEstimatedTriangles(CrayonLodQuality lod);

/// Built-in facial expression presets driving MorphTargetWeights and preview state.
enum class CrayonExpressionPreset : uint8
{
    Neutral = 0,
    Smile = 1,
    Laugh = 2,
    Frown = 3,
    Surprised = 4,
    Angry = 5,
    Focused = 6,
    Sleepy = 7
};

inline constexpr std::size_t kCrayonExpressionPresetCount = 8u;
const char* CrayonExpressionPresetToString(CrayonExpressionPreset expr);

/// Hair and groom style presets.
enum class CrayonHairStyle : uint8
{
    SweptBack = 0,
    HalfUpBun = 1,
    Short = 2,
    Long = 3,
    Shaved = 4,
    Bob = 5,
    Ponytail = 6
};

inline constexpr std::size_t kCrayonHairStyleCount = 7u;
const char* CrayonHairStyleToString(CrayonHairStyle style);

/// Curated complete outfit look presets.
enum class CrayonOutfitLook : uint8
{
    OffDuty = 0,
    Riviera = 1,
    Gallery = 2,
    Workwear = 3,
    Weekend = 4,
    Studio = 5,
    Training = 6,
    Jacket = 7,
    Suit = 8
};

inline constexpr std::size_t kCrayonOutfitLookCount = 9u;
const char* CrayonOutfitLookToString(CrayonOutfitLook look);

/// Upper-body garment catalog.
enum class CrayonTopGarment : uint8
{
    TShirt = 0,
    BoxyTee = 1,
    LongSleeve = 2,
    Hoodie = 3,
    Jumper = 4,
    Shirt = 5,
    Jacket = 6
};

inline constexpr std::size_t kCrayonTopGarmentCount = 7u;
const char* CrayonTopGarmentToString(CrayonTopGarment top);

/// Lower-body garment catalog.
enum class CrayonBottomGarment : uint8
{
    StraightJeans = 0,
    SlimJeans = 1,
    Chinos = 2,
    Cargos = 3,
    Joggers = 4,
    Shorts = 5,
    MidiSkirt = 6
};

inline constexpr std::size_t kCrayonBottomGarmentCount = 7u;
const char* CrayonBottomGarmentToString(CrayonBottomGarment bottom);

/// Footwear catalog.
enum class CrayonFootwear : uint8
{
    LeatherSneaker = 0,
    Runner = 1,
    CanvasHighTop = 2,
    ChelseaBoot = 3,
    Barefoot = 4
};

inline constexpr std::size_t kCrayonFootwearCount = 5u;
const char* CrayonFootwearToString(CrayonFootwear footwear);

/// Garment fabric catalog.
enum class CrayonFabricType : uint8
{
    Cotton = 0,
    Denim = 1,
    Silk = 2,
    Leather = 3,
    Wool = 4,
    Knit = 5
};

inline constexpr std::size_t kCrayonFabricTypeCount = 6u;
const char* CrayonFabricTypeToString(CrayonFabricType fabric);

/// Motion library categories matching upstream Animate organization.
enum class CrayonMotionCategory : uint8
{
    Idles = 0,
    Walks = 1,
    Runs = 2,
    Jumps = 3,
    Dance = 4,
    Combat = 5,
    Parkour = 6,
    Sitting = 7,
    Social = 8,
    Everyday = 9,
    Stealth = 10,
    Climbing = 11,
    Turns = 12,
    WorkAndTools = 13
};

inline constexpr std::size_t kCrayonMotionCategoryCount = 14u;
const char* CrayonMotionCategoryToString(CrayonMotionCategory category);

/// Target asset export formats.
enum class CrayonExportFormat : uint8
{
    Glb = 0,
    Vrm = 1,
    Fbx = 2,
    Gltf = 3,
    Bvh = 4,
    Obj = 5
};

inline constexpr std::size_t kCrayonExportFormatCount = 6u;
const char* CrayonExportFormatToString(CrayonExportFormat format);
const char* CrayonExportFormatExtension(CrayonExportFormat format);
const char* CrayonExportFormatNotes(CrayonExportFormat format);

/// Scene View framing presets.
enum class CrayonCameraFocus : uint8
{
    Full = 0,
    Face = 1,
    Hands = 2,
    Feet = 3
};

const char* CrayonCameraFocusToString(CrayonCameraFocus focus);

/// Legacy 5-entry preview pose enum (maps directly to indices 0..4 of the motion library).
enum class CrayonPreviewPose : uint8
{
    Idle = 0,
    HeroStand = 1,
    CasualWave = 2,
    WalkPreview = 3,
    Victory = 4
};

const char* CrayonPreviewPoseToString(CrayonPreviewPose pose);

/// Body proportion and sculpting parameters applied to a stylized humanoid skeleton.
struct CrayonBodySculptParams
{
    CrayonBaseBuild BaseBuild = CrayonBaseBuild::Neutral;
    float Age = 0.30f;
    float Weight = 0.50f;
    float Muscle = 0.45f;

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

    void Sanitize();
    Mathematics::Vector3 ComputeBoneScale(Animation::HumanBone bone) const;
};

/// Face region and expression parameters driving 52-channel MorphTargetWeights.
struct CrayonFaceParams
{
    CrayonExpressionPreset Expression = CrayonExpressionPreset::Neutral;
    float ExpressionStrength = 1.0f;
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

    void Sanitize();
};

/// Metadata and proportion preset applied during character creation or retarget setup.
struct CrayonCharacterPreset
{
    std::string Id;
    std::string DisplayName;
    std::string PersonaName;
    std::string PersonaRole;
    float TargetHeightMeters = 1.68f;
    float HeadScale = 1.15f;
    float ShoulderWidthScale = 0.98f;
    float ChestDepthScale = 1.0f;
    float WaistWidthScale = 1.0f;
    float HipWidthScale = 1.0f;
    float LimbLengthScale = 1.0f;
    float LimbBulkScale = 1.0f;
    float DefaultAge = 0.30f;
    float DefaultWeight = 0.50f;
    float DefaultMuscle = 0.45f;
    CrayonRestPose RestPose = CrayonRestPose::APose;
    bool RequiresAttribution = true;
    std::string AttributionLicense = "CC BY 4.0";

    bool IsValid() const;
    float ComputeUniformScale(float sourceHeightMeters) const;
    CrayonBodySculptParams ToSculptParams() const;
};

/// Skin tone swatch preset.
struct CrayonSkinToneInfo
{
    const char* Id = "";
    const char* DisplayName = "";
    float Color[3] = {0.84f, 0.72f, 0.58f};
};

/// Curated outfit look definition.
struct CrayonOutfitLookInfo
{
    CrayonOutfitLook Look = CrayonOutfitLook::OffDuty;
    const char* DisplayName = "";
    CrayonTopGarment Top = CrayonTopGarment::TShirt;
    CrayonBottomGarment Bottom = CrayonBottomGarment::StraightJeans;
    CrayonFootwear Footwear = CrayonFootwear::LeatherSneaker;
    CrayonFabricType Fabric = CrayonFabricType::Cotton;
    float Fit = 0.50f;
    float TopColor[3] = {0.34f, 0.44f, 0.58f};
    float BottomColor[3] = {0.22f, 0.28f, 0.38f};
    float ShoeColor[3] = {0.86f, 0.85f, 0.82f};
};

/// Fabric physical response defaults.
struct CrayonFabricPhysicsInfo
{
    CrayonFabricType Fabric = CrayonFabricType::Cotton;
    const char* DisplayName = "";
    float Stiffness = 0.48f;
    float Drape = 0.62f;
    float Damping = 0.35f;
    float Roughness = 0.78f;
};

/// Cloth dynamics and stylized surface shading preset.
struct CrayonStylePreset
{
    std::string Id;
    std::string DisplayName;
    CrayonShadingStyle ShadingStyle = CrayonShadingStyle::MatteClay;
    float BaseColor[3] = {0.82f, 0.72f, 0.62f};
    float AccentColor[3] = {0.36f, 0.46f, 0.62f};
    float Roughness = 0.72f;
    float RimIntensity = 0.35f;
    float HatchDensity = 12.0f;
    float ClothStiffness = 0.48f;
    float ClothDrape = 0.62f;
    float ClothDamping = 0.35f;
};

/// Procedural motion clip metadata in the built-in motion library.
struct CrayonMotionClipInfo
{
    std::uint8_t Index = 0u;
    const char* Id = "";
    const char* DisplayName = "";
    CrayonMotionCategory Category = CrayonMotionCategory::Idles;
    float DurationSeconds = 2.0f;
    bool LoopsByDefault = true;
};

/// Attribution metadata exported alongside stylized character assets.
struct CrayonAttributionInfo
{
    std::string Title = "Stylized Character";
    std::string Author = "Lucia Studio";
    std::string License = "CC BY 4.0";
    std::string SourceUrl = "https://creativecommons.org/licenses/by/4.0/";
    std::string Notes = "Made with Crayon Humans.";
    std::string ExportFormat = "GLB";
    std::string LodQuality = "LOD 1";
    bool Modified = false;
};

/// Returns the 8 built-in stylized humanoid archetype presets.
std::span<const CrayonCharacterPreset> GetBuiltInCrayonPresets();

/// Finds a built-in archetype preset by exact Id, or nullptr when absent.
const CrayonCharacterPreset* FindCrayonPreset(std::string_view id);

/// Returns the built-in stylized shading and cloth presets.
std::span<const CrayonStylePreset> GetBuiltInCrayonStylePresets();

/// Returns the 8 curated skin tone presets.
std::span<const CrayonSkinToneInfo> GetBuiltInCrayonSkinTones();

/// Returns the 9 curated outfit look presets.
std::span<const CrayonOutfitLookInfo> GetBuiltInCrayonOutfitLooks();

/// Returns the 6 fabric physics presets.
std::span<const CrayonFabricPhysicsInfo> GetBuiltInCrayonFabricPhysics();

/// Returns the 33 built-in procedural motion clips organized across 14 upstream categories.
std::span<const CrayonMotionClipInfo> GetBuiltInCrayonMotionClips();

/// Finds a built-in motion clip by exact Id, or nullptr when absent.
const CrayonMotionClipInfo* FindCrayonMotionClip(std::string_view id);

/// Searches the built-in motion clips by case-insensitive substring and optional category filter (-1 = all).
std::vector<const CrayonMotionClipInfo*> SearchCrayonMotionClips(std::string_view query,
                                                                 int categoryFilter = -1);

/// Component preset application helpers shared between Panel, Inspector, and Tests.
void ApplyCrayonArchetypeToComponent(Components::CrayonCharacter& comp, std::size_t presetIndex);
void ApplyCrayonOutfitLookToComponent(Components::CrayonCharacter& comp, CrayonOutfitLook look);
void ApplyCrayonFabricPhysicsToComponent(Components::CrayonCharacter& comp, CrayonFabricType fabric);
void ApplyCrayonStylePresetToComponent(Components::CrayonCharacter& comp, std::size_t styleIndex);
CrayonBodySculptParams ExtractCrayonSculptParams(const Components::CrayonCharacter& comp);
CrayonFaceParams ExtractCrayonFaceParams(const Components::CrayonCharacter& comp);

/// Computes the local bone delta rotation converting a rig from `fromPose` to `toPose`.
Mathematics::Quaternion ComputeRestPoseDelta(CrayonRestPose fromPose,
                                             CrayonRestPose toPose,
                                             Animation::HumanBone bone);

/// Mirrors a CanonicalHumanoidPose across the sagittal (YZ) plane, swapping left/right limbs.
void MirrorCrayonCanonicalPose(Animation::CanonicalHumanoidPose& inOutPose);

/// Synthesizes any clip from the built-in motion library onto `outPose`, optionally mirrored.
void BuildCrayonMotionPose(std::uint8_t clipIndex,
                           float timeSeconds,
                           bool mirror,
                           Animation::CanonicalHumanoidPose& outPose);

/// Evaluates one of the legacy 5 character preview poses (delegates to BuildCrayonMotionPose).
void BuildCrayonPreviewPose(CrayonPreviewPose pose,
                            float timeSeconds,
                            Animation::CanonicalHumanoidPose& outPose);

/// Evaluates face region sliders and expression preset into a 52-channel Animation::FacialPose.
void EvaluateCrayonFacialPose(const CrayonFaceParams& face,
                              float timeSeconds,
                              Animation::FacialPose& outPose);

/// Serializes CC BY 4.0 attribution metadata as a JSON sidecar document.
std::string WriteAttributionSidecar(const CrayonAttributionInfo& info);

/// Parses a JSON attribution sidecar document back into `outInfo`.
bool ReadAttributionSidecar(std::string_view jsonText,
                            CrayonAttributionInfo& outInfo,
                            std::string* outError = nullptr);

/// Formats a single-line human-readable attribution notice for display in editor UI.
std::string FormatAttributionNotice(const CrayonAttributionInfo& info);

/// Generates a clean BVH motion capture text export for the selected clip and character height.
std::string BuildCrayonBvhExport(const Components::CrayonCharacter& comp,
                                 std::uint32_t frameRate = 30u);

/// Generates a JSON export recipe/manifest summarizing character, wardrobe, motion, and format settings.
std::string BuildCrayonExportManifest(const Components::CrayonCharacter& comp,
                                      const CrayonAttributionInfo& attribution);

} // namespace GameEngine::CrayonHumans
