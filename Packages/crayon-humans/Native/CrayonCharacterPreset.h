#pragma once

#include "Animation/HumanBone.h"
#include "Animation/Humanoid/CanonicalHumanoidPose.h"
#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector3.h"
#include "Types/Types.h"

#include <cstdint>
#include <span>
#include <string>
#include <string_view>

namespace GameEngine::CrayonHumans
{

/// Expected rest posture convention for a stylized humanoid character asset.
enum class CrayonRestPose : uint8
{
    APose = 0,
    TPose
};

/// Stylized shading preset modes.
enum class CrayonShadingStyle : uint8
{
    MatteClay = 0,
    ToonRim = 1,
    CrayonHatch = 2
};

const char* CrayonShadingStyleToString(CrayonShadingStyle style);

/// Built-in preview pose presets.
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

/// Metadata and proportion preset applied during character import or retarget setup.
struct CrayonCharacterPreset
{
    std::string Id;
    std::string DisplayName;
    float TargetHeightMeters = 1.65f;
    float HeadScale = 1.0f;
    float ShoulderWidthScale = 1.0f;
    float LimbLengthScale = 1.0f;
    CrayonRestPose RestPose = CrayonRestPose::APose;
    bool RequiresAttribution = true;
    std::string AttributionLicense = "CC BY 4.0";

    bool IsValid() const;
    float ComputeUniformScale(float sourceHeightMeters) const;
    CrayonBodySculptParams ToSculptParams() const;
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

/// Attribution metadata exported alongside stylized character assets.
struct CrayonAttributionInfo
{
    std::string Title = "Stylized Character";
    std::string Author = "Lucia Studio";
    std::string License = "CC BY 4.0";
    std::string SourceUrl = "https://creativecommons.org/licenses/by/4.0/";
    std::string Notes = "Generated with Crayon Humans procedural proportion presets.";
    bool Modified = false;
};

/// Returns the 5 built-in stylized humanoid archetype presets.
std::span<const CrayonCharacterPreset> GetBuiltInCrayonPresets();

/// Finds a built-in archetype preset by exact Id, or nullptr when absent.
const CrayonCharacterPreset* FindCrayonPreset(std::string_view id);

/// Returns the built-in stylized shading and cloth presets.
std::span<const CrayonStylePreset> GetBuiltInCrayonStylePresets();

/// Computes the local bone delta rotation converting a rig from `fromPose` to `toPose`.
Mathematics::Quaternion ComputeRestPoseDelta(CrayonRestPose fromPose,
                                             CrayonRestPose toPose,
                                             Animation::HumanBone bone);

/// Evaluates one of the built-in character preview poses.
void BuildCrayonPreviewPose(CrayonPreviewPose pose,
                            float timeSeconds,
                            Animation::CanonicalHumanoidPose& outPose);

/// Serializes CC BY 4.0 attribution metadata as a JSON sidecar document.
std::string WriteAttributionSidecar(const CrayonAttributionInfo& info);

/// Parses a JSON attribution sidecar document back into `outInfo`.
bool ReadAttributionSidecar(std::string_view jsonText,
                            CrayonAttributionInfo& outInfo,
                            std::string* outError = nullptr);

/// Formats a single-line human-readable attribution notice for display in editor UI.
std::string FormatAttributionNotice(const CrayonAttributionInfo& info);

} // namespace GameEngine::CrayonHumans
