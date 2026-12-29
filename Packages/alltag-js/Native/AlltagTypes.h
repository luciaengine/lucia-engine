#pragma once

#include "Mathematics/Vector3.h"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace GameEngine::AlltagJs
{

enum class AlltagFamily : uint8_t
{
    Garden = 0u,
    Market = 1u,
    Street = 2u,
    Count = 3u,
};

enum class AlltagFinish : uint8_t
{
    Pine = 0u,
    Oxblood = 1u,
    Sea = 2u,
    Butter = 3u,
    Sage = 4u,
    Ivory = 5u,
    Ink = 6u,
    Custom = 7u,
    Count = 8u,
};

enum class AlltagConstruction : uint8_t
{
    Riveted = 0u,
    Welded = 1u,
};

enum class AlltagLod : uint8_t
{
    Near = 0u,
    Mid = 1u,
    Far = 2u,
};

enum class AlltagAttachmentMode : uint8_t
{
    Ground = 0u,
    Hung = 1u,
    Leaning = 2u,
    Mounted = 3u,
    Resting = 4u,
    Manual = 5u,
};

enum class AlltagMaterialSlot : uint8_t
{
    Wood = 0u,
    Zinc = 1u,
    Steel = 2u,
    Enamel = 3u,
    Paint = 4u,
    Rubber = 5u,
    Cloth = 6u,
    Lacquer = 7u,
    Brass = 8u,
    Clay = 9u,
    Earth = 10u,
    Glass = 11u,
    Window = 12u,
    Water = 13u,
    Paper = 14u,
    Glow = 15u,
    Iron = 16u,
    Timber = 17u,
    Endgrain = 18u,
    Hay = 19u,
    Count = 20u,
};

enum class AlltagPlacementGroup : uint8_t
{
    Auto = 0u,
    Yard = 1u,
    Market = 2u,
    Stop = 3u,
};

struct AlltagVec2
{
    float x = 0.0f;
    float z = 0.0f;
};

struct AlltagRigidFrame
{
    Mathematics::Vector3 X{1.0f, 0.0f, 0.0f};
    Mathematics::Vector3 Y{0.0f, 1.0f, 0.0f};
    Mathematics::Vector3 Z{0.0f, 0.0f, 1.0f};
    Mathematics::Vector3 Origin{0.0f, 0.0f, 0.0f};

    static AlltagRigidFrame Identity() noexcept { return AlltagRigidFrame{}; }
};

struct AlltagCatalogEntry
{
    const char* Kind = "";
    AlltagFamily Family = AlltagFamily::Garden;
    const char* Collection = "";
    std::array<float, 3> Size{0.5f, 0.5f, 0.5f};

    const char* Control0 = "";
    const char* Control1 = "";
    const char* Control2 = "";
    float DefaultControl0 = 0.0f;
    float DefaultControl1 = 0.0f;
    float DefaultControl2 = 0.0f;

    float Capacity = 0.0f;
    float Radius = 0.0f;
    float TopRadius = 0.0f;
    float BaseY = 0.0f;
    float LipY = 0.0f;
    float StackPitch = 0.0f;
    float StackYaw = 0.0f;
    float ShaftRadius = 0.0f;
    float SocketHeight = 0.0f;

    uint32_t PanelCount = 0u;
    bool IsCore = false;
    bool IsTool = false;
    bool HasWater = false;
};

struct AlltagStyle
{
    std::string Region = "Southern Wine Route";
    int32_t Year = 1981;
    AlltagFinish Finish = AlltagFinish::Pine;
    AlltagConstruction Construction = AlltagConstruction::Riveted;
    float Wear = 0.35f;
    bool Repaired = false;
    std::array<float, 3> CustomRgb{0.255f, 0.408f, 0.353f};
};

struct AlltagPlan
{
    uint32_t Revision = 1u;
    uint16_t KindIndex = 0u;
    std::string Kind;
    AlltagFamily Family = AlltagFamily::Garden;
    std::string Id;
    uint32_t Seed = 1981u;
    Mathematics::Vector3 Size{0.5f, 0.5f, 0.5f};
    AlltagStyle Style{};
    AlltagAttachmentMode Attachment = AlltagAttachmentMode::Ground;
    std::string FixtureId;

    // Articulation values mapped to entry.Control0/1/2 (plus local gravity Up).
    float Control0 = 0.0f;
    float Control1 = 0.0f;
    float Control2 = 0.0f;
    Mathematics::Vector3 Up{0.0f, 1.0f, 0.0f};
};

struct AlltagRigEntry
{
    std::string Name;
    AlltagRigidFrame Frame;
};

struct AlltagAnchor
{
    std::string Id;
    std::string Role;
    std::string Rig = "fixed";
    Mathematics::Vector3 Position{0.0f, 0.0f, 0.0f};
    Mathematics::Vector3 Direction{0.0f, 0.0f, 1.0f};
    Mathematics::Vector3 Up{0.0f, 1.0f, 0.0f};
};

struct AlltagContact
{
    std::string Id;
    std::string Role = "ground";
    std::string Rig = "fixed";
    Mathematics::Vector3 Position{0.0f, 0.0f, 0.0f};
    Mathematics::Vector3 Direction{0.0f, 0.0f, 1.0f};
    Mathematics::Vector3 Up{0.0f, 1.0f, 0.0f};
    float Radius = 0.018f;
    bool Active = true;
};

struct AlltagBox
{
    std::string Id;
    std::string Rig = "fixed";
    Mathematics::Vector3 Position{0.0f, 0.0f, 0.0f};
    Mathematics::Vector3 Direction{0.0f, 0.0f, 1.0f};
    Mathematics::Vector3 Up{0.0f, 1.0f, 0.0f};
    Mathematics::Vector3 Size{0.1f, 0.1f, 0.1f};
};

struct AlltagSurface
{
    std::string Id;
    std::string Rig = "fixed";
    Mathematics::Vector3 Position{0.0f, 0.0f, 0.0f};
    Mathematics::Vector3 Direction{0.0f, 0.0f, 1.0f};
    Mathematics::Vector3 Up{0.0f, 1.0f, 0.0f};
    float Width = 0.1f;
    float Depth = 0.1f;
};

struct AlltagWaterPlane
{
    bool Valid = false;
    Mathematics::Vector3 Up{0.0f, 1.0f, 0.0f};
    float Radius = 0.0f;
    float Taper = 0.0f;
    float BaseY = 0.0f;
    float Level = 0.0f;
    float Liters = 0.0f;
    float Overflow = 0.0f;
    float OutletHead = 0.0f;
};

struct AlltagCargoLevel
{
    float Liters = 0.0f;
    float Depth = 0.0f;
    float Heap = 0.0f;
};

struct AlltagObjectPose
{
    std::vector<AlltagRigEntry> Rigs;
    std::vector<AlltagAnchor> Anchors;
    std::vector<AlltagContact> Contacts;
    std::vector<AlltagSurface> Surfaces;
    std::vector<AlltagBox> Collision;
    std::vector<AlltagBox> Spaces;

    AlltagWaterPlane Water{};
    AlltagCargoLevel Cargo{};
    float WheelAngle = 0.0f;
    float FoldAngle = 0.0f;
    float NeedleAngle = 0.0f;
    float StrokeAngle = 0.0f;
    float InsertPullDistance = 0.0f;
    float TurnRadius = 0.0f;
    bool HasTurnRadius = false;

    const AlltagRigidFrame* FindRig(const std::string& name) const noexcept;
    const AlltagAnchor* FindAnchor(const std::string& id) const noexcept;
    const AlltagContact* FindContact(const std::string& id) const noexcept;
};

struct AlltagFinishPreset
{
    const char* Name = "";
    float R = 0.5f;
    float G = 0.5f;
    float B = 0.5f;
};

inline constexpr std::array<AlltagFinishPreset, 7> kAlltagFinishPresets = {{
    {"Pine",    0.255f, 0.408f, 0.353f}, // 0x41685a
    {"Oxblood", 0.596f, 0.275f, 0.204f}, // 0x984634
    {"Sea",     0.224f, 0.455f, 0.471f}, // 0x397478
    {"Butter",  0.820f, 0.608f, 0.220f}, // 0xd19b38
    {"Sage",    0.463f, 0.537f, 0.459f}, // 0x768975
    {"Ivory",   0.929f, 0.886f, 0.761f}, // 0xede2c2
    {"Ink",     0.153f, 0.231f, 0.251f}, // 0x273b40
}};

inline const char* FamilyName(AlltagFamily family) noexcept
{
    switch (family)
    {
    case AlltagFamily::Garden: return "Garden";
    case AlltagFamily::Market: return "Market";
    case AlltagFamily::Street: return "Street";
    default: return "Garden";
    }
}

inline const char* FinishName(AlltagFinish finish) noexcept
{
    const auto idx = static_cast<std::size_t>(finish);
    if (idx < kAlltagFinishPresets.size())
        return kAlltagFinishPresets[idx].Name;
    return "Custom";
}

inline const char* LodName(AlltagLod lod) noexcept
{
    switch (lod)
    {
    case AlltagLod::Near: return "Near";
    case AlltagLod::Mid:  return "Mid";
    case AlltagLod::Far:  return "Far";
    default: return "Near";
    }
}

inline const char* ConstructionName(AlltagConstruction construction) noexcept
{
    return construction == AlltagConstruction::Welded ? "Welded" : "Riveted";
}

} // namespace GameEngine::AlltagJs
