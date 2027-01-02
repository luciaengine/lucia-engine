#include "CrayonCharacterPreset.h"

#include "Mathematics/Angle.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace GameEngine::CrayonHumans
{
namespace
{

using Animation::HumanBone;
using Mathematics::Quaternion;
using Mathematics::Vector3;
using Json = nlohmann::json;

constexpr float kMinHeightMeters = 0.1f;
constexpr float kMaxHeightMeters = 10.0f;
constexpr float kMinScale = 0.25f;
constexpr float kMaxScale = 4.0f;
constexpr float kAPoseArmAngleDeg = 32.0f;
constexpr float kTwoPi = 2.0f * std::numbers::pi_v<float>;

bool InFiniteRange(float value, float minValue, float maxValue)
{
    return std::isfinite(value) && value >= minValue && value <= maxValue;
}

float ClampFinite(float value, float fallback, float lo, float hi)
{
    return std::clamp(std::isfinite(value) ? value : fallback, lo, hi);
}

Quaternion EulerX(float deg)
{
    return Quaternion::FromAxisAngle(Vector3(1.0f, 0.0f, 0.0f), Mathematics::ToRadians(deg));
}

Quaternion EulerY(float deg)
{
    return Quaternion::FromAxisAngle(Vector3(0.0f, 1.0f, 0.0f), Mathematics::ToRadians(deg));
}

Quaternion EulerZ(float deg)
{
    return Quaternion::FromAxisAngle(Vector3(0.0f, 0.0f, 1.0f), Mathematics::ToRadians(deg));
}

const std::array<CrayonCharacterPreset, 5>& BuiltInPresets()
{
    static const std::array<CrayonCharacterPreset, 5> presets = {{
        {
            "stylized_adult",
            "Stylized Adult",
            1.68f,
            1.15f,
            0.98f,
            1.00f,
            CrayonRestPose::APose,
            true,
            "CC BY 4.0",
        },
        {
            "stylized_compact",
            "Stylized Compact",
            1.28f,
            1.35f,
            0.90f,
            0.84f,
            CrayonRestPose::APose,
            true,
            "CC BY 4.0",
        },
        {
            "stylized_tall",
            "Stylized Tall",
            1.88f,
            1.08f,
            1.05f,
            1.10f,
            CrayonRestPose::TPose,
            true,
            "CC BY 4.0",
        },
        {
            "stylized_chibi",
            "Stylized Chibi",
            0.96f,
            1.78f,
            0.82f,
            0.70f,
            CrayonRestPose::APose,
            true,
            "CC BY 4.0",
        },
        {
            "stylized_heroic",
            "Stylized Heroic",
            1.96f,
            1.02f,
            1.24f,
            1.08f,
            CrayonRestPose::TPose,
            true,
            "CC BY 4.0",
        },
    }};
    return presets;
}

const std::array<CrayonStylePreset, 3>& BuiltInStylePresets()
{
    static const std::array<CrayonStylePreset, 3> styles = {{
        {
            "matte_clay",
            "Matte Clay",
            CrayonShadingStyle::MatteClay,
            {0.84f, 0.72f, 0.56f},
            {0.34f, 0.44f, 0.58f},
            0.78f,
            0.18f,
            8.0f,
            0.48f,
            0.62f,
            0.35f,
        },
        {
            "toon_rim",
            "Toon Rim",
            CrayonShadingStyle::ToonRim,
            {0.78f, 0.62f, 0.48f},
            {0.26f, 0.52f, 0.68f},
            0.52f,
            0.75f,
            10.0f,
            0.62f,
            0.50f,
            0.42f,
        },
        {
            "crayon_hatch",
            "Crayon Hatch",
            CrayonShadingStyle::CrayonHatch,
            {0.88f, 0.78f, 0.52f},
            {0.58f, 0.36f, 0.30f},
            0.88f,
            0.40f,
            18.0f,
            0.38f,
            0.76f,
            0.28f,
        },
    }};
    return styles;
}

} // namespace

const char* CrayonShadingStyleToString(CrayonShadingStyle style)
{
    switch (style)
    {
    case CrayonShadingStyle::MatteClay: return "Matte Clay";
    case CrayonShadingStyle::ToonRim: return "Toon Rim";
    case CrayonShadingStyle::CrayonHatch: return "Crayon Hatch";
    }
    return "Matte Clay";
}

const char* CrayonPreviewPoseToString(CrayonPreviewPose pose)
{
    switch (pose)
    {
    case CrayonPreviewPose::Idle: return "Idle";
    case CrayonPreviewPose::HeroStand: return "HeroStand";
    case CrayonPreviewPose::CasualWave: return "CasualWave";
    case CrayonPreviewPose::WalkPreview: return "WalkPreview";
    case CrayonPreviewPose::Victory: return "Victory";
    }
    return "Idle";
}

void CrayonBodySculptParams::Sanitize()
{
    HeightMeters = ClampFinite(HeightMeters, 1.68f, 0.50f, 3.00f);
    HeadScale = ClampFinite(HeadScale, 1.15f, 0.60f, 2.20f);
    NeckLength = ClampFinite(NeckLength, 1.0f, 0.60f, 1.60f);
    ShoulderWidth = ClampFinite(ShoulderWidth, 0.98f, 0.65f, 1.50f);
    ChestDepth = ClampFinite(ChestDepth, 1.0f, 0.65f, 1.50f);
    WaistWidth = ClampFinite(WaistWidth, 1.0f, 0.65f, 1.50f);
    HipWidth = ClampFinite(HipWidth, 1.0f, 0.65f, 1.50f);
    ArmLength = ClampFinite(ArmLength, 1.0f, 0.60f, 1.45f);
    LegLength = ClampFinite(LegLength, 1.0f, 0.60f, 1.45f);
    LimbBulk = ClampFinite(LimbBulk, 1.0f, 0.60f, 1.60f);
    HandFootScale = ClampFinite(HandFootScale, 1.0f, 0.65f, 1.75f);
}

Vector3 CrayonBodySculptParams::ComputeBoneScale(HumanBone bone) const
{
    switch (bone)
    {
    case HumanBone::Hips:
        return Vector3(HipWidth, 1.0f, WaistWidth);
    case HumanBone::Spine:
        return Vector3(WaistWidth, 1.0f, ChestDepth * 0.95f);
    case HumanBone::Chest:
    case HumanBone::UpperChest:
        return Vector3(ShoulderWidth, 1.0f, ChestDepth);
    case HumanBone::Neck:
        return Vector3(LimbBulk * 0.95f, NeckLength, LimbBulk * 0.95f);
    case HumanBone::Head:
        return Vector3(HeadScale, HeadScale, HeadScale);
    case HumanBone::LeftShoulder:
    case HumanBone::RightShoulder:
        return Vector3(ShoulderWidth, 1.0f, 1.0f);
    case HumanBone::LeftUpperArm:
    case HumanBone::RightUpperArm:
    case HumanBone::LeftLowerArm:
    case HumanBone::RightLowerArm:
        return Vector3(ArmLength, LimbBulk, LimbBulk);
    case HumanBone::LeftHand:
    case HumanBone::RightHand:
        return Vector3(HandFootScale, HandFootScale, HandFootScale);
    case HumanBone::LeftUpperLeg:
    case HumanBone::RightUpperLeg:
    case HumanBone::LeftLowerLeg:
    case HumanBone::RightLowerLeg:
        return Vector3(LimbBulk, LegLength, LimbBulk);
    case HumanBone::LeftFoot:
    case HumanBone::RightFoot:
    case HumanBone::LeftToes:
    case HumanBone::RightToes:
        return Vector3(HandFootScale, HandFootScale, HandFootScale);
    default:
        return Vector3(1.0f, 1.0f, 1.0f);
    }
}

bool CrayonCharacterPreset::IsValid() const
{
    return !Id.empty() &&
           InFiniteRange(TargetHeightMeters, kMinHeightMeters, kMaxHeightMeters) &&
           InFiniteRange(HeadScale, kMinScale, kMaxScale) &&
           InFiniteRange(ShoulderWidthScale, kMinScale, kMaxScale) &&
           InFiniteRange(LimbLengthScale, kMinScale, kMaxScale);
}

float CrayonCharacterPreset::ComputeUniformScale(float sourceHeightMeters) const
{
    if (!IsValid() || !std::isfinite(sourceHeightMeters) || sourceHeightMeters <= 1e-4f)
        return 1.0f;
    return std::clamp(TargetHeightMeters / sourceHeightMeters, kMinScale, kMaxScale);
}

CrayonBodySculptParams CrayonCharacterPreset::ToSculptParams() const
{
    CrayonBodySculptParams p;
    p.HeightMeters = TargetHeightMeters;
    p.HeadScale = HeadScale;
    p.ShoulderWidth = ShoulderWidthScale;
    p.ArmLength = LimbLengthScale;
    p.LegLength = LimbLengthScale;
    p.Sanitize();
    return p;
}

std::span<const CrayonCharacterPreset> GetBuiltInCrayonPresets()
{
    return BuiltInPresets();
}

const CrayonCharacterPreset* FindCrayonPreset(std::string_view id)
{
    for (const CrayonCharacterPreset& preset : BuiltInPresets())
    {
        if (preset.Id == id)
            return &preset;
    }
    return nullptr;
}

std::span<const CrayonStylePreset> GetBuiltInCrayonStylePresets()
{
    return BuiltInStylePresets();
}

Quaternion ComputeRestPoseDelta(CrayonRestPose fromPose,
                                CrayonRestPose toPose,
                                HumanBone bone)
{
    if (fromPose == toPose)
        return Quaternion::Identity();

    const float sign = (fromPose == CrayonRestPose::TPose && toPose == CrayonRestPose::APose) ? 1.0f : -1.0f;
    if (bone == HumanBone::LeftUpperArm)
        return EulerZ(sign * kAPoseArmAngleDeg);
    if (bone == HumanBone::RightUpperArm)
        return EulerZ(-sign * kAPoseArmAngleDeg);
    return Quaternion::Identity();
}

void BuildCrayonPreviewPose(CrayonPreviewPose pose,
                            float timeSeconds,
                            Animation::CanonicalHumanoidPose& outPose)
{
    const float t = std::isfinite(timeSeconds) ? timeSeconds : 0.0f;
    const float breath = std::sin(t * kTwoPi * 0.35f);
    outPose.Reset();
    outPose.SetRotation(HumanBone::Hips, Quaternion::Identity());
    outPose.SetRotation(HumanBone::Spine, EulerX(1.5f * breath));
    outPose.SetRotation(HumanBone::Chest, EulerX(2.0f * breath));
    outPose.SetRotation(HumanBone::Head, EulerX(-1.0f * breath));
    outPose.SetRotation(HumanBone::LeftUpperArm, EulerZ(62.0f));
    outPose.SetRotation(HumanBone::RightUpperArm, EulerZ(-62.0f));
    outPose.SetRotation(HumanBone::LeftLowerArm, EulerX(-12.0f));
    outPose.SetRotation(HumanBone::RightLowerArm, EulerX(-12.0f));
    outPose.SetRotation(HumanBone::LeftUpperLeg, Quaternion::Identity());
    outPose.SetRotation(HumanBone::RightUpperLeg, Quaternion::Identity());
    outPose.SetRotation(HumanBone::LeftLowerLeg, Quaternion::Identity());
    outPose.SetRotation(HumanBone::RightLowerLeg, Quaternion::Identity());

    switch (pose)
    {
    case CrayonPreviewPose::Idle:
        break;
    case CrayonPreviewPose::HeroStand:
        outPose.SetRotation(HumanBone::Chest, EulerX(-6.0f + 1.5f * breath));
        outPose.SetRotation(HumanBone::LeftUpperArm, EulerZ(36.0f) * EulerX(12.0f));
        outPose.SetRotation(HumanBone::RightUpperArm, EulerZ(-36.0f) * EulerX(12.0f));
        outPose.SetRotation(HumanBone::LeftLowerArm, EulerZ(-54.0f) * EulerX(-24.0f));
        outPose.SetRotation(HumanBone::RightLowerArm, EulerZ(54.0f) * EulerX(-24.0f));
        outPose.SetRotation(HumanBone::LeftUpperLeg, EulerZ(-8.0f));
        outPose.SetRotation(HumanBone::RightUpperLeg, EulerZ(8.0f));
        outPose.SetRotation(HumanBone::Head, EulerY(-8.0f));
        break;
    case CrayonPreviewPose::CasualWave:
    {
        const float wave = std::sin(t * kTwoPi * 1.15f);
        outPose.SetRotation(HumanBone::RightUpperArm, EulerZ(-126.0f));
        outPose.SetRotation(HumanBone::RightLowerArm, EulerZ(-32.0f + 22.0f * wave));
        outPose.SetRotation(HumanBone::RightHand, EulerZ(16.0f * wave));
        outPose.SetRotation(HumanBone::Head, EulerY(10.0f) * EulerZ(-5.0f * wave));
        break;
    }
    case CrayonPreviewPose::WalkPreview:
    {
        const float p = t * kTwoPi * 1.2f;
        const float s = std::sin(p);
        const float c = std::cos(p);
        outPose.SetRotation(HumanBone::Spine, EulerY(-5.0f * s) * EulerX(4.0f));
        outPose.SetRotation(HumanBone::LeftUpperLeg, EulerX(-26.0f * s));
        outPose.SetRotation(HumanBone::RightUpperLeg, EulerX(26.0f * s));
        outPose.SetRotation(HumanBone::LeftLowerLeg, EulerX(42.0f * std::max(0.0f, c) + 5.0f));
        outPose.SetRotation(HumanBone::RightLowerLeg, EulerX(42.0f * std::max(0.0f, -c) + 5.0f));
        outPose.SetRotation(HumanBone::LeftUpperArm, EulerX(24.0f * s) * EulerZ(66.0f));
        outPose.SetRotation(HumanBone::RightUpperArm, EulerX(-24.0f * s) * EulerZ(-66.0f));
        outPose.SetRotation(HumanBone::LeftLowerArm, EulerX(-22.0f));
        outPose.SetRotation(HumanBone::RightLowerArm, EulerX(-22.0f));
        break;
    }
    case CrayonPreviewPose::Victory:
    {
        const float bounce = std::sin(t * kTwoPi * 0.9f);
        outPose.SetRotation(HumanBone::Chest, EulerX(-8.0f + 2.0f * bounce));
        outPose.SetRotation(HumanBone::LeftUpperArm, EulerZ(148.0f + 6.0f * bounce));
        outPose.SetRotation(HumanBone::RightUpperArm, EulerZ(-148.0f - 6.0f * bounce));
        outPose.SetRotation(HumanBone::LeftLowerArm, EulerZ(-18.0f));
        outPose.SetRotation(HumanBone::RightLowerArm, EulerZ(18.0f));
        outPose.SetRotation(HumanBone::Head, EulerX(-8.0f));
        break;
    }
    }

    outPose.Sanitize();
}

std::string WriteAttributionSidecar(const CrayonAttributionInfo& info)
{
    Json doc;
    doc["schema"] = "lucia.crayon.attribution";
    doc["version"] = 1;
    doc["title"] = info.Title;
    doc["author"] = info.Author;
    doc["license"] = info.License;
    doc["sourceUrl"] = info.SourceUrl;
    doc["notes"] = info.Notes;
    doc["modified"] = info.Modified;
    return doc.dump(2) + "\n";
}

bool ReadAttributionSidecar(std::string_view jsonText,
                            CrayonAttributionInfo& outInfo,
                            std::string* outError)
{
    Json doc;
    try
    {
        doc = Json::parse(jsonText.begin(), jsonText.end());
    }
    catch (const std::exception& e)
    {
        if (outError) *outError = std::string("Invalid attribution JSON: ") + e.what();
        return false;
    }
    if (!doc.is_object() || !doc.contains("license") || !doc["license"].is_string())
    {
        if (outError) *outError = "Attribution sidecar missing license string.";
        return false;
    }
    outInfo.Title = doc.value("title", "Stylized Character");
    outInfo.Author = doc.value("author", "Unknown Author");
    outInfo.License = doc.value("license", "CC BY 4.0");
    outInfo.SourceUrl = doc.value("sourceUrl", "");
    outInfo.Notes = doc.value("notes", "");
    outInfo.Modified = doc.value("modified", false);
    return true;
}

std::string FormatAttributionNotice(const CrayonAttributionInfo& info)
{
    std::string out = "\"" + info.Title + "\" by " + info.Author + " (" + info.License + ")";
    if (info.Modified)
        out += " [modified]";
    return out;
}

} // namespace GameEngine::CrayonHumans
