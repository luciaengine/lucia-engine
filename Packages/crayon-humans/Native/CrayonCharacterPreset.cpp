#include "CrayonCharacterPreset.h"

#include "Animation/Facial/FacialChannel.h"
#include "Mathematics/Angle.h"
#include "Types/StringUtils.h"

#include <glm/gtc/quaternion.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <numbers>
#include <sstream>
#include <utility>

namespace GameEngine::CrayonHumans
{
namespace
{

using Animation::FacialChannel;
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
constexpr float kRadToDeg = 180.0f / std::numbers::pi_v<float>;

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

// Right-handed glTF / Lucia Humanoid helpers (+Y up, +Z forward, Left = +X, Right = -X).
// Positive arm drop rotates downward toward -Y; negative raises above T-pose toward +Y.
Quaternion LeftArmDrop(float deg) { return EulerZ(-deg); }
Quaternion RightArmDrop(float deg) { return EulerZ(deg); }
// Positive elbow bend rotates the forearm forward (+Z) in rest T-pose.
Quaternion LeftElbowBend(float deg) { return EulerY(-deg); }
Quaternion RightElbowBend(float deg) { return EulerY(deg); }
// Positive leg spread abducts outward away from the midline.
Quaternion LeftLegSpread(float deg) { return EulerZ(deg); }
Quaternion RightLegSpread(float deg) { return EulerZ(-deg); }

Quaternion MirrorQuatYZ(const Quaternion& rot)
{
    const glm::quat q = rot.GetGLM();
    return Quaternion(q.w, q.x, -q.y, -q.z).Normalized();
}

void AddFacialWeight(Animation::FacialPose& pose, FacialChannel channel, float delta)
{
    if (delta <= 0.0f)
        return;
    pose.SetWeight(channel, pose.GetWeight(channel) + delta);
}

const std::array<CrayonCharacterPreset, 8>& BuiltInPresets()
{
    static const std::array<CrayonCharacterPreset, 8> presets = {{
        {
            "athlete",
            "Athlete",
            "Kai Moreno",
            "Sprinter",
            1.78f,
            1.06f,
            1.12f,
            1.06f,
            0.94f,
            0.98f,
            1.04f,
            1.08f,
            0.25f,
            0.48f,
            0.82f,
            CrayonRestPose::TPose,
            true,
            "CC BY 4.0",
        },
        {
            "stylized_adult",
            "Stylized Adult",
            "Wren Calloway",
            "Tracker",
            1.68f,
            1.15f,
            0.98f,
            1.00f,
            1.00f,
            1.00f,
            1.00f,
            1.00f,
            0.30f,
            0.50f,
            0.45f,
            CrayonRestPose::APose,
            true,
            "CC BY 4.0",
        },
        {
            "stylized_compact",
            "Compact",
            "Leo Reyes",
            "Gymnast",
            1.28f,
            1.35f,
            0.90f,
            0.96f,
            0.94f,
            0.96f,
            0.84f,
            0.96f,
            0.22f,
            0.46f,
            0.42f,
            CrayonRestPose::APose,
            true,
            "CC BY 4.0",
        },
        {
            "stylized_tall",
            "Tall",
            "Marcus Adeyemi",
            "Field Agent",
            1.88f,
            1.08f,
            1.05f,
            1.02f,
            0.96f,
            0.98f,
            1.10f,
            0.98f,
            0.34f,
            0.48f,
            0.52f,
            CrayonRestPose::TPose,
            true,
            "CC BY 4.0",
        },
        {
            "stylized_heroic",
            "Heroic",
            "Cole Brandt",
            "Mountain Scout",
            1.96f,
            1.02f,
            1.24f,
            1.14f,
            0.92f,
            1.00f,
            1.08f,
            1.16f,
            0.36f,
            0.60f,
            0.92f,
            CrayonRestPose::TPose,
            true,
            "CC BY 4.0",
        },
        {
            "stylized_chibi",
            "Chibi",
            "Yuna Seo",
            "Stylized Miniature",
            0.96f,
            1.78f,
            0.82f,
            0.92f,
            0.94f,
            0.96f,
            0.70f,
            0.92f,
            0.12f,
            0.44f,
            0.25f,
            CrayonRestPose::APose,
            true,
            "CC BY 4.0",
        },
        {
            "stylized_slender",
            "Slender",
            "Imani Brooks",
            "Designer",
            1.74f,
            1.12f,
            0.86f,
            0.86f,
            0.84f,
            0.90f,
            1.06f,
            0.84f,
            0.26f,
            0.26f,
            0.34f,
            CrayonRestPose::APose,
            true,
            "CC BY 4.0",
        },
        {
            "stylized_heavy",
            "Heavy",
            "Gus Petrov",
            "Garage Owner",
            1.76f,
            1.04f,
            1.18f,
            1.24f,
            1.26f,
            1.22f,
            0.96f,
            1.26f,
            0.44f,
            0.86f,
            0.58f,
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

const std::array<CrayonSkinToneInfo, 8>& BuiltInSkinTones()
{
    static const std::array<CrayonSkinToneInfo, 8> tones = {{
        {"porcelain", "Porcelain", {0.94f, 0.85f, 0.78f}},
        {"warm_ivory", "Warm Ivory", {0.90f, 0.78f, 0.66f}},
        {"sand", "Sand", {0.84f, 0.70f, 0.56f}},
        {"golden_tan", "Golden Tan", {0.76f, 0.59f, 0.44f}},
        {"caramel", "Caramel", {0.65f, 0.46f, 0.33f}},
        {"chestnut", "Chestnut", {0.50f, 0.34f, 0.24f}},
        {"espresso", "Espresso", {0.36f, 0.24f, 0.18f}},
        {"deep_umber", "Deep Umber", {0.25f, 0.17f, 0.14f}},
    }};
    return tones;
}

const std::array<CrayonOutfitLookInfo, 9>& BuiltInOutfitLooks()
{
    static const std::array<CrayonOutfitLookInfo, 9> looks = {{
        {CrayonOutfitLook::OffDuty, "Off Duty", CrayonTopGarment::TShirt, CrayonBottomGarment::StraightJeans,
         CrayonFootwear::LeatherSneaker, CrayonFabricType::Cotton, 0.55f,
         {0.84f, 0.84f, 0.82f}, {0.24f, 0.34f, 0.48f}, {0.88f, 0.88f, 0.86f}},
        {CrayonOutfitLook::Riviera, "Riviera", CrayonTopGarment::Shirt, CrayonBottomGarment::Chinos,
         CrayonFootwear::LeatherSneaker, CrayonFabricType::Cotton, 0.52f,
         {0.76f, 0.84f, 0.90f}, {0.78f, 0.71f, 0.58f}, {0.90f, 0.87f, 0.82f}},
        {CrayonOutfitLook::Gallery, "Gallery", CrayonTopGarment::Jumper, CrayonBottomGarment::SlimJeans,
         CrayonFootwear::ChelseaBoot, CrayonFabricType::Wool, 0.42f,
         {0.22f, 0.24f, 0.28f}, {0.18f, 0.19f, 0.22f}, {0.24f, 0.18f, 0.15f}},
        {CrayonOutfitLook::Workwear, "Workwear", CrayonTopGarment::Jacket, CrayonBottomGarment::Cargos,
         CrayonFootwear::ChelseaBoot, CrayonFabricType::Denim, 0.62f,
         {0.62f, 0.46f, 0.28f}, {0.30f, 0.34f, 0.26f}, {0.34f, 0.24f, 0.18f}},
        {CrayonOutfitLook::Weekend, "Weekend", CrayonTopGarment::Hoodie, CrayonBottomGarment::Joggers,
         CrayonFootwear::Runner, CrayonFabricType::Knit, 0.68f,
         {0.44f, 0.52f, 0.46f}, {0.28f, 0.30f, 0.34f}, {0.82f, 0.42f, 0.30f}},
        {CrayonOutfitLook::Studio, "Studio", CrayonTopGarment::BoxyTee, CrayonBottomGarment::StraightJeans,
         CrayonFootwear::CanvasHighTop, CrayonFabricType::Cotton, 0.60f,
         {0.74f, 0.56f, 0.40f}, {0.22f, 0.26f, 0.32f}, {0.18f, 0.18f, 0.20f}},
        {CrayonOutfitLook::Training, "Training", CrayonTopGarment::TShirt, CrayonBottomGarment::Shorts,
         CrayonFootwear::Runner, CrayonFabricType::Knit, 0.38f,
         {0.24f, 0.54f, 0.66f}, {0.20f, 0.22f, 0.26f}, {0.88f, 0.72f, 0.26f}},
        {CrayonOutfitLook::Jacket, "Jacket", CrayonTopGarment::Jacket, CrayonBottomGarment::SlimJeans,
         CrayonFootwear::LeatherSneaker, CrayonFabricType::Leather, 0.48f,
         {0.24f, 0.22f, 0.24f}, {0.22f, 0.28f, 0.38f}, {0.86f, 0.85f, 0.84f}},
        {CrayonOutfitLook::Suit, "Suit", CrayonTopGarment::Shirt, CrayonBottomGarment::Chinos,
         CrayonFootwear::ChelseaBoot, CrayonFabricType::Wool, 0.32f,
         {0.22f, 0.28f, 0.40f}, {0.20f, 0.24f, 0.34f}, {0.16f, 0.14f, 0.14f}},
    }};
    return looks;
}

const std::array<CrayonFabricPhysicsInfo, 6>& BuiltInFabricPhysics()
{
    static const std::array<CrayonFabricPhysicsInfo, 6> fabrics = {{
        {CrayonFabricType::Cotton, "Cotton", 0.48f, 0.62f, 0.35f, 0.80f},
        {CrayonFabricType::Denim, "Denim", 0.78f, 0.32f, 0.52f, 0.88f},
        {CrayonFabricType::Silk, "Silk", 0.18f, 0.92f, 0.20f, 0.36f},
        {CrayonFabricType::Leather, "Leather", 0.86f, 0.24f, 0.62f, 0.44f},
        {CrayonFabricType::Wool, "Wool", 0.62f, 0.48f, 0.54f, 0.92f},
        {CrayonFabricType::Knit, "Knit", 0.34f, 0.76f, 0.38f, 0.84f},
    }};
    return fabrics;
}

const std::array<CrayonMotionClipInfo, 33>& BuiltInMotionClips()
{
    static const std::array<CrayonMotionClipInfo, 33> clips = {{
        {0u,  "idle_relaxed",     "Idle Relaxed",     CrayonMotionCategory::Idles,        3.2f, true},
        {1u,  "hero_stand",       "Hero Stand",       CrayonMotionCategory::Idles,        3.0f, true},
        {2u,  "casual_wave",      "Casual Wave",      CrayonMotionCategory::Social,       2.0f, true},
        {3u,  "walk_cycle",       "Walk Cycle",       CrayonMotionCategory::Walks,        1.0f, true},
        {4u,  "victory_cheer",    "Victory Cheer",    CrayonMotionCategory::Social,       1.6f, true},
        {5u,  "weight_shift",     "Weight Shift",     CrayonMotionCategory::Idles,        3.6f, true},
        {6u,  "stroll_walk",      "Stroll",           CrayonMotionCategory::Walks,        1.25f, true},
        {7u,  "strut_walk",       "Strut Walk",       CrayonMotionCategory::Walks,        0.95f, true},
        {8u,  "jog_cycle",        "Jog",              CrayonMotionCategory::Runs,         0.72f, true},
        {9u,  "sprint_cycle",     "Sprint",           CrayonMotionCategory::Runs,         0.52f, true},
        {10u, "vertical_jump",    "Vertical Jump",    CrayonMotionCategory::Jumps,        1.10f, true},
        {11u, "star_jump",        "Star Jump",        CrayonMotionCategory::Jumps,        1.00f, true},
        {12u, "dance_groove",     "Dance Groove",     CrayonMotionCategory::Dance,        1.60f, true},
        {13u, "dance_twist",      "Dance Twist",      CrayonMotionCategory::Dance,        1.40f, true},
        {14u, "dance_spin",       "Dance Flourish",   CrayonMotionCategory::Dance,        1.80f, true},
        {15u, "boxing_guard",     "Boxing Guard",     CrayonMotionCategory::Combat,       1.40f, true},
        {16u, "punch_combo",      "Punch Combo",      CrayonMotionCategory::Combat,       1.10f, true},
        {17u, "martial_kick",     "Front Kick",       CrayonMotionCategory::Combat,       1.20f, true},
        {18u, "parkour_vault",    "Vault Leap",       CrayonMotionCategory::Parkour,      1.15f, true},
        {19u, "three_point_land", "Three-Point Land", CrayonMotionCategory::Parkour,      1.80f, true},
        {20u, "sit_relaxed",      "Sit Relaxed",      CrayonMotionCategory::Sitting,      3.00f, true},
        {21u, "sit_typing",       "Sit Typing",       CrayonMotionCategory::Sitting,      2.00f, true},
        {22u, "polite_bow",       "Polite Bow",       CrayonMotionCategory::Social,       2.20f, true},
        {23u, "applause",         "Applause",         CrayonMotionCategory::Social,       1.20f, true},
        {24u, "phone_call",       "Phone Call",       CrayonMotionCategory::Everyday,     2.80f, true},
        {25u, "stretch_warmup",   "Stretch Warmup",   CrayonMotionCategory::Everyday,     2.60f, true},
        {26u, "crouch_sneak",     "Crouch Sneak",     CrayonMotionCategory::Stealth,      1.30f, true},
        {27u, "low_stalk",        "Low Stalk",        CrayonMotionCategory::Stealth,      2.20f, true},
        {28u, "ladder_climb",     "Ladder Climb",     CrayonMotionCategory::Climbing,     1.20f, true},
        {29u, "ledge_pullup",     "Ledge Pull-Up",    CrayonMotionCategory::Climbing,     1.60f, true},
        {30u, "pivot_turn_90",    "Pivot Turn 90",    CrayonMotionCategory::Turns,        1.40f, true},
        {31u, "hammer_strike",    "Hammer Strike",    CrayonMotionCategory::WorkAndTools, 1.00f, true},
        {32u, "sawing_motion",    "Sawing Motion",    CrayonMotionCategory::WorkAndTools, 0.90f, true},
    }};
    return clips;
}

} // namespace

const char* CrayonRestPoseToString(CrayonRestPose pose)
{
    return (pose == CrayonRestPose::APose) ? "A-Pose" : "T-Pose";
}

const char* CrayonBaseBuildToString(CrayonBaseBuild build)
{
    switch (build)
    {
    case CrayonBaseBuild::Neutral: return "Neutral";
    case CrayonBaseBuild::Feminine: return "Feminine";
    case CrayonBaseBuild::Masculine: return "Masculine";
    }
    return "Neutral";
}

const char* CrayonDisplayModeToString(CrayonDisplayMode mode)
{
    switch (mode)
    {
    case CrayonDisplayMode::DressedTextured: return "Dressed / Textured";
    case CrayonDisplayMode::BodyClay: return "Body / Clay";
    case CrayonDisplayMode::Weights: return "Weights";
    case CrayonDisplayMode::WireframeMesh: return "Wireframe / Mesh";
    }
    return "Dressed / Textured";
}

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

const char* CrayonLodQualityToString(CrayonLodQuality lod)
{
    switch (lod)
    {
    case CrayonLodQuality::Lod0: return "LOD 0";
    case CrayonLodQuality::Lod1: return "LOD 1";
    case CrayonLodQuality::Lod2: return "LOD 2";
    case CrayonLodQuality::Lod3: return "LOD 3";
    case CrayonLodQuality::Source: return "Source";
    }
    return "LOD 1";
}

const char* CrayonLodQualityDescription(CrayonLodQuality lod)
{
    switch (lod)
    {
    case CrayonLodQuality::Lod0: return "Close-ups";
    case CrayonLodQuality::Lod1: return "Normal play";
    case CrayonLodQuality::Lod2: return "Middle distance";
    case CrayonLodQuality::Lod3: return "Crowds";
    case CrayonLodQuality::Source: return "Original sculpt mesh";
    }
    return "Normal play";
}

std::uint32_t CrayonLodEstimatedTriangles(CrayonLodQuality lod)
{
    switch (lod)
    {
    case CrayonLodQuality::Lod0: return 32400u;
    case CrayonLodQuality::Lod1: return 16200u;
    case CrayonLodQuality::Lod2: return 7600u;
    case CrayonLodQuality::Lod3: return 3200u;
    case CrayonLodQuality::Source: return 64800u;
    }
    return 16200u;
}

const char* CrayonExpressionPresetToString(CrayonExpressionPreset expr)
{
    switch (expr)
    {
    case CrayonExpressionPreset::Neutral: return "Neutral";
    case CrayonExpressionPreset::Smile: return "Smile";
    case CrayonExpressionPreset::Laugh: return "Laugh";
    case CrayonExpressionPreset::Frown: return "Frown";
    case CrayonExpressionPreset::Surprised: return "Surprised";
    case CrayonExpressionPreset::Angry: return "Angry";
    case CrayonExpressionPreset::Focused: return "Focused";
    case CrayonExpressionPreset::Sleepy: return "Sleepy";
    }
    return "Neutral";
}

const char* CrayonHairStyleToString(CrayonHairStyle style)
{
    switch (style)
    {
    case CrayonHairStyle::SweptBack: return "Swept Back";
    case CrayonHairStyle::HalfUpBun: return "Half-Up Bun";
    case CrayonHairStyle::Short: return "Short";
    case CrayonHairStyle::Long: return "Long";
    case CrayonHairStyle::Shaved: return "Shaved";
    case CrayonHairStyle::Bob: return "Bob";
    case CrayonHairStyle::Ponytail: return "Ponytail";
    }
    return "Swept Back";
}

const char* CrayonOutfitLookToString(CrayonOutfitLook look)
{
    switch (look)
    {
    case CrayonOutfitLook::OffDuty: return "Off Duty";
    case CrayonOutfitLook::Riviera: return "Riviera";
    case CrayonOutfitLook::Gallery: return "Gallery";
    case CrayonOutfitLook::Workwear: return "Workwear";
    case CrayonOutfitLook::Weekend: return "Weekend";
    case CrayonOutfitLook::Studio: return "Studio";
    case CrayonOutfitLook::Training: return "Training";
    case CrayonOutfitLook::Jacket: return "Jacket";
    case CrayonOutfitLook::Suit: return "Suit";
    }
    return "Off Duty";
}

const char* CrayonTopGarmentToString(CrayonTopGarment top)
{
    switch (top)
    {
    case CrayonTopGarment::TShirt: return "T-shirt";
    case CrayonTopGarment::BoxyTee: return "Boxy Tee";
    case CrayonTopGarment::LongSleeve: return "Long Sleeve";
    case CrayonTopGarment::Hoodie: return "Hoodie";
    case CrayonTopGarment::Jumper: return "Jumper";
    case CrayonTopGarment::Shirt: return "Shirt";
    case CrayonTopGarment::Jacket: return "Jacket";
    }
    return "T-shirt";
}

const char* CrayonBottomGarmentToString(CrayonBottomGarment bottom)
{
    switch (bottom)
    {
    case CrayonBottomGarment::StraightJeans: return "Straight Jeans";
    case CrayonBottomGarment::SlimJeans: return "Slim Jeans";
    case CrayonBottomGarment::Chinos: return "Chinos";
    case CrayonBottomGarment::Cargos: return "Cargos";
    case CrayonBottomGarment::Joggers: return "Joggers";
    case CrayonBottomGarment::Shorts: return "Shorts";
    case CrayonBottomGarment::MidiSkirt: return "Midi Skirt";
    }
    return "Straight Jeans";
}

const char* CrayonFootwearToString(CrayonFootwear footwear)
{
    switch (footwear)
    {
    case CrayonFootwear::LeatherSneaker: return "Leather Sneaker";
    case CrayonFootwear::Runner: return "Runner";
    case CrayonFootwear::CanvasHighTop: return "Canvas High-Top";
    case CrayonFootwear::ChelseaBoot: return "Chelsea Boot";
    case CrayonFootwear::Barefoot: return "Barefoot";
    }
    return "Leather Sneaker";
}

const char* CrayonFabricTypeToString(CrayonFabricType fabric)
{
    switch (fabric)
    {
    case CrayonFabricType::Cotton: return "Cotton";
    case CrayonFabricType::Denim: return "Denim";
    case CrayonFabricType::Silk: return "Silk";
    case CrayonFabricType::Leather: return "Leather";
    case CrayonFabricType::Wool: return "Wool";
    case CrayonFabricType::Knit: return "Knit";
    }
    return "Cotton";
}

const char* CrayonMotionCategoryToString(CrayonMotionCategory category)
{
    switch (category)
    {
    case CrayonMotionCategory::Idles: return "Idles";
    case CrayonMotionCategory::Walks: return "Walks";
    case CrayonMotionCategory::Runs: return "Runs";
    case CrayonMotionCategory::Jumps: return "Jumps";
    case CrayonMotionCategory::Dance: return "Dance";
    case CrayonMotionCategory::Combat: return "Combat";
    case CrayonMotionCategory::Parkour: return "Parkour";
    case CrayonMotionCategory::Sitting: return "Sitting";
    case CrayonMotionCategory::Social: return "Social";
    case CrayonMotionCategory::Everyday: return "Everyday";
    case CrayonMotionCategory::Stealth: return "Stealth";
    case CrayonMotionCategory::Climbing: return "Climbing";
    case CrayonMotionCategory::Turns: return "Turns";
    case CrayonMotionCategory::WorkAndTools: return "Work & Tools";
    }
    return "Idles";
}

const char* CrayonExportFormatToString(CrayonExportFormat format)
{
    switch (format)
    {
    case CrayonExportFormat::Glb: return "GLB";
    case CrayonExportFormat::Vrm: return "VRM";
    case CrayonExportFormat::Fbx: return "FBX";
    case CrayonExportFormat::Gltf: return "glTF";
    case CrayonExportFormat::Bvh: return "BVH";
    case CrayonExportFormat::Obj: return "OBJ";
    }
    return "GLB";
}

const char* CrayonExportFormatExtension(CrayonExportFormat format)
{
    switch (format)
    {
    case CrayonExportFormat::Glb: return ".glb";
    case CrayonExportFormat::Vrm: return ".vrm";
    case CrayonExportFormat::Fbx: return ".fbx";
    case CrayonExportFormat::Gltf: return ".gltf";
    case CrayonExportFormat::Bvh: return ".bvh";
    case CrayonExportFormat::Obj: return ".obj";
    }
    return ".glb";
}

const char* CrayonExportFormatNotes(CrayonExportFormat format)
{
    switch (format)
    {
    case CrayonExportFormat::Glb: return "Single binary mesh, skeleton, and PBR materials.";
    case CrayonExportFormat::Vrm: return "Humanoid avatar package with normalized skeleton and attribution.";
    case CrayonExportFormat::Fbx: return "Interchange character recipe and attribution sidecar for DCC tools.";
    case CrayonExportFormat::Gltf: return "JSON scene graph with humanoid rig and material parameters.";
    case CrayonExportFormat::Bvh: return "Skeletal motion clip only (hierarchy + sampled frames).";
    case CrayonExportFormat::Obj: return "Static sculpted mesh recipe without skeletal animations.";
    }
    return "Single binary mesh, skeleton, and PBR materials.";
}

const char* CrayonCameraFocusToString(CrayonCameraFocus focus)
{
    switch (focus)
    {
    case CrayonCameraFocus::Full: return "Full";
    case CrayonCameraFocus::Face: return "Face";
    case CrayonCameraFocus::Hands: return "Hands";
    case CrayonCameraFocus::Feet: return "Feet";
    }
    return "Full";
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
    Age = ClampFinite(Age, 0.30f, 0.0f, 1.0f);
    Weight = ClampFinite(Weight, 0.50f, 0.0f, 1.0f);
    Muscle = ClampFinite(Muscle, 0.45f, 0.0f, 1.0f);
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
    // Macro build modifiers stay exact identity (1.0) at neutral defaults
    // (BaseBuild=Neutral, Age=0.30, Weight=0.50, Muscle=0.45).
    const float weightDelta = Weight - 0.50f;
    const float muscleDelta = Muscle - 0.45f;
    const float ageDelta = Age - 0.30f;

    float buildShoulder = 1.0f;
    float buildChest = 1.0f;
    float buildWaist = 1.0f;
    float buildHip = 1.0f;
    if (BaseBuild == CrayonBaseBuild::Feminine)
    {
        buildShoulder = 0.93f;
        buildChest = 0.96f;
        buildWaist = 0.92f;
        buildHip = 1.09f;
    }
    else if (BaseBuild == CrayonBaseBuild::Masculine)
    {
        buildShoulder = 1.08f;
        buildChest = 1.06f;
        buildWaist = 1.02f;
        buildHip = 0.95f;
    }

    const float effShoulder = std::clamp(ShoulderWidth * buildShoulder * (1.0f + 0.28f * muscleDelta + 0.14f * weightDelta), 0.55f, 1.85f);
    const float effChest = std::clamp(ChestDepth * buildChest * (1.0f + 0.24f * muscleDelta + 0.30f * weightDelta), 0.55f, 1.85f);
    const float effWaist = std::clamp(WaistWidth * buildWaist * (1.0f + 0.44f * weightDelta - 0.08f * muscleDelta + 0.10f * ageDelta), 0.55f, 1.95f);
    const float effHip = std::clamp(HipWidth * buildHip * (1.0f + 0.36f * weightDelta + 0.06f * ageDelta), 0.55f, 1.90f);
    const float effLimbBulk = std::clamp(LimbBulk * (1.0f + 0.32f * muscleDelta + 0.30f * weightDelta), 0.55f, 1.95f);
    const float effHead = std::clamp(HeadScale * (1.0f - 0.08f * ageDelta), 0.55f, 2.35f);

    switch (bone)
    {
    case HumanBone::Hips:
        return Vector3(effHip, 1.0f, effWaist);
    case HumanBone::Spine:
        return Vector3(effWaist, 1.0f, effChest * 0.95f);
    case HumanBone::Chest:
    case HumanBone::UpperChest:
        return Vector3(effShoulder, 1.0f, effChest);
    case HumanBone::Neck:
        return Vector3(effLimbBulk * 0.95f, NeckLength, effLimbBulk * 0.95f);
    case HumanBone::Head:
        return Vector3(effHead, effHead, effHead);
    case HumanBone::LeftShoulder:
    case HumanBone::RightShoulder:
        return Vector3(effShoulder, 1.0f, 1.0f);
    case HumanBone::LeftUpperArm:
    case HumanBone::RightUpperArm:
    case HumanBone::LeftLowerArm:
    case HumanBone::RightLowerArm:
        return Vector3(ArmLength, effLimbBulk, effLimbBulk);
    case HumanBone::LeftHand:
    case HumanBone::RightHand:
        return Vector3(HandFootScale, HandFootScale, HandFootScale);
    case HumanBone::LeftUpperLeg:
    case HumanBone::RightUpperLeg:
    case HumanBone::LeftLowerLeg:
    case HumanBone::RightLowerLeg:
        return Vector3(effLimbBulk, LegLength, effLimbBulk);
    case HumanBone::LeftFoot:
    case HumanBone::RightFoot:
    case HumanBone::LeftToes:
    case HumanBone::RightToes:
        return Vector3(HandFootScale, HandFootScale, HandFootScale);
    default:
        return Vector3(1.0f, 1.0f, 1.0f);
    }
}

void CrayonFaceParams::Sanitize()
{
    ExpressionStrength = ClampFinite(ExpressionStrength, 1.0f, 0.0f, 1.0f);
    BrowHeight = ClampFinite(BrowHeight, 0.0f, -1.0f, 1.0f);
    BrowTilt = ClampFinite(BrowTilt, 0.0f, -1.0f, 1.0f);
    EyeSize = ClampFinite(EyeSize, 0.0f, -1.0f, 1.0f);
    EyeSpacing = ClampFinite(EyeSpacing, 0.0f, -1.0f, 1.0f);
    NoseLength = ClampFinite(NoseLength, 0.0f, -1.0f, 1.0f);
    NoseWidth = ClampFinite(NoseWidth, 0.0f, -1.0f, 1.0f);
    CheekFullness = ClampFinite(CheekFullness, 0.0f, -1.0f, 1.0f);
    JawWidth = ClampFinite(JawWidth, 0.0f, -1.0f, 1.0f);
    MouthWidth = ClampFinite(MouthWidth, 0.0f, -1.0f, 1.0f);
    MouthSmile = ClampFinite(MouthSmile, 0.0f, -1.0f, 1.0f);
    TongueOut = ClampFinite(TongueOut, 0.0f, 0.0f, 1.0f);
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
    p.Age = DefaultAge;
    p.Weight = DefaultWeight;
    p.Muscle = DefaultMuscle;
    p.HeightMeters = TargetHeightMeters;
    p.HeadScale = HeadScale;
    p.ShoulderWidth = ShoulderWidthScale;
    p.ChestDepth = ChestDepthScale;
    p.WaistWidth = WaistWidthScale;
    p.HipWidth = HipWidthScale;
    p.ArmLength = LimbLengthScale;
    p.LegLength = LimbLengthScale;
    p.LimbBulk = LimbBulkScale;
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

std::span<const CrayonSkinToneInfo> GetBuiltInCrayonSkinTones()
{
    return BuiltInSkinTones();
}

std::span<const CrayonOutfitLookInfo> GetBuiltInCrayonOutfitLooks()
{
    return BuiltInOutfitLooks();
}

std::span<const CrayonFabricPhysicsInfo> GetBuiltInCrayonFabricPhysics()
{
    return BuiltInFabricPhysics();
}

std::span<const CrayonMotionClipInfo> GetBuiltInCrayonMotionClips()
{
    return BuiltInMotionClips();
}

const CrayonMotionClipInfo* FindCrayonMotionClip(std::string_view id)
{
    for (const CrayonMotionClipInfo& clip : BuiltInMotionClips())
    {
        if (clip.Id == id)
            return &clip;
    }
    return nullptr;
}

std::vector<const CrayonMotionClipInfo*> SearchCrayonMotionClips(std::string_view query,
                                                                 int categoryFilter)
{
    const std::string_view trimmed = TrimWhitespaceView(query);
    std::vector<const CrayonMotionClipInfo*> matches;
    for (const CrayonMotionClipInfo& clip : BuiltInMotionClips())
    {
        if (categoryFilter >= 0 && static_cast<int>(clip.Category) != categoryFilter)
            continue;
        if (!trimmed.empty())
        {
            const std::string_view catName = CrayonMotionCategoryToString(clip.Category);
            if (!ContainsIgnoreCase(clip.DisplayName, trimmed) &&
                !ContainsIgnoreCase(clip.Id, trimmed) &&
                !ContainsIgnoreCase(catName, trimmed))
            {
                continue;
            }
        }
        matches.push_back(&clip);
    }
    return matches;
}

void ApplyCrayonArchetypeToComponent(Components::CrayonCharacter& comp, std::size_t presetIndex)
{
    const auto presets = GetBuiltInCrayonPresets();
    const std::size_t safe = std::min<std::size_t>(presetIndex, presets.size() - 1u);
    const CrayonCharacterPreset& preset = presets[safe];
    const CrayonBodySculptParams sculpt = preset.ToSculptParams();

    comp.ArchetypeIndex = static_cast<std::uint8_t>(safe);
    comp.Age = sculpt.Age;
    comp.Weight = sculpt.Weight;
    comp.Muscle = sculpt.Muscle;
    comp.HeightMeters = sculpt.HeightMeters;
    comp.HeadScale = sculpt.HeadScale;
    comp.ShoulderWidth = sculpt.ShoulderWidth;
    comp.ChestDepth = sculpt.ChestDepth;
    comp.WaistWidth = sculpt.WaistWidth;
    comp.HipWidth = sculpt.HipWidth;
    comp.ArmLength = sculpt.ArmLength;
    comp.LegLength = sculpt.LegLength;
    comp.LimbBulk = sculpt.LimbBulk;
}

void ApplyCrayonOutfitLookToComponent(Components::CrayonCharacter& comp, CrayonOutfitLook look)
{
    const auto looks = GetBuiltInCrayonOutfitLooks();
    const std::size_t safe = std::min<std::size_t>(static_cast<std::size_t>(look), looks.size() - 1u);
    const CrayonOutfitLookInfo& info = looks[safe];
    comp.OutfitLook = static_cast<std::uint8_t>(info.Look);
    comp.TopGarment = static_cast<std::uint8_t>(info.Top);
    comp.BottomGarment = static_cast<std::uint8_t>(info.Bottom);
    comp.Footwear = static_cast<std::uint8_t>(info.Footwear);
    comp.FabricType = static_cast<std::uint8_t>(info.Fabric);
    comp.GarmentFit = info.Fit;
    ApplyCrayonFabricPhysicsToComponent(comp, info.Fabric);
}

void ApplyCrayonFabricPhysicsToComponent(Components::CrayonCharacter& comp, CrayonFabricType fabric)
{
    const auto fabrics = GetBuiltInCrayonFabricPhysics();
    const std::size_t safe = std::min<std::size_t>(static_cast<std::size_t>(fabric), fabrics.size() - 1u);
    const CrayonFabricPhysicsInfo& info = fabrics[safe];
    comp.FabricType = static_cast<std::uint8_t>(info.Fabric);
    comp.ClothStiffness = info.Stiffness;
    comp.ClothDrape = info.Drape;
    comp.ClothDamping = info.Damping;
}

void ApplyCrayonStylePresetToComponent(Components::CrayonCharacter& comp, std::size_t styleIndex)
{
    const auto styles = GetBuiltInCrayonStylePresets();
    const std::size_t safe = std::min<std::size_t>(styleIndex, styles.size() - 1u);
    const CrayonStylePreset& sp = styles[safe];
    comp.ShadingStyle = static_cast<std::uint8_t>(safe);
    comp.RimIntensity = sp.RimIntensity;
    comp.HatchDensity = sp.HatchDensity;
    comp.ClothStiffness = sp.ClothStiffness;
    comp.ClothDrape = sp.ClothDrape;
    comp.ClothDamping = sp.ClothDamping;
}

CrayonBodySculptParams ExtractCrayonSculptParams(const Components::CrayonCharacter& comp)
{
    CrayonBodySculptParams p;
    p.BaseBuild = static_cast<CrayonBaseBuild>(std::clamp(static_cast<int>(comp.BaseBuild), 0, 2));
    p.Age = comp.Age;
    p.Weight = comp.Weight;
    p.Muscle = comp.Muscle;
    p.HeightMeters = comp.HeightMeters;
    p.HeadScale = comp.HeadScale;
    p.NeckLength = comp.NeckLength;
    p.ShoulderWidth = comp.ShoulderWidth;
    p.ChestDepth = comp.ChestDepth;
    p.WaistWidth = comp.WaistWidth;
    p.HipWidth = comp.HipWidth;
    p.ArmLength = comp.ArmLength;
    p.LegLength = comp.LegLength;
    p.LimbBulk = comp.LimbBulk;
    p.HandFootScale = comp.HandFootScale;
    p.Sanitize();
    return p;
}

CrayonFaceParams ExtractCrayonFaceParams(const Components::CrayonCharacter& comp)
{
    CrayonFaceParams f;
    f.Expression = static_cast<CrayonExpressionPreset>(
        std::clamp(static_cast<int>(comp.ExpressionPreset), 0, static_cast<int>(kCrayonExpressionPresetCount) - 1));
    f.ExpressionStrength = comp.ExpressionStrength;
    f.BrowHeight = comp.BrowHeight;
    f.BrowTilt = comp.BrowTilt;
    f.EyeSize = comp.EyeSize;
    f.EyeSpacing = comp.EyeSpacing;
    f.NoseLength = comp.NoseLength;
    f.NoseWidth = comp.NoseWidth;
    f.CheekFullness = comp.CheekFullness;
    f.JawWidth = comp.JawWidth;
    f.MouthWidth = comp.MouthWidth;
    f.MouthSmile = comp.MouthSmile;
    f.TongueOut = comp.TongueOut;
    f.Sanitize();
    return f;
}

Quaternion ComputeRestPoseDelta(CrayonRestPose fromPose,
                                CrayonRestPose toPose,
                                HumanBone bone)
{
    if (fromPose == toPose)
        return Quaternion::Identity();

    const float sign = (fromPose == CrayonRestPose::TPose && toPose == CrayonRestPose::APose) ? 1.0f : -1.0f;
    if (bone == HumanBone::LeftUpperArm)
        return LeftArmDrop(sign * kAPoseArmAngleDeg);
    if (bone == HumanBone::RightUpperArm)
        return RightArmDrop(sign * kAPoseArmAngleDeg);
    return Quaternion::Identity();
}

void MirrorCrayonCanonicalPose(Animation::CanonicalHumanoidPose& inOutPose)
{
    constexpr std::array<HumanBone, 6> kCenterBones = {
        HumanBone::Hips, HumanBone::Spine, HumanBone::Chest,
        HumanBone::UpperChest, HumanBone::Neck, HumanBone::Head,
    };
    for (HumanBone bone : kCenterBones)
    {
        const std::size_t slot = static_cast<std::size_t>(bone);
        if (inOutPose.HasRotation[slot])
            inOutPose.LocalRotations[slot] = MirrorQuatYZ(inOutPose.LocalRotations[slot]);
        if (inOutPose.HasPosition[slot])
            inOutPose.LocalPositions[slot].x = -inOutPose.LocalPositions[slot].x;
    }

    constexpr std::array<std::pair<HumanBone, HumanBone>, 8> kPairs = {{
        {HumanBone::LeftShoulder, HumanBone::RightShoulder},
        {HumanBone::LeftUpperArm, HumanBone::RightUpperArm},
        {HumanBone::LeftLowerArm, HumanBone::RightLowerArm},
        {HumanBone::LeftHand, HumanBone::RightHand},
        {HumanBone::LeftUpperLeg, HumanBone::RightUpperLeg},
        {HumanBone::LeftLowerLeg, HumanBone::RightLowerLeg},
        {HumanBone::LeftFoot, HumanBone::RightFoot},
        {HumanBone::LeftToes, HumanBone::RightToes},
    }};
    for (const auto& [leftBone, rightBone] : kPairs)
    {
        const std::size_t l = static_cast<std::size_t>(leftBone);
        const std::size_t r = static_cast<std::size_t>(rightBone);
        const uint8 hasL = inOutPose.HasRotation[l];
        const uint8 hasR = inOutPose.HasRotation[r];
        const Quaternion rotL = inOutPose.LocalRotations[l];
        const Quaternion rotR = inOutPose.LocalRotations[r];

        inOutPose.HasRotation[l] = hasR;
        inOutPose.HasRotation[r] = hasL;
        inOutPose.LocalRotations[l] = hasR ? MirrorQuatYZ(rotR) : Quaternion::Identity();
        inOutPose.LocalRotations[r] = hasL ? MirrorQuatYZ(rotL) : Quaternion::Identity();

        const uint8 hasPosL = inOutPose.HasPosition[l];
        const uint8 hasPosR = inOutPose.HasPosition[r];
        const Vector3 posL = inOutPose.LocalPositions[l];
        const Vector3 posR = inOutPose.LocalPositions[r];
        inOutPose.HasPosition[l] = hasPosR;
        inOutPose.HasPosition[r] = hasPosL;
        inOutPose.LocalPositions[l] = hasPosR ? Vector3(-posR.x, posR.y, posR.z) : Vector3(0.0f, 0.0f, 0.0f);
        inOutPose.LocalPositions[r] = hasPosL ? Vector3(-posL.x, posL.y, posL.z) : Vector3(0.0f, 0.0f, 0.0f);
    }

    if (inOutPose.HasRootTranslation)
        inOutPose.RootTranslation.x = -inOutPose.RootTranslation.x;
    inOutPose.Sanitize();
}

void BuildCrayonMotionPose(std::uint8_t clipIndex,
                           float timeSeconds,
                           bool mirror,
                           Animation::CanonicalHumanoidPose& outPose)
{
    const auto clips = GetBuiltInCrayonMotionClips();
    const std::uint8_t safeIdx =
        static_cast<std::uint8_t>(std::min<std::size_t>(clipIndex, clips.size() - 1u));
    const float t = std::isfinite(timeSeconds) ? timeSeconds : 0.0f;
    const float dur = std::max(0.25f, clips[safeIdx].DurationSeconds);
    const float phase = (t / dur) * kTwoPi;
    const float s = std::sin(phase);
    const float c = std::cos(phase);
    const float s2 = std::sin(phase * 2.0f);
    const float breath = std::sin(t * kTwoPi * 0.35f);

    // Upright neutral baseline (glTF right-handed: Left=+X, Right=-X, +Y up, +Z forward).
    outPose.Reset();
    outPose.SetRotation(HumanBone::Hips, Quaternion::Identity());
    outPose.SetRotation(HumanBone::Spine, EulerX(1.5f * breath));
    outPose.SetRotation(HumanBone::Chest, EulerX(2.0f * breath));
    outPose.SetRotation(HumanBone::Head, EulerX(-1.0f * breath));
    outPose.SetRotation(HumanBone::LeftUpperArm, LeftArmDrop(62.0f));
    outPose.SetRotation(HumanBone::RightUpperArm, RightArmDrop(62.0f));
    outPose.SetRotation(HumanBone::LeftLowerArm, LeftElbowBend(12.0f));
    outPose.SetRotation(HumanBone::RightLowerArm, RightElbowBend(12.0f));
    outPose.SetRotation(HumanBone::LeftUpperLeg, Quaternion::Identity());
    outPose.SetRotation(HumanBone::RightUpperLeg, Quaternion::Identity());
    outPose.SetRotation(HumanBone::LeftLowerLeg, Quaternion::Identity());
    outPose.SetRotation(HumanBone::RightLowerLeg, Quaternion::Identity());

    switch (safeIdx)
    {
    case 0u: // Idle Relaxed
        break;

    case 1u: // Hero Stand
        outPose.SetRotation(HumanBone::Chest, EulerX(-6.0f + 1.5f * breath));
        outPose.SetRotation(HumanBone::LeftUpperArm, EulerX(-12.0f) * LeftArmDrop(42.0f));
        outPose.SetRotation(HumanBone::RightUpperArm, EulerX(-12.0f) * RightArmDrop(42.0f));
        outPose.SetRotation(HumanBone::LeftLowerArm, LeftArmDrop(46.0f) * LeftElbowBend(34.0f));
        outPose.SetRotation(HumanBone::RightLowerArm, RightArmDrop(46.0f) * RightElbowBend(34.0f));
        outPose.SetRotation(HumanBone::LeftUpperLeg, LeftLegSpread(8.0f));
        outPose.SetRotation(HumanBone::RightUpperLeg, RightLegSpread(8.0f));
        outPose.SetRotation(HumanBone::Head, EulerY(-8.0f));
        break;

    case 2u: // Casual Wave
    {
        const float wave = std::sin(t * kTwoPi * 1.15f);
        outPose.SetRotation(HumanBone::RightUpperArm, RightArmDrop(-54.0f));
        outPose.SetRotation(HumanBone::RightLowerArm, RightArmDrop(-24.0f + 22.0f * wave));
        outPose.SetRotation(HumanBone::RightHand, EulerZ(-16.0f * wave));
        outPose.SetRotation(HumanBone::Head, EulerY(10.0f) * EulerZ(5.0f * wave));
        break;
    }

    case 3u: // Walk Cycle
    {
        const float p = t * kTwoPi * 1.2f;
        const float ws = std::sin(p);
        const float wc = std::cos(p);
        outPose.SetRotation(HumanBone::Spine, EulerY(-5.0f * ws) * EulerX(4.0f));
        outPose.SetRotation(HumanBone::LeftUpperLeg, EulerX(-26.0f * ws));
        outPose.SetRotation(HumanBone::RightUpperLeg, EulerX(26.0f * ws));
        outPose.SetRotation(HumanBone::LeftLowerLeg, EulerX(42.0f * std::max(0.0f, wc) + 5.0f));
        outPose.SetRotation(HumanBone::RightLowerLeg, EulerX(42.0f * std::max(0.0f, -wc) + 5.0f));
        outPose.SetRotation(HumanBone::LeftUpperArm, EulerX(24.0f * ws) * LeftArmDrop(66.0f));
        outPose.SetRotation(HumanBone::RightUpperArm, EulerX(-24.0f * ws) * RightArmDrop(66.0f));
        outPose.SetRotation(HumanBone::LeftLowerArm, LeftElbowBend(22.0f));
        outPose.SetRotation(HumanBone::RightLowerArm, RightElbowBend(22.0f));
        break;
    }

    case 4u: // Victory Cheer
    {
        const float bounce = std::sin(t * kTwoPi * 0.9f);
        outPose.SetRotation(HumanBone::Chest, EulerX(-8.0f + 2.0f * bounce));
        outPose.SetRotation(HumanBone::LeftUpperArm, LeftArmDrop(-58.0f - 6.0f * bounce));
        outPose.SetRotation(HumanBone::RightUpperArm, RightArmDrop(-58.0f - 6.0f * bounce));
        outPose.SetRotation(HumanBone::LeftLowerArm, LeftArmDrop(-18.0f));
        outPose.SetRotation(HumanBone::RightLowerArm, RightArmDrop(-18.0f));
        outPose.SetRotation(HumanBone::Head, EulerX(-8.0f));
        break;
    }

    case 5u: // Weight Shift Idle
        outPose.SetRotation(HumanBone::Hips, EulerZ(4.5f * s) * EulerY(5.0f * s));
        outPose.SetRotation(HumanBone::Spine, EulerZ(-3.5f * s));
        outPose.SetRotation(HumanBone::Head, EulerY(14.0f * c) * EulerX(-2.0f * s));
        outPose.SetRotation(HumanBone::LeftUpperLeg, LeftLegSpread(5.0f + 3.0f * s));
        outPose.SetRotation(HumanBone::RightUpperLeg, RightLegSpread(5.0f - 3.0f * s));
        outPose.SetRotation(HumanBone::LeftLowerLeg, EulerX(8.0f * std::max(0.0f, s)));
        outPose.SetRotation(HumanBone::RightLowerLeg, EulerX(8.0f * std::max(0.0f, -s)));
        break;

    case 6u: // Stroll
        outPose.SetRotation(HumanBone::Spine, EulerY(-3.0f * s) * EulerX(2.0f));
        outPose.SetRotation(HumanBone::LeftUpperLeg, EulerX(-16.0f * s));
        outPose.SetRotation(HumanBone::RightUpperLeg, EulerX(16.0f * s));
        outPose.SetRotation(HumanBone::LeftLowerLeg, EulerX(24.0f * std::max(0.0f, c) + 4.0f));
        outPose.SetRotation(HumanBone::RightLowerLeg, EulerX(24.0f * std::max(0.0f, -c) + 4.0f));
        outPose.SetRotation(HumanBone::LeftUpperArm, EulerX(14.0f * s) * LeftArmDrop(68.0f));
        outPose.SetRotation(HumanBone::RightUpperArm, EulerX(-14.0f * s) * RightArmDrop(68.0f));
        outPose.SetRotation(HumanBone::LeftLowerArm, LeftElbowBend(16.0f));
        outPose.SetRotation(HumanBone::RightLowerArm, RightElbowBend(16.0f));
        break;

    case 7u: // Strut Walk
        outPose.SetRotation(HumanBone::Hips, EulerY(10.0f * s) * EulerZ(4.0f * s));
        outPose.SetRotation(HumanBone::Chest, EulerY(-12.0f * s) * EulerX(-4.0f));
        outPose.SetRotation(HumanBone::LeftUpperLeg, EulerX(-32.0f * s) * LeftLegSpread(-4.0f));
        outPose.SetRotation(HumanBone::RightUpperLeg, EulerX(32.0f * s) * RightLegSpread(-4.0f));
        outPose.SetRotation(HumanBone::LeftLowerLeg, EulerX(48.0f * std::max(0.0f, c) + 6.0f));
        outPose.SetRotation(HumanBone::RightLowerLeg, EulerX(48.0f * std::max(0.0f, -c) + 6.0f));
        outPose.SetRotation(HumanBone::LeftUpperArm, EulerX(34.0f * s) * LeftArmDrop(58.0f));
        outPose.SetRotation(HumanBone::RightUpperArm, EulerX(-34.0f * s) * RightArmDrop(58.0f));
        outPose.SetRotation(HumanBone::LeftLowerArm, LeftElbowBend(26.0f));
        outPose.SetRotation(HumanBone::RightLowerArm, RightElbowBend(26.0f));
        break;

    case 8u: // Jog
        outPose.SetRotation(HumanBone::Spine, EulerX(10.0f) * EulerY(-8.0f * s));
        outPose.SetRotation(HumanBone::Chest, EulerX(6.0f) * EulerY(-6.0f * s));
        outPose.SetRotation(HumanBone::LeftUpperLeg, EulerX(-42.0f * s - 8.0f));
        outPose.SetRotation(HumanBone::RightUpperLeg, EulerX(42.0f * s - 8.0f));
        outPose.SetRotation(HumanBone::LeftLowerLeg, EulerX(74.0f * std::max(0.0f, c) + 18.0f));
        outPose.SetRotation(HumanBone::RightLowerLeg, EulerX(74.0f * std::max(0.0f, -c) + 18.0f));
        outPose.SetRotation(HumanBone::LeftUpperArm, EulerX(42.0f * s) * LeftArmDrop(62.0f));
        outPose.SetRotation(HumanBone::RightUpperArm, EulerX(-42.0f * s) * RightArmDrop(62.0f));
        outPose.SetRotation(HumanBone::LeftLowerArm, LeftElbowBend(76.0f));
        outPose.SetRotation(HumanBone::RightLowerArm, RightElbowBend(76.0f));
        break;

    case 9u: // Sprint
        outPose.SetRotation(HumanBone::Spine, EulerX(18.0f) * EulerY(-12.0f * s));
        outPose.SetRotation(HumanBone::Chest, EulerX(10.0f) * EulerY(-10.0f * s));
        outPose.SetRotation(HumanBone::Head, EulerX(-14.0f));
        outPose.SetRotation(HumanBone::LeftUpperLeg, EulerX(-62.0f * s - 12.0f));
        outPose.SetRotation(HumanBone::RightUpperLeg, EulerX(62.0f * s - 12.0f));
        outPose.SetRotation(HumanBone::LeftLowerLeg, EulerX(98.0f * std::max(0.0f, c) + 22.0f));
        outPose.SetRotation(HumanBone::RightLowerLeg, EulerX(98.0f * std::max(0.0f, -c) + 22.0f));
        outPose.SetRotation(HumanBone::LeftUpperArm, EulerX(64.0f * s) * LeftArmDrop(56.0f));
        outPose.SetRotation(HumanBone::RightUpperArm, EulerX(-64.0f * s) * RightArmDrop(56.0f));
        outPose.SetRotation(HumanBone::LeftLowerArm, LeftElbowBend(94.0f));
        outPose.SetRotation(HumanBone::RightLowerArm, RightElbowBend(94.0f));
        break;

    case 10u: // Vertical Jump
    {
        const float air = std::max(0.0f, s);
        const float crouch = std::max(0.0f, -s);
        outPose.SetRotation(HumanBone::Spine, EulerX(16.0f * crouch - 8.0f * air));
        outPose.SetRotation(HumanBone::LeftUpperLeg, EulerX(-48.0f * crouch - 28.0f * air));
        outPose.SetRotation(HumanBone::RightUpperLeg, EulerX(-48.0f * crouch - 28.0f * air));
        outPose.SetRotation(HumanBone::LeftLowerLeg, EulerX(82.0f * crouch + 56.0f * air));
        outPose.SetRotation(HumanBone::RightLowerLeg, EulerX(82.0f * crouch + 56.0f * air));
        outPose.SetRotation(HumanBone::LeftUpperArm, LeftArmDrop(56.0f - 114.0f * air + 16.0f * crouch));
        outPose.SetRotation(HumanBone::RightUpperArm, RightArmDrop(56.0f - 114.0f * air + 16.0f * crouch));
        outPose.SetRotation(HumanBone::LeftLowerArm, LeftElbowBend(28.0f));
        outPose.SetRotation(HumanBone::RightLowerArm, RightElbowBend(28.0f));
        break;
    }

    case 11u: // Star Jump
    {
        const float open = 0.5f + 0.5f * s;
        outPose.SetRotation(HumanBone::Chest, EulerX(-6.0f * open));
        outPose.SetRotation(HumanBone::LeftUpperArm, LeftArmDrop(54.0f - 110.0f * open));
        outPose.SetRotation(HumanBone::RightUpperArm, RightArmDrop(54.0f - 110.0f * open));
        outPose.SetRotation(HumanBone::LeftUpperLeg, LeftLegSpread(26.0f * open));
        outPose.SetRotation(HumanBone::RightUpperLeg, RightLegSpread(26.0f * open));
        outPose.SetRotation(HumanBone::LeftLowerLeg, EulerX(18.0f * (1.0f - open)));
        outPose.SetRotation(HumanBone::RightLowerLeg, EulerX(18.0f * (1.0f - open)));
        break;
    }

    case 12u: // Dance Groove
        outPose.SetRotation(HumanBone::Hips, EulerZ(10.0f * s) * EulerY(12.0f * c));
        outPose.SetRotation(HumanBone::Spine, EulerZ(-8.0f * s) * EulerX(6.0f * s2));
        outPose.SetRotation(HumanBone::Chest, EulerY(-14.0f * c) * EulerZ(6.0f * s));
        outPose.SetRotation(HumanBone::Head, EulerZ(-8.0f * s) * EulerX(6.0f * s2));
        outPose.SetRotation(HumanBone::LeftUpperArm, EulerX(-18.0f * c) * LeftArmDrop(32.0f - 24.0f * s));
        outPose.SetRotation(HumanBone::RightUpperArm, EulerX(18.0f * c) * RightArmDrop(32.0f - 24.0f * s));
        outPose.SetRotation(HumanBone::LeftLowerArm, LeftElbowBend(62.0f) * LeftArmDrop(-16.0f * s));
        outPose.SetRotation(HumanBone::RightLowerArm, RightElbowBend(62.0f) * RightArmDrop(-16.0f * s));
        outPose.SetRotation(HumanBone::LeftUpperLeg, EulerX(-16.0f - 10.0f * s2));
        outPose.SetRotation(HumanBone::RightUpperLeg, EulerX(-16.0f + 10.0f * s2));
        outPose.SetRotation(HumanBone::LeftLowerLeg, EulerX(30.0f + 16.0f * s2));
        outPose.SetRotation(HumanBone::RightLowerLeg, EulerX(30.0f - 16.0f * s2));
        break;

    case 13u: // Dance Twist
        outPose.SetRotation(HumanBone::Hips, EulerY(34.0f * s));
        outPose.SetRotation(HumanBone::Spine, EulerY(-24.0f * s));
        outPose.SetRotation(HumanBone::Chest, EulerY(-22.0f * s));
        outPose.SetRotation(HumanBone::LeftUpperArm, EulerX(-38.0f * s) * LeftArmDrop(42.0f));
        outPose.SetRotation(HumanBone::RightUpperArm, EulerX(38.0f * s) * RightArmDrop(42.0f));
        outPose.SetRotation(HumanBone::LeftLowerArm, LeftElbowBend(82.0f));
        outPose.SetRotation(HumanBone::RightLowerArm, RightElbowBend(82.0f));
        outPose.SetRotation(HumanBone::LeftUpperLeg, EulerX(-24.0f) * EulerY(-18.0f * s));
        outPose.SetRotation(HumanBone::RightUpperLeg, EulerX(-24.0f) * EulerY(-18.0f * s));
        outPose.SetRotation(HumanBone::LeftLowerLeg, EulerX(44.0f));
        outPose.SetRotation(HumanBone::RightLowerLeg, EulerX(44.0f));
        break;

    case 14u: // Dance Flourish
        outPose.SetRotation(HumanBone::Hips, EulerY(28.0f * s));
        outPose.SetRotation(HumanBone::Chest, EulerY(20.0f * c) * EulerX(-8.0f));
        outPose.SetRotation(HumanBone::LeftUpperArm, EulerX(-24.0f * c) * LeftArmDrop(-36.0f - 18.0f * s));
        outPose.SetRotation(HumanBone::RightUpperArm, EulerX(24.0f * s) * RightArmDrop(32.0f + 22.0f * c));
        outPose.SetRotation(HumanBone::LeftLowerArm, LeftArmDrop(-24.0f));
        outPose.SetRotation(HumanBone::RightLowerArm, RightElbowBend(58.0f));
        outPose.SetRotation(HumanBone::LeftUpperLeg, EulerX(-14.0f * s) * LeftLegSpread(8.0f));
        outPose.SetRotation(HumanBone::RightUpperLeg, EulerX(14.0f * s) * RightLegSpread(8.0f));
        break;

    case 15u: // Boxing Guard
        outPose.SetRotation(HumanBone::Hips, EulerY(-24.0f) * EulerZ(6.0f * s));
        outPose.SetRotation(HumanBone::Spine, EulerX(12.0f) * EulerZ(-4.0f * s));
        outPose.SetRotation(HumanBone::Head, EulerY(22.0f) * EulerX(6.0f));
        outPose.SetRotation(HumanBone::LeftUpperArm, EulerX(-58.0f) * LeftArmDrop(42.0f));
        outPose.SetRotation(HumanBone::RightUpperArm, EulerX(-66.0f) * RightArmDrop(46.0f));
        outPose.SetRotation(HumanBone::LeftLowerArm, LeftElbowBend(98.0f));
        outPose.SetRotation(HumanBone::RightLowerArm, RightElbowBend(108.0f));
        outPose.SetRotation(HumanBone::LeftUpperLeg, EulerX(-24.0f) * LeftLegSpread(8.0f));
        outPose.SetRotation(HumanBone::RightUpperLeg, EulerX(10.0f) * RightLegSpread(10.0f));
        outPose.SetRotation(HumanBone::LeftLowerLeg, EulerX(38.0f));
        outPose.SetRotation(HumanBone::RightLowerLeg, EulerX(26.0f));
        break;

    case 16u: // Punch Combo
    {
        const float leftJab = std::max(0.0f, s);
        const float rightCross = std::max(0.0f, -s);
        outPose.SetRotation(HumanBone::Hips, EulerY(-18.0f + 24.0f * rightCross));
        outPose.SetRotation(HumanBone::Chest, EulerY(22.0f * rightCross - 18.0f * leftJab) * EulerX(10.0f));
        outPose.SetRotation(HumanBone::LeftUpperArm, EulerX(-64.0f - 28.0f * leftJab) * LeftArmDrop(44.0f - 24.0f * leftJab));
        outPose.SetRotation(HumanBone::LeftLowerArm, LeftElbowBend(102.0f * (1.0f - 0.85f * leftJab)));
        outPose.SetRotation(HumanBone::RightUpperArm, EulerX(-64.0f - 30.0f * rightCross) * RightArmDrop(44.0f - 24.0f * rightCross));
        outPose.SetRotation(HumanBone::RightLowerArm, RightElbowBend(106.0f * (1.0f - 0.88f * rightCross)));
        outPose.SetRotation(HumanBone::LeftUpperLeg, EulerX(-22.0f));
        outPose.SetRotation(HumanBone::RightUpperLeg, EulerX(12.0f));
        outPose.SetRotation(HumanBone::LeftLowerLeg, EulerX(32.0f));
        outPose.SetRotation(HumanBone::RightLowerLeg, EulerX(22.0f));
        break;
    }

    case 17u: // Front Kick
    {
        const float kick = std::max(0.0f, s);
        outPose.SetRotation(HumanBone::Spine, EulerX(-14.0f * kick) * EulerY(-14.0f * kick));
        outPose.SetRotation(HumanBone::RightUpperLeg, EulerX(-86.0f * kick));
        outPose.SetRotation(HumanBone::RightLowerLeg, EulerX(88.0f * std::max(0.0f, c) * (1.0f - 0.7f * kick)));
        outPose.SetRotation(HumanBone::LeftUpperLeg, EulerX(-12.0f * kick));
        outPose.SetRotation(HumanBone::LeftLowerLeg, EulerX(20.0f * kick));
        outPose.SetRotation(HumanBone::LeftUpperArm, EulerX(-48.0f) * LeftArmDrop(46.0f));
        outPose.SetRotation(HumanBone::RightUpperArm, EulerX(-34.0f) * RightArmDrop(54.0f));
        outPose.SetRotation(HumanBone::LeftLowerArm, LeftElbowBend(86.0f));
        outPose.SetRotation(HumanBone::RightLowerArm, RightElbowBend(80.0f));
        break;
    }

    case 18u: // Vault Leap
    {
        const float tuck = 0.5f + 0.5f * s;
        outPose.SetRotation(HumanBone::Spine, EulerX(26.0f * tuck));
        outPose.SetRotation(HumanBone::Chest, EulerX(14.0f * tuck) * EulerY(-16.0f * tuck));
        outPose.SetRotation(HumanBone::LeftUpperArm, EulerX(-76.0f * tuck) * LeftArmDrop(32.0f));
        outPose.SetRotation(HumanBone::RightUpperArm, EulerX(-24.0f * tuck) * RightArmDrop(42.0f));
        outPose.SetRotation(HumanBone::LeftUpperLeg, EulerX(-72.0f * tuck));
        outPose.SetRotation(HumanBone::RightUpperLeg, EulerX(-58.0f * tuck));
        outPose.SetRotation(HumanBone::LeftLowerLeg, EulerX(112.0f * tuck));
        outPose.SetRotation(HumanBone::RightLowerLeg, EulerX(96.0f * tuck));
        break;
    }

    case 19u: // Three-Point Land
    {
        const float drop = 0.5f + 0.5f * std::cos(phase);
        outPose.SetRotation(HumanBone::Spine, EulerX(38.0f * drop));
        outPose.SetRotation(HumanBone::Head, EulerX(-28.0f * drop));
        outPose.SetRotation(HumanBone::RightUpperArm, EulerX(-68.0f * drop) * RightArmDrop(22.0f));
        outPose.SetRotation(HumanBone::LeftUpperArm, EulerX(28.0f * drop) * LeftArmDrop(42.0f));
        outPose.SetRotation(HumanBone::LeftLowerArm, LeftElbowBend(52.0f * drop));
        outPose.SetRotation(HumanBone::LeftUpperLeg, EulerX(-74.0f * drop));
        outPose.SetRotation(HumanBone::LeftLowerLeg, EulerX(104.0f * drop));
        outPose.SetRotation(HumanBone::RightUpperLeg, EulerX(-26.0f * drop));
        outPose.SetRotation(HumanBone::RightLowerLeg, EulerX(88.0f * drop));
        break;
    }

    case 20u: // Sit Relaxed
        outPose.SetRotation(HumanBone::Spine, EulerX(-4.0f + 1.5f * breath));
        outPose.SetRotation(HumanBone::LeftUpperLeg, EulerX(-86.0f) * LeftLegSpread(6.0f));
        outPose.SetRotation(HumanBone::RightUpperLeg, EulerX(-86.0f) * RightLegSpread(6.0f));
        outPose.SetRotation(HumanBone::LeftLowerLeg, EulerX(84.0f));
        outPose.SetRotation(HumanBone::RightLowerLeg, EulerX(84.0f));
        outPose.SetRotation(HumanBone::LeftUpperArm, EulerX(-24.0f) * LeftArmDrop(58.0f));
        outPose.SetRotation(HumanBone::RightUpperArm, EulerX(-24.0f) * RightArmDrop(58.0f));
        outPose.SetRotation(HumanBone::LeftLowerArm, LeftElbowBend(48.0f));
        outPose.SetRotation(HumanBone::RightLowerArm, RightElbowBend(48.0f));
        break;

    case 21u: // Sit Typing
        outPose.SetRotation(HumanBone::Spine, EulerX(10.0f));
        outPose.SetRotation(HumanBone::Head, EulerX(12.0f));
        outPose.SetRotation(HumanBone::LeftUpperLeg, EulerX(-88.0f));
        outPose.SetRotation(HumanBone::RightUpperLeg, EulerX(-88.0f));
        outPose.SetRotation(HumanBone::LeftLowerLeg, EulerX(88.0f));
        outPose.SetRotation(HumanBone::RightLowerLeg, EulerX(88.0f));
        outPose.SetRotation(HumanBone::LeftUpperArm, EulerX(-36.0f) * LeftArmDrop(56.0f));
        outPose.SetRotation(HumanBone::RightUpperArm, EulerX(-36.0f) * RightArmDrop(56.0f));
        outPose.SetRotation(HumanBone::LeftLowerArm, LeftElbowBend(76.0f - 8.0f * s2));
        outPose.SetRotation(HumanBone::RightLowerArm, RightElbowBend(76.0f + 8.0f * s2));
        break;

    case 22u: // Polite Bow
    {
        const float bow = 0.5f - 0.5f * c;
        outPose.SetRotation(HumanBone::Spine, EulerX(26.0f * bow));
        outPose.SetRotation(HumanBone::Chest, EulerX(16.0f * bow));
        outPose.SetRotation(HumanBone::Head, EulerX(12.0f * bow));
        outPose.SetRotation(HumanBone::LeftUpperArm, EulerX(10.0f * bow) * LeftArmDrop(68.0f));
        outPose.SetRotation(HumanBone::RightUpperArm, EulerX(10.0f * bow) * RightArmDrop(68.0f));
        break;
    }

    case 23u: // Applause
    {
        const float clap = 0.5f + 0.5f * std::sin(t * kTwoPi * 2.4f);
        outPose.SetRotation(HumanBone::Chest, EulerX(-4.0f + 2.0f * clap));
        outPose.SetRotation(HumanBone::LeftUpperArm, EulerX(-42.0f) * LeftArmDrop(46.0f));
        outPose.SetRotation(HumanBone::RightUpperArm, EulerX(-42.0f) * RightArmDrop(46.0f));
        outPose.SetRotation(HumanBone::LeftLowerArm, LeftElbowBend(68.0f + 22.0f * clap));
        outPose.SetRotation(HumanBone::RightLowerArm, RightElbowBend(68.0f + 22.0f * clap));
        break;
    }

    case 24u: // Phone Call
        outPose.SetRotation(HumanBone::Head, EulerZ(-8.0f) * EulerX(5.0f * s));
        outPose.SetRotation(HumanBone::RightUpperArm, EulerX(-66.0f) * RightArmDrop(46.0f));
        outPose.SetRotation(HumanBone::RightLowerArm, RightElbowBend(118.0f));
        outPose.SetRotation(HumanBone::LeftUpperArm, EulerX(-10.0f * s) * LeftArmDrop(58.0f));
        outPose.SetRotation(HumanBone::LeftLowerArm, LeftElbowBend(34.0f));
        break;

    case 25u: // Stretch Warmup
    {
        const float reach = 0.5f - 0.5f * c;
        outPose.SetRotation(HumanBone::Spine, EulerZ(14.0f * s) * EulerX(-6.0f * reach));
        outPose.SetRotation(HumanBone::LeftUpperArm, LeftArmDrop(68.0f - 128.0f * reach));
        outPose.SetRotation(HumanBone::RightUpperArm, RightArmDrop(68.0f - 128.0f * reach));
        outPose.SetRotation(HumanBone::LeftLowerArm, LeftArmDrop(-12.0f * reach));
        outPose.SetRotation(HumanBone::RightLowerArm, RightArmDrop(-12.0f * reach));
        outPose.SetRotation(HumanBone::LeftUpperLeg, LeftLegSpread(10.0f));
        outPose.SetRotation(HumanBone::RightUpperLeg, RightLegSpread(10.0f));
        break;
    }

    case 26u: // Crouch Sneak
        outPose.SetRotation(HumanBone::Spine, EulerX(24.0f) * EulerY(-6.0f * s));
        outPose.SetRotation(HumanBone::Head, EulerX(-16.0f));
        outPose.SetRotation(HumanBone::LeftUpperLeg, EulerX(-44.0f - 22.0f * s));
        outPose.SetRotation(HumanBone::RightUpperLeg, EulerX(-44.0f + 22.0f * s));
        outPose.SetRotation(HumanBone::LeftLowerLeg, EulerX(74.0f + 24.0f * std::max(0.0f, c)));
        outPose.SetRotation(HumanBone::RightLowerLeg, EulerX(74.0f + 24.0f * std::max(0.0f, -c)));
        outPose.SetRotation(HumanBone::LeftUpperArm, EulerX(-22.0f + 16.0f * s) * LeftArmDrop(52.0f));
        outPose.SetRotation(HumanBone::RightUpperArm, EulerX(-22.0f - 16.0f * s) * RightArmDrop(52.0f));
        outPose.SetRotation(HumanBone::LeftLowerArm, LeftElbowBend(56.0f));
        outPose.SetRotation(HumanBone::RightLowerArm, RightElbowBend(56.0f));
        break;

    case 27u: // Low Stalk
        outPose.SetRotation(HumanBone::Spine, EulerX(30.0f));
        outPose.SetRotation(HumanBone::Head, EulerX(-22.0f) * EulerY(24.0f * s));
        outPose.SetRotation(HumanBone::LeftUpperLeg, EulerX(-58.0f) * LeftLegSpread(8.0f));
        outPose.SetRotation(HumanBone::RightUpperLeg, EulerX(-42.0f) * RightLegSpread(8.0f));
        outPose.SetRotation(HumanBone::LeftLowerLeg, EulerX(94.0f));
        outPose.SetRotation(HumanBone::RightLowerLeg, EulerX(78.0f));
        outPose.SetRotation(HumanBone::LeftUpperArm, EulerX(-44.0f) * LeftArmDrop(48.0f));
        outPose.SetRotation(HumanBone::RightUpperArm, EulerX(-34.0f) * RightArmDrop(48.0f));
        outPose.SetRotation(HumanBone::LeftLowerArm, LeftElbowBend(72.0f));
        outPose.SetRotation(HumanBone::RightLowerArm, RightElbowBend(68.0f));
        break;

    case 28u: // Ladder Climb
        outPose.SetRotation(HumanBone::Spine, EulerX(8.0f) * EulerY(8.0f * s));
        outPose.SetRotation(HumanBone::Head, EulerX(-14.0f));
        outPose.SetRotation(HumanBone::LeftUpperArm, EulerX(-108.0f - 32.0f * s) * LeftArmDrop(26.0f));
        outPose.SetRotation(HumanBone::RightUpperArm, EulerX(-108.0f + 32.0f * s) * RightArmDrop(26.0f));
        outPose.SetRotation(HumanBone::LeftLowerArm, LeftElbowBend(52.0f - 22.0f * s));
        outPose.SetRotation(HumanBone::RightLowerArm, RightElbowBend(52.0f + 22.0f * s));
        outPose.SetRotation(HumanBone::LeftUpperLeg, EulerX(-38.0f + 30.0f * s));
        outPose.SetRotation(HumanBone::RightUpperLeg, EulerX(-38.0f - 30.0f * s));
        outPose.SetRotation(HumanBone::LeftLowerLeg, EulerX(56.0f - 34.0f * s));
        outPose.SetRotation(HumanBone::RightLowerLeg, EulerX(56.0f + 34.0f * s));
        break;

    case 29u: // Ledge Pull-Up
    {
        const float pull = 0.5f + 0.5f * s;
        outPose.SetRotation(HumanBone::Spine, EulerX(12.0f * pull));
        outPose.SetRotation(HumanBone::LeftUpperArm, EulerX(-146.0f + 54.0f * pull) * LeftArmDrop(24.0f));
        outPose.SetRotation(HumanBone::RightUpperArm, EulerX(-146.0f + 54.0f * pull) * RightArmDrop(24.0f));
        outPose.SetRotation(HumanBone::LeftLowerArm, LeftElbowBend(16.0f + 96.0f * pull));
        outPose.SetRotation(HumanBone::RightLowerArm, RightElbowBend(16.0f + 96.0f * pull));
        outPose.SetRotation(HumanBone::LeftUpperLeg, EulerX(-26.0f * pull));
        outPose.SetRotation(HumanBone::RightUpperLeg, EulerX(-26.0f * pull));
        outPose.SetRotation(HumanBone::LeftLowerLeg, EulerX(52.0f * pull));
        outPose.SetRotation(HumanBone::RightLowerLeg, EulerX(52.0f * pull));
        break;
    }

    case 30u: // Pivot Turn 90
    {
        const float turn = 0.5f - 0.5f * c;
        outPose.SetRotation(HumanBone::Hips, EulerY(90.0f * turn));
        outPose.SetRotation(HumanBone::Chest, EulerY(18.0f * s));
        outPose.SetRotation(HumanBone::Head, EulerY(14.0f * s));
        outPose.SetRotation(HumanBone::LeftUpperLeg, EulerX(-14.0f * std::abs(s)));
        outPose.SetRotation(HumanBone::RightUpperLeg, EulerX(12.0f * std::abs(s)));
        outPose.SetRotation(HumanBone::LeftLowerLeg, EulerX(26.0f * std::abs(s)));
        break;
    }

    case 31u: // Hammer Strike
    {
        const float swing = std::sin(phase);
        const float raise = std::max(0.0f, swing);
        const float strike = std::max(0.0f, -swing);
        outPose.SetRotation(HumanBone::Spine, EulerX(16.0f * strike - 10.0f * raise) * EulerY(14.0f * swing));
        outPose.SetRotation(HumanBone::RightUpperArm, EulerX(-138.0f * raise - 34.0f * strike) * RightArmDrop(32.0f));
        outPose.SetRotation(HumanBone::RightLowerArm, RightElbowBend(72.0f * raise + 24.0f * strike));
        outPose.SetRotation(HumanBone::LeftUpperArm, EulerX(-38.0f) * LeftArmDrop(52.0f));
        outPose.SetRotation(HumanBone::LeftLowerArm, LeftElbowBend(62.0f));
        outPose.SetRotation(HumanBone::LeftUpperLeg, EulerX(-16.0f));
        outPose.SetRotation(HumanBone::LeftLowerLeg, EulerX(22.0f));
        break;
    }

    case 32u: // Sawing Motion
        outPose.SetRotation(HumanBone::Spine, EulerX(24.0f) * EulerY(10.0f * s));
        outPose.SetRotation(HumanBone::RightUpperArm, EulerX(-48.0f - 26.0f * s) * RightArmDrop(44.0f));
        outPose.SetRotation(HumanBone::RightLowerArm, RightElbowBend(56.0f - 34.0f * s));
        outPose.SetRotation(HumanBone::LeftUpperArm, EulerX(-44.0f) * LeftArmDrop(50.0f));
        outPose.SetRotation(HumanBone::LeftLowerArm, LeftElbowBend(48.0f));
        outPose.SetRotation(HumanBone::LeftUpperLeg, EulerX(-26.0f));
        outPose.SetRotation(HumanBone::RightUpperLeg, EulerX(14.0f));
        outPose.SetRotation(HumanBone::LeftLowerLeg, EulerX(36.0f));
        outPose.SetRotation(HumanBone::RightLowerLeg, EulerX(18.0f));
        break;

    default:
        break;
    }

    if (mirror)
        MirrorCrayonCanonicalPose(outPose);

    outPose.Sanitize();
}

void BuildCrayonPreviewPose(CrayonPreviewPose pose,
                            float timeSeconds,
                            Animation::CanonicalHumanoidPose& outPose)
{
    BuildCrayonMotionPose(static_cast<std::uint8_t>(pose), timeSeconds, false, outPose);
}

void EvaluateCrayonFacialPose(const CrayonFaceParams& face,
                              float timeSeconds,
                              Animation::FacialPose& outPose)
{
    CrayonFaceParams p = face;
    p.Sanitize();
    outPose.Reset();

    const float s = p.ExpressionStrength;
    switch (p.Expression)
    {
    case CrayonExpressionPreset::Neutral:
        break;
    case CrayonExpressionPreset::Smile:
        AddFacialWeight(outPose, FacialChannel::MouthSmileLeft, 0.72f * s);
        AddFacialWeight(outPose, FacialChannel::MouthSmileRight, 0.72f * s);
        AddFacialWeight(outPose, FacialChannel::CheekSquintLeft, 0.42f * s);
        AddFacialWeight(outPose, FacialChannel::CheekSquintRight, 0.42f * s);
        AddFacialWeight(outPose, FacialChannel::BrowOuterUpLeft, 0.14f * s);
        AddFacialWeight(outPose, FacialChannel::BrowOuterUpRight, 0.14f * s);
        break;
    case CrayonExpressionPreset::Laugh:
        AddFacialWeight(outPose, FacialChannel::MouthSmileLeft, 0.92f * s);
        AddFacialWeight(outPose, FacialChannel::MouthSmileRight, 0.92f * s);
        AddFacialWeight(outPose, FacialChannel::JawOpen, 0.56f * s);
        AddFacialWeight(outPose, FacialChannel::CheekSquintLeft, 0.78f * s);
        AddFacialWeight(outPose, FacialChannel::CheekSquintRight, 0.78f * s);
        AddFacialWeight(outPose, FacialChannel::EyeSquintLeft, 0.52f * s);
        AddFacialWeight(outPose, FacialChannel::EyeSquintRight, 0.52f * s);
        AddFacialWeight(outPose, FacialChannel::BrowInnerUp, 0.25f * s);
        break;
    case CrayonExpressionPreset::Frown:
        AddFacialWeight(outPose, FacialChannel::MouthFrownLeft, 0.78f * s);
        AddFacialWeight(outPose, FacialChannel::MouthFrownRight, 0.78f * s);
        AddFacialWeight(outPose, FacialChannel::BrowInnerUp, 0.54f * s);
        AddFacialWeight(outPose, FacialChannel::BrowDownLeft, 0.28f * s);
        AddFacialWeight(outPose, FacialChannel::BrowDownRight, 0.28f * s);
        AddFacialWeight(outPose, FacialChannel::MouthShrugLower, 0.35f * s);
        break;
    case CrayonExpressionPreset::Surprised:
        AddFacialWeight(outPose, FacialChannel::JawOpen, 0.64f * s);
        AddFacialWeight(outPose, FacialChannel::MouthFunnel, 0.42f * s);
        AddFacialWeight(outPose, FacialChannel::EyeWideLeft, 0.85f * s);
        AddFacialWeight(outPose, FacialChannel::EyeWideRight, 0.85f * s);
        AddFacialWeight(outPose, FacialChannel::BrowInnerUp, 0.82f * s);
        AddFacialWeight(outPose, FacialChannel::BrowOuterUpLeft, 0.72f * s);
        AddFacialWeight(outPose, FacialChannel::BrowOuterUpRight, 0.72f * s);
        break;
    case CrayonExpressionPreset::Angry:
        AddFacialWeight(outPose, FacialChannel::BrowDownLeft, 0.90f * s);
        AddFacialWeight(outPose, FacialChannel::BrowDownRight, 0.90f * s);
        AddFacialWeight(outPose, FacialChannel::NoseSneerLeft, 0.68f * s);
        AddFacialWeight(outPose, FacialChannel::NoseSneerRight, 0.68f * s);
        AddFacialWeight(outPose, FacialChannel::EyeSquintLeft, 0.45f * s);
        AddFacialWeight(outPose, FacialChannel::EyeSquintRight, 0.45f * s);
        AddFacialWeight(outPose, FacialChannel::MouthFrownLeft, 0.58f * s);
        AddFacialWeight(outPose, FacialChannel::MouthFrownRight, 0.58f * s);
        AddFacialWeight(outPose, FacialChannel::MouthPressLeft, 0.55f * s);
        AddFacialWeight(outPose, FacialChannel::MouthPressRight, 0.55f * s);
        break;
    case CrayonExpressionPreset::Focused:
        AddFacialWeight(outPose, FacialChannel::BrowDownLeft, 0.42f * s);
        AddFacialWeight(outPose, FacialChannel::BrowDownRight, 0.42f * s);
        AddFacialWeight(outPose, FacialChannel::EyeSquintLeft, 0.36f * s);
        AddFacialWeight(outPose, FacialChannel::EyeSquintRight, 0.36f * s);
        AddFacialWeight(outPose, FacialChannel::MouthPressLeft, 0.32f * s);
        AddFacialWeight(outPose, FacialChannel::MouthPressRight, 0.32f * s);
        break;
    case CrayonExpressionPreset::Sleepy:
        AddFacialWeight(outPose, FacialChannel::EyeBlinkLeft, 0.62f * s);
        AddFacialWeight(outPose, FacialChannel::EyeBlinkRight, 0.62f * s);
        AddFacialWeight(outPose, FacialChannel::BrowInnerUp, 0.18f * s);
        AddFacialWeight(outPose, FacialChannel::JawOpen, 0.16f * s);
        break;
    }

    // Region sculpt offsets matching upstream (Brows, Eyes, Cheeks, Nose, Jaw, Mouth, Tongue).
    // Brows
    if (p.BrowHeight >= 0.0f)
    {
        AddFacialWeight(outPose, FacialChannel::BrowInnerUp, p.BrowHeight * 0.85f);
        AddFacialWeight(outPose, FacialChannel::BrowOuterUpLeft, p.BrowHeight * 0.75f);
        AddFacialWeight(outPose, FacialChannel::BrowOuterUpRight, p.BrowHeight * 0.75f);
    }
    else
    {
        AddFacialWeight(outPose, FacialChannel::BrowDownLeft, -p.BrowHeight * 0.85f);
        AddFacialWeight(outPose, FacialChannel::BrowDownRight, -p.BrowHeight * 0.85f);
    }
    if (p.BrowTilt >= 0.0f)
    {
        AddFacialWeight(outPose, FacialChannel::BrowOuterUpLeft, p.BrowTilt * 0.65f);
        AddFacialWeight(outPose, FacialChannel::BrowOuterUpRight, p.BrowTilt * 0.65f);
    }
    else
    {
        AddFacialWeight(outPose, FacialChannel::BrowInnerUp, -p.BrowTilt * 0.55f);
        AddFacialWeight(outPose, FacialChannel::BrowDownLeft, -p.BrowTilt * 0.35f);
        AddFacialWeight(outPose, FacialChannel::BrowDownRight, -p.BrowTilt * 0.35f);
    }

    // Eyes
    if (p.EyeSize >= 0.0f)
    {
        AddFacialWeight(outPose, FacialChannel::EyeWideLeft, p.EyeSize * 0.75f);
        AddFacialWeight(outPose, FacialChannel::EyeWideRight, p.EyeSize * 0.75f);
    }
    else
    {
        AddFacialWeight(outPose, FacialChannel::EyeSquintLeft, -p.EyeSize * 0.75f);
        AddFacialWeight(outPose, FacialChannel::EyeSquintRight, -p.EyeSize * 0.75f);
    }
    if (p.EyeSpacing >= 0.0f)
    {
        AddFacialWeight(outPose, FacialChannel::EyeLookOutLeft, p.EyeSpacing * 0.45f);
        AddFacialWeight(outPose, FacialChannel::EyeLookOutRight, p.EyeSpacing * 0.45f);
    }
    else
    {
        AddFacialWeight(outPose, FacialChannel::EyeLookInLeft, -p.EyeSpacing * 0.45f);
        AddFacialWeight(outPose, FacialChannel::EyeLookInRight, -p.EyeSpacing * 0.45f);
    }

    // Cheeks
    if (p.CheekFullness >= 0.0f)
    {
        AddFacialWeight(outPose, FacialChannel::CheekPuff, p.CheekFullness * 0.75f);
    }
    else
    {
        AddFacialWeight(outPose, FacialChannel::CheekSquintLeft, -p.CheekFullness * 0.50f);
        AddFacialWeight(outPose, FacialChannel::CheekSquintRight, -p.CheekFullness * 0.50f);
    }

    // Nose
    if (p.NoseLength >= 0.0f)
    {
        AddFacialWeight(outPose, FacialChannel::MouthUpperUpLeft, p.NoseLength * 0.25f);
        AddFacialWeight(outPose, FacialChannel::MouthUpperUpRight, p.NoseLength * 0.25f);
    }
    else
    {
        AddFacialWeight(outPose, FacialChannel::NoseSneerLeft, -p.NoseLength * 0.55f);
        AddFacialWeight(outPose, FacialChannel::NoseSneerRight, -p.NoseLength * 0.55f);
    }
    if (p.NoseWidth >= 0.0f)
    {
        AddFacialWeight(outPose, FacialChannel::NoseSneerLeft, p.NoseWidth * 0.45f);
        AddFacialWeight(outPose, FacialChannel::NoseSneerRight, p.NoseWidth * 0.45f);
    }

    // Jaw
    if (p.JawWidth >= 0.0f)
    {
        AddFacialWeight(outPose, FacialChannel::JawForward, p.JawWidth * 0.45f);
    }
    else
    {
        AddFacialWeight(outPose, FacialChannel::MouthClose, -p.JawWidth * 0.45f);
    }

    // Mouth
    if (p.MouthWidth >= 0.0f)
    {
        AddFacialWeight(outPose, FacialChannel::MouthStretchLeft, p.MouthWidth * 0.75f);
        AddFacialWeight(outPose, FacialChannel::MouthStretchRight, p.MouthWidth * 0.75f);
    }
    else
    {
        AddFacialWeight(outPose, FacialChannel::MouthPucker, -p.MouthWidth * 0.75f);
    }
    if (p.MouthSmile >= 0.0f)
    {
        AddFacialWeight(outPose, FacialChannel::MouthSmileLeft, p.MouthSmile * 0.85f);
        AddFacialWeight(outPose, FacialChannel::MouthSmileRight, p.MouthSmile * 0.85f);
    }
    else
    {
        AddFacialWeight(outPose, FacialChannel::MouthFrownLeft, -p.MouthSmile * 0.85f);
        AddFacialWeight(outPose, FacialChannel::MouthFrownRight, -p.MouthSmile * 0.85f);
    }

    // Tongue
    if (p.TongueOut > 0.0f)
    {
        AddFacialWeight(outPose, FacialChannel::TongueOut, p.TongueOut);
        AddFacialWeight(outPose, FacialChannel::JawOpen, p.TongueOut * 0.35f);
    }

    // Subtle periodic blink when animating with a positive clock.
    if (std::isfinite(timeSeconds) && timeSeconds > 0.0f)
    {
        const float cycle = std::fmod(timeSeconds, 4.2f);
        if (cycle > 3.98f && cycle < 4.14f)
        {
            const float u = (cycle - 3.98f) / 0.16f;
            const float blink = std::sin(u * std::numbers::pi_v<float>);
            AddFacialWeight(outPose, FacialChannel::EyeBlinkLeft, blink * 0.85f);
            AddFacialWeight(outPose, FacialChannel::EyeBlinkRight, blink * 0.85f);
        }
    }

    outPose.Clamp();
}

std::string WriteAttributionSidecar(const CrayonAttributionInfo& info)
{
    Json doc;
    doc["schema"] = "lucia.crayon.attribution";
    doc["version"] = 2;
    doc["title"] = info.Title;
    doc["author"] = info.Author;
    doc["license"] = info.License;
    doc["sourceUrl"] = info.SourceUrl;
    doc["notes"] = info.Notes;
    doc["exportFormat"] = info.ExportFormat;
    doc["lodQuality"] = info.LodQuality;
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
    outInfo.Notes = doc.value("notes", "Made with Crayon Humans.");
    outInfo.ExportFormat = doc.value("exportFormat", "GLB");
    outInfo.LodQuality = doc.value("lodQuality", "LOD 1");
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

std::string BuildCrayonBvhExport(const Components::CrayonCharacter& comp, std::uint32_t frameRate)
{
    const std::uint32_t fps = std::clamp(frameRate, 12u, 120u);
    const auto clips = GetBuiltInCrayonMotionClips();
    const std::uint8_t idx =
        static_cast<std::uint8_t>(std::min<std::size_t>(comp.PreviewPose, clips.size() - 1u));
    const float duration = std::max(0.25f, clips[idx].DurationSeconds);
    const std::uint32_t frames = std::max(2u, static_cast<std::uint32_t>(std::lround(duration * static_cast<float>(fps))));
    const float heightScale = std::clamp(comp.HeightMeters / 1.68f, 0.35f, 2.5f);

    std::ostringstream oss;
    oss << "HIERARCHY\n";
    oss << "ROOT Hips\n{\n";
    oss << "  OFFSET 0.000 " << (0.96f * heightScale) << " 0.000\n";
    oss << "  CHANNELS 6 Xposition Yposition Zposition Zrotation Xrotation Yrotation\n";
    oss << "  JOINT Spine\n  {\n    OFFSET 0.000 " << (0.10f * heightScale) << " 0.000\n";
    oss << "    CHANNELS 3 Zrotation Xrotation Yrotation\n";
    oss << "    JOINT Chest\n    {\n      OFFSET 0.000 " << (0.18f * heightScale) << " 0.000\n";
    oss << "      CHANNELS 3 Zrotation Xrotation Yrotation\n";
    oss << "      JOINT Head\n      {\n        OFFSET 0.000 " << (0.25f * heightScale) << " 0.000\n";
    oss << "        CHANNELS 3 Zrotation Xrotation Yrotation\n";
    oss << "        End Site\n        {\n          OFFSET 0.000 " << (0.18f * heightScale) << " 0.000\n        }\n      }\n";
    oss << "      JOINT LeftUpperArm\n      {\n        OFFSET " << (0.18f * heightScale) << " " << (0.22f * heightScale) << " 0.000\n";
    oss << "        CHANNELS 3 Zrotation Xrotation Yrotation\n";
    oss << "        JOINT LeftLowerArm\n        {\n          OFFSET " << (0.28f * heightScale) << " 0.000 0.000\n";
    oss << "          CHANNELS 3 Zrotation Xrotation Yrotation\n";
    oss << "          End Site\n          {\n            OFFSET " << (0.27f * heightScale) << " 0.000 0.000\n          }\n        }\n      }\n";
    oss << "      JOINT RightUpperArm\n      {\n        OFFSET " << (-0.18f * heightScale) << " " << (0.22f * heightScale) << " 0.000\n";
    oss << "        CHANNELS 3 Zrotation Xrotation Yrotation\n";
    oss << "        JOINT RightLowerArm\n        {\n          OFFSET " << (-0.28f * heightScale) << " 0.000 0.000\n";
    oss << "          CHANNELS 3 Zrotation Xrotation Yrotation\n";
    oss << "          End Site\n          {\n            OFFSET " << (-0.27f * heightScale) << " 0.000 0.000\n          }\n        }\n      }\n";
    oss << "    }\n  }\n";
    oss << "  JOINT LeftUpperLeg\n  {\n    OFFSET " << (0.10f * heightScale) << " 0.000 0.000\n";
    oss << "    CHANNELS 3 Zrotation Xrotation Yrotation\n";
    oss << "    JOINT LeftLowerLeg\n    {\n      OFFSET 0.000 " << (-0.45f * heightScale) << " 0.000\n";
    oss << "      CHANNELS 3 Zrotation Xrotation Yrotation\n";
    oss << "      End Site\n      {\n        OFFSET 0.000 " << (-0.45f * heightScale) << " 0.000\n      }\n    }\n  }\n";
    oss << "  JOINT RightUpperLeg\n  {\n    OFFSET " << (-0.10f * heightScale) << " 0.000 0.000\n";
    oss << "    CHANNELS 3 Zrotation Xrotation Yrotation\n";
    oss << "    JOINT RightLowerLeg\n    {\n      OFFSET 0.000 " << (-0.45f * heightScale) << " 0.000\n";
    oss << "      CHANNELS 3 Zrotation Xrotation Yrotation\n";
    oss << "      End Site\n      {\n        OFFSET 0.000 " << (-0.45f * heightScale) << " 0.000\n      }\n    }\n  }\n";
    oss << "}\n";
    oss << "MOTION\n";
    oss << "Frames: " << frames << "\n";
    oss << "Frame Time: " << (1.0f / static_cast<float>(fps)) << "\n";

    constexpr std::array<HumanBone, 12> kOrder = {
        HumanBone::Hips,
        HumanBone::Spine,
        HumanBone::Chest,
        HumanBone::Head,
        HumanBone::LeftUpperArm,
        HumanBone::LeftLowerArm,
        HumanBone::RightUpperArm,
        HumanBone::RightLowerArm,
        HumanBone::LeftUpperLeg,
        HumanBone::LeftLowerLeg,
        HumanBone::RightUpperLeg,
        HumanBone::RightLowerLeg,
    };

    Animation::CanonicalHumanoidPose pose;
    char buf[96];
    for (std::uint32_t f = 0; f < frames; ++f)
    {
        const float timeSec = static_cast<float>(f) / static_cast<float>(fps);
        BuildCrayonMotionPose(idx, timeSec, comp.MirrorPose, pose);
        std::snprintf(buf, sizeof(buf), "0.000 %.4f 0.000", 0.96f * heightScale);
        oss << buf;
        for (HumanBone b : kOrder)
        {
            const glm::vec3 euler = glm::eulerAngles(pose.GetRotation(b).GetGLM()) * kRadToDeg;
            std::snprintf(buf, sizeof(buf), " %.3f %.3f %.3f", euler.z, euler.x, euler.y);
            oss << buf;
        }
        oss << "\n";
    }
    return oss.str();
}

std::string BuildCrayonExportManifest(const Components::CrayonCharacter& comp,
                                      const CrayonAttributionInfo& attribution)
{
    const auto presets = GetBuiltInCrayonPresets();
    const auto& preset = presets[std::min<std::size_t>(comp.ArchetypeIndex, presets.size() - 1u)];
    const auto clips = GetBuiltInCrayonMotionClips();
    const auto& clip = clips[std::min<std::size_t>(comp.PreviewPose, clips.size() - 1u)];
    const auto format = static_cast<CrayonExportFormat>(
        std::clamp(static_cast<int>(comp.ExportFormat), 0, static_cast<int>(kCrayonExportFormatCount) - 1));
    const auto lod = static_cast<CrayonLodQuality>(
        std::clamp(static_cast<int>(comp.LodQuality), 0, 4));

    Json doc;
    doc["schema"] = "lucia.crayon.export";
    doc["version"] = 1;
    doc["format"] = CrayonExportFormatToString(format);
    doc["extension"] = CrayonExportFormatExtension(format);
    doc["lod"] = CrayonLodQualityToString(lod);
    doc["estimatedTriangles"] = CrayonLodEstimatedTriangles(lod);
    doc["archetype"] = preset.Id;
    doc["baseBuild"] = CrayonBaseBuildToString(static_cast<CrayonBaseBuild>(std::clamp<int>(comp.BaseBuild, 0, 2)));
    doc["heightMeters"] = comp.HeightMeters;
    doc["restPose"] = CrayonRestPoseToString(static_cast<CrayonRestPose>(std::clamp<int>(comp.TargetRestPose, 0, 1)));
    doc["expression"] = CrayonExpressionPresetToString(
        static_cast<CrayonExpressionPreset>(std::clamp<int>(comp.ExpressionPreset, 0, static_cast<int>(kCrayonExpressionPresetCount) - 1)));
    doc["hairStyle"] = CrayonHairStyleToString(
        static_cast<CrayonHairStyle>(std::clamp<int>(comp.HairStyle, 0, static_cast<int>(kCrayonHairStyleCount) - 1)));
    doc["outfitLook"] = CrayonOutfitLookToString(
        static_cast<CrayonOutfitLook>(std::clamp<int>(comp.OutfitLook, 0, static_cast<int>(kCrayonOutfitLookCount) - 1)));
    doc["topGarment"] = CrayonTopGarmentToString(
        static_cast<CrayonTopGarment>(std::clamp<int>(comp.TopGarment, 0, static_cast<int>(kCrayonTopGarmentCount) - 1)));
    doc["bottomGarment"] = CrayonBottomGarmentToString(
        static_cast<CrayonBottomGarment>(std::clamp<int>(comp.BottomGarment, 0, static_cast<int>(kCrayonBottomGarmentCount) - 1)));
    doc["footwear"] = CrayonFootwearToString(
        static_cast<CrayonFootwear>(std::clamp<int>(comp.Footwear, 0, static_cast<int>(kCrayonFootwearCount) - 1)));
    doc["fabric"] = CrayonFabricTypeToString(
        static_cast<CrayonFabricType>(std::clamp<int>(comp.FabricType, 0, static_cast<int>(kCrayonFabricTypeCount) - 1)));
    doc["motionClip"] = clip.Id;
    doc["mirrorPose"] = comp.MirrorPose;
    doc["attribution"] = {
        {"title", attribution.Title},
        {"author", attribution.Author},
        {"license", attribution.License},
        {"sourceUrl", attribution.SourceUrl},
        {"notes", attribution.Notes},
        {"modified", attribution.Modified},
    };
    return doc.dump(2) + "\n";
}

} // namespace GameEngine::CrayonHumans
