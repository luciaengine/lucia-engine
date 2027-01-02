#pragma once

#include "Mathematics/Vector3.h"
#include "Types/StringUtils.h"

#include <cstdint>
#include <string_view>
#include <type_traits>

namespace GameEngine::Components
{

enum class AjianGaitModeId : std::uint8_t
{
    Idle = 0,
    Walk = 1,
    Run = 2,
    Sprint = 3,
    Wave = 4,
    Reach = 5,
    Turn = 6,
};

enum class AjianTravelDirection : std::uint8_t
{
    Straight = 0,
    TurnLeft = 1,
    TurnRight = 2,
};

enum class AjianGesturePreset : std::uint8_t
{
    None = 0,
    Wave = 1,
    Point = 2,
    Beckon = 3,
    Salute = 4,
    ChopCut = 5,
    Cheer = 6,
    Think = 7,
};

enum class AjianSparseInputDensity : std::uint8_t
{
    Poses7 = 7,
    Poses13 = 13,
    Poses21 = 21,
};

enum class AjianCameraPreset : std::uint8_t
{
    Front0 = 0,
    Angle42 = 1,
    Side90 = 2,
    Back180 = 3,
};

struct AjianMotion
{
    // Flags and compact selectors (16 bytes).
    bool Enabled = true;
    bool Playing = true;
    bool Looping = true;
    bool UseClipPlayback = false;
    bool UseSkillPreset = false;
    bool SparseReconstructionMode = false;
    bool ShowSkeleton = true;
    bool ShowActor = true;
    bool ShowSceneryPath = true;
    bool ShowPropTrail = false;
    bool FocusMode = false;
    AjianGaitModeId Mode = AjianGaitModeId::Walk;
    AjianTravelDirection TravelDirection = AjianTravelDirection::Straight;
    AjianGesturePreset GesturePreset = AjianGesturePreset::None;
    AjianSparseInputDensity SparsePoseCount = AjianSparseInputDensity::Poses21;
    AjianCameraPreset CameraPreset = AjianCameraPreset::Angle42;

    // Indices, cross-module sync nonces, and runtime bone count (16 bytes).
    std::int32_t SkillPresetIndex = -1;
    std::uint32_t SeekRequestNonce = 0u;
    std::uint32_t ClipPathRevision = 0u;
    std::uint32_t MappedBoneCount = 0u;

    // Locomotion, gesture, timeline, and export parameters (64 bytes).
    float StrideLength = 0.72f;
    float CadenceHz = 1.65f;
    float StepHeight = 0.14f;
    float ArmSwing = 0.65f;
    float HipBounce = 0.04f;
    float HipSway = 0.03f;
    float TorsoLeanDegrees = 6.0f;
    float GestureWeight = 0.0f;
    float GestureSpeed = 1.25f;
    float TurnRateDegreesPerSec = 45.0f;
    float PlaybackSpeed = 1.0f;
    float ExportFps = 30.0f;
    float RequestedSeekSeconds = 0.0f;
    float ElapsedSeconds = 0.0f;
    float DurationSeconds = 4.0f;
    float ActivePhaseRadians = 0.0f;

    // Sparse pose reconstruction 3D targets in character space (60 bytes).
    Mathematics::Vector3 SparseHeadTarget{0.0f, 1.62f, 0.0f};
    Mathematics::Vector3 SparseLeftHandTarget{-0.35f, 1.12f, 0.25f};
    Mathematics::Vector3 SparseRightHandTarget{0.35f, 1.12f, 0.25f};
    Mathematics::Vector3 SparseLeftFootTarget{-0.10f, 0.06f, 0.0f};
    Mathematics::Vector3 SparseRightFootTarget{0.10f, 0.06f, 0.0f};

    // Optional imported 51-joint JSON or BVH file path (96 bytes).
    char ClipAssetPath[96] = "";

    [[nodiscard]] std::string_view GetClipPathView() const { return FixedStringView(ClipAssetPath); }

    void SetClipPath(std::string_view path)
    {
        CopyToFixedString(ClipAssetPath, path);
        ++ClipPathRevision;
    }

    void RequestSeek(float seconds)
    {
        RequestedSeekSeconds = seconds;
        ++SeekRequestNonce;
    }
};

static_assert(std::is_trivially_copyable_v<AjianMotion>,
              "AjianMotion must remain trivially copyable for ECS");
static_assert(std::is_standard_layout_v<AjianMotion>,
              "AjianMotion must remain standard layout for ECS");
static_assert(sizeof(AjianMotion) <= 256,
              "AjianMotion must stay compact (<= 256 bytes) for ECS chunks");

} // namespace GameEngine::Components
