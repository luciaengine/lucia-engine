#pragma once

#include "Mathematics/Vector3.h"

#include <cstdint>
#include <type_traits>

namespace GameEngine::Components
{

enum class NekoAnimatorStatePreset : std::uint8_t
{
    Idle = 0,
    Alert = 1,
    Wave = 2,
    Crouch = 3,
};

enum class NekoCharacterPreset : std::uint8_t
{
    Mannequin = 0,
    Ninja = 1,
    Pumpkin = 2,
};

enum class NekoPropPreset : std::uint8_t
{
    None = 0,
    Sword = 1,
};

enum class NekoHandShapePreset : std::uint8_t
{
    Relaxed = 0,
    Fist = 1,
    Open = 2,
    Point = 3,
    Grip = 4,
    Peace = 5,
    Pinch = 6,
};

enum class NekoEasingMode : std::uint8_t
{
    Linear = 0,
    EaseIn = 1,
    EaseOut = 2,
    EaseInOut = 3,
    Step = 4,
};

enum class NekoActionTool : std::uint8_t
{
    SpinOrFlip = 0,
    Speed = 1,
    PauseOnHit = 2,
    CutOut = 3,
    Travel = 4,
    FaceAnotherWay = 5,
    BorrowFromAnother = 6,
    JoinAnother = 7,
    HoldStill = 8,
    FindFastestMoment = 9,
};

enum class NekoBodyPart : std::uint8_t
{
    WholeBody = 0,
    Upper = 1,
    Lower = 2,
    LeftArm = 3,
    RightArm = 4,
    Head = 5,
    Legs = 6,
};

/// Display bitflags for Neko Animator Scene View overlays and viewport toggles.
inline constexpr std::uint8_t kNekoDisplayBones    = 1u << 0;
inline constexpr std::uint8_t kNekoDisplayBody     = 1u << 1;
inline constexpr std::uint8_t kNekoDisplayGhosts   = 1u << 2;
inline constexpr std::uint8_t kNekoDisplayTrail    = 1u << 3;
inline constexpr std::uint8_t kNekoDisplaySkeleton = 1u << 4;
inline constexpr std::uint8_t kNekoDisplayDefault  =
    kNekoDisplayBones | kNekoDisplayBody | kNekoDisplaySkeleton;

struct NekoAnimator
{
    // 1-byte flags and enums (32 bytes contiguous for compact ECS chunks).
    bool Enabled = true;
    bool Playing = true;
    bool Looping = true;
    bool AutoKey = true;

    NekoAnimatorStatePreset StatePreset = NekoAnimatorStatePreset::Idle;
    NekoCharacterPreset CharacterPreset = NekoCharacterPreset::Mannequin;
    NekoPropPreset PropPreset = NekoPropPreset::None;
    NekoEasingMode EasingMode = NekoEasingMode::EaseInOut;

    NekoHandShapePreset LeftHandShape = NekoHandShapePreset::Relaxed;
    NekoHandShapePreset RightHandShape = NekoHandShapePreset::Relaxed;
    std::uint8_t SelectedBoneIndex = 0u;
    bool JointLimitsEnabled = true;

    bool KeepAngleWhileDragging = true;
    bool IkLeftHand = true;
    bool IkRightHand = true;
    bool IkLeftFoot = true;

    bool IkRightFoot = true;
    bool PinLeftFoot = true;
    bool PinRightFoot = true;
    bool PinLeftHand = false;

    bool PinRightHand = false;
    bool PinLockRotLeftHand = false;
    bool PinLockRotRightHand = false;
    bool PinLockRotLeftFoot = true;

    bool PinLockRotRightFoot = true;
    std::uint8_t PinEaseFramesLeftHand = 6u;
    std::uint8_t PinEaseFramesRightHand = 6u;
    std::uint8_t PinEaseFramesLeftFoot = 6u;

    std::uint8_t PinEaseFramesRightFoot = 6u;
    bool KeepHardPartsRigid = true;
    std::uint8_t DisplayFlags = kNekoDisplayDefault;
    NekoBodyPart ActionBodyPart = NekoBodyPart::WholeBody;
    NekoActionTool ActiveActionTool = NekoActionTool::SpinOrFlip;

    // 4-byte scalar parameters.
    float TimelineSpeed = 1.0f;
    float FrameRate = 30.0f;
    std::int32_t ClipLengthFrames = 72;
    float CrossFadeDuration = 0.25f;

    float BreathingAmplitudeDegrees = 2.4f;
    float BreathingFrequencyHz = 0.30f;
    float HeadYawDegrees = 0.0f;
    float HeadPitchDegrees = 0.0f;
    float SpineLeanDegrees = 0.0f;
    float PinBlendRate = 12.0f;

    float LeftHandCurl = 0.25f;
    float LeftHandSpread = 0.0f;
    float RightHandCurl = 0.25f;
    float RightHandSpread = 0.0f;

    float SkinWeightSmoothRadiusCm = 1.5f;
    float ReferencePictureOpacity = 0.5f;

    std::int32_t RangeStartFrame = 0;
    std::int32_t RangeEndFrame = 72;
    float ActionAmount = 1.0f;

    Mathematics::Vector3 LeftHandOffset{0.0f, 0.0f, 0.0f};
    Mathematics::Vector3 RightHandOffset{0.0f, 0.0f, 0.0f};
    Mathematics::Vector3 LeftFootOffset{0.0f, 0.0f, 0.0f};
    Mathematics::Vector3 RightFootOffset{0.0f, 0.0f, 0.0f};

    float ScrubTimeSeconds = 0.0f;
    std::uint32_t ScrubSerial = 0u;
    std::int32_t StepFramesDelta = 0;
    std::uint32_t StepSerial = 0u;
    std::uint32_t AddKeyframeSerial = 0u;
    std::uint32_t DeleteKeyframeSerial = 0u;
};

static_assert(std::is_trivially_copyable_v<NekoAnimator>,
              "NekoAnimator must remain trivially copyable for ECS");
static_assert(sizeof(NekoAnimator) <= 256,
              "NekoAnimator must stay compact (<= 256 bytes) for ECS chunks");

/// Hidden runtime telemetry and cross-module API bridge stamped by NekoAnimatorSystem.
struct NekoAnimatorRuntimeBridge
{
    static constexpr std::uint64_t kMagic = 0x4E454B4F42524944ull;

    std::uint64_t Magic = 0u;
    const void* ApiVTable = nullptr;

    float CurrentTime = 0.0f;
    float Duration = 0.0f;
    std::int32_t CurrentFrame = 0;
    std::int32_t TotalFrames = 72;
    std::uint32_t KeyframeCount = 0u;
    std::uint32_t MappedBones = 0u;
    float MaxPinErrorMeters = 0.0f;

    std::uint8_t LimbMissedMask = 0u;
    std::uint8_t LimbPinnedMask = 0u;
    std::uint8_t LimbIkMask = 0u;
    std::uint8_t ActiveSpringCount = 0u;
    std::uint8_t ActiveHelperCount = 0u;
    std::uint8_t ActiveStatePreset = 0u;
    std::uint8_t HasCopiedPose = 0u;
    std::uint8_t CustomIkBoneIndex = 0xFFu;
};

static_assert(std::is_trivially_copyable_v<NekoAnimatorRuntimeBridge>,
              "NekoAnimatorRuntimeBridge must remain trivially copyable for ECS");

} // namespace GameEngine::Components
