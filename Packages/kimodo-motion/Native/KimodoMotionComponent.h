#pragma once

#include "KimodoSkeletonMap.h"
#include "Types/StringUtils.h"
#include "Types/Types.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string_view>
#include <type_traits>

namespace GameEngine::KimodoMotion
{

/// Curated training dataset selection matching upstream Kimodo model choices.
enum class KimodoDataset : uint8
{
    BonesSeed = 0,
    UnitreeG1 = 1,
};

/// Skeleton layout profile exposed in the Model Selection UI.
enum class KimodoSkeletonProfile : uint8
{
    Soma77 = 0,
    Soma30Core = 1,
    G1_34 = 2,
};

/// Motion generation backend selection.
enum class KimodoModelVersion : uint8
{
    LocalKinematicV1 = 0,
    RemotePyTorchServer = 1,
};

/// Coordinate frame used when authoring or snapping constraints.
enum class KimodoGizmoSpace : uint8
{
    World = 0,
    Local = 1,
};

/// Constraint kinds supported by the multi-constraint runtime store per entity.
enum class KimodoConstraintKind : uint8
{
    RootWaypoint2D = 0,
    DensePath2D = 1,
    EndEffector = 2,
    FullBodyKeyframe = 3,
};

/// End-effector bone slots supported by EndEffector constraints.
enum class KimodoEffectorSlot : uint8
{
    RightHand = 0,
    LeftHand = 1,
    RightFoot = 2,
    LeftFoot = 3,
};

/// Export format selection for Save / Load Motion.
enum class KimodoMotionExportFormat : uint8
{
    Bvh = 0,
    Json = 1,
};

/// Fixed per-entity capacity for trivially copyable ECS constraint storage.
inline constexpr uint32 kMaxKimodoConstraints = 16u;

/// One trivially copyable constraint record stored directly in Components::KimodoMotion
/// so runtime, editor UI, undo/redo snapshots, scene serialization, and Scene View gizmos
/// share a single authoritative source of truth across module boundaries.
struct KimodoStoredConstraint
{
    KimodoConstraintKind Kind = KimodoConstraintKind::RootWaypoint2D;
    KimodoEffectorSlot Effector = KimodoEffectorSlot::RightHand;
    uint8 HasHeading = 0u;
    uint8 PosePreset = 0u; // Maps to KimodoMotionIntent for FullBodyKeyframe synthesis.
    float TimeSeconds = 0.0f;
    float PosX = 0.0f;
    float PosY = 0.0f;
    float PosZ = 0.0f;
    float HeadingDeg = 0.0f;
    float Weight = 1.0f;
};

static_assert(std::is_trivially_copyable_v<KimodoStoredConstraint>,
              "KimodoStoredConstraint must be trivially copyable for ECS");
static_assert(std::is_standard_layout_v<KimodoStoredConstraint>,
              "KimodoStoredConstraint must be standard layout for ECS");

} // namespace GameEngine::KimodoMotion

namespace GameEngine::Components
{

/// Trivially copyable ECS component driving two-stage kinematic motion synthesis
/// onto SkeletonStore runtimes and optional articulated child bone transforms.
struct KimodoMotion
{
    // Core & playback controls
    bool Enabled = true;
    bool Playing = true;
    bool Looping = true;
    bool ApplyRootMotion = false;
    bool DriveChildTransforms = true;

    // Model Selection
    ::GameEngine::KimodoMotion::KimodoDataset Dataset =
        ::GameEngine::KimodoMotion::KimodoDataset::BonesSeed;
    ::GameEngine::KimodoMotion::KimodoSkeletonKind SkeletonKind =
        ::GameEngine::KimodoMotion::KimodoSkeletonKind::Soma;
    bool Core30Only = true;
    ::GameEngine::KimodoMotion::KimodoModelVersion ModelVersion =
        ::GameEngine::KimodoMotion::KimodoModelVersion::LocalKinematicV1;
    uint8 ActiveExampleIndex = 0u;

    // Generation & Post Processing flags
    bool UseCfg = true;
    bool UseSomaLayerSkin = false;
    bool FootLockEnabled = true;
    bool RealRobotRotations = false;

    // Constraints & Display flags
    bool UseHandConstraint = false;
    ::GameEngine::KimodoMotion::KimodoGizmoSpace GizmoSpace =
        ::GameEngine::KimodoMotion::KimodoGizmoSpace::Local;
    bool DensePath = false;
    bool ShowOnlyCurrentConstraint = false;
    bool ShowSkeleton = true;
    bool ShowFootContacts = true;
    bool ShowSkinnedMesh = true;
    bool StandardTPoseBvh = false;
    ::GameEngine::KimodoMotion::KimodoMotionExportFormat ExportFormat =
        ::GameEngine::KimodoMotion::KimodoMotionExportFormat::Bvh;
    uint8 PadHeader = 0u;

    // Timing & locomotion parameters
    float PlaybackTime = 0.0f;
    float PlaybackSpeed = 1.0f;
    float DurationSeconds = 4.0f;
    float TargetSpeedMps = 1.35f;
    float ModelFps = 30.0f;

    // Model Parameters (seed, multi-sample, diffusion, CFG, transition)
    uint32 Seed = 42u;
    uint32 NumSamples = 1u;
    uint32 ActiveSampleIndex = 0u;
    uint32 DiffusionSteps = 50u;
    float CfgTextWeight = 2.0f;
    float CfgConstraintWeight = 2.0f;
    uint32 NumTransitionFrames = 5u;

    // Post Processing scalars
    float RootMargin = 0.04f;
    float SkinnedMeshOpacity = 1.0f;

    // Quick root endpoint & right-hand target parameters
    float WaypointEndX = 0.0f;
    float WaypointEndZ = 2.4f;
    float HandTargetX = 0.35f;
    float HandTargetY = 1.28f;
    float HandTargetZ = 0.42f;

    // Draft constraint fields edited in the Constraints section before Add / Update
    ::GameEngine::KimodoMotion::KimodoStoredConstraint DraftConstraint{
        ::GameEngine::KimodoMotion::KimodoConstraintKind::RootWaypoint2D,
        ::GameEngine::KimodoMotion::KimodoEffectorSlot::RightHand,
        1u,
        1u,
        2.0f,
        0.0f,
        1.28f,
        1.5f,
        0.0f,
        1.0f,
    };

    // Multi-constraint store per entity
    uint32 ConstraintCount = 0u;
    uint32 ActiveConstraintIndex = 0u;
    ::GameEngine::KimodoMotion::KimodoStoredConstraint
        Constraints[::GameEngine::KimodoMotion::kMaxKimodoConstraints]{};

    uint32 DirtyRevision = 1u;

    char Prompt[128] = "walk forward smoothly";
    char EndpointUrl[128] = "";
    char MotionIoName[64] = "kimodo_motion";
    char ConstraintsIoName[64] = "kimodo_constraints";

    // Runtime-updated readouts (not serialized to scenes).
    float ActiveRootX = 0.0f;
    float ActiveRootY = 0.0f;
    float ActiveRootZ = 0.0f;
    float ActiveHeadingDeg = 0.0f;
    uint32 ActiveFrameIndex = 0u;
    uint32 TotalFrameCount = 0u;
    uint8 ActiveIntent = 1u;
    uint8 LeftFootLocked = 0u;
    uint8 RightFootLocked = 0u;
    uint8 UsedRemoteInference = 0u;

    [[nodiscard]] std::string_view GetPromptView() const { return FixedStringView(Prompt); }
    [[nodiscard]] std::string_view GetEndpointView() const { return FixedStringView(EndpointUrl); }
    [[nodiscard]] std::string_view GetMotionIoNameView() const { return FixedStringView(MotionIoName); }
    [[nodiscard]] std::string_view GetConstraintsIoNameView() const { return FixedStringView(ConstraintsIoName); }

    void SetPrompt(std::string_view text)
    {
        CopyToFixedString(Prompt, text);
        ++DirtyRevision;
    }

    void SetEndpoint(std::string_view text)
    {
        CopyToFixedString(EndpointUrl, text);
        ++DirtyRevision;
    }

    void SetMotionIoName(std::string_view text)
    {
        CopyToFixedString(MotionIoName, text);
    }

    void SetConstraintsIoName(std::string_view text)
    {
        CopyToFixedString(ConstraintsIoName, text);
    }

    [[nodiscard]] ::GameEngine::KimodoMotion::KimodoSkeletonProfile GetSkeletonProfile() const
    {
        if (SkeletonKind == ::GameEngine::KimodoMotion::KimodoSkeletonKind::G1)
            return ::GameEngine::KimodoMotion::KimodoSkeletonProfile::G1_34;
        return Core30Only
            ? ::GameEngine::KimodoMotion::KimodoSkeletonProfile::Soma30Core
            : ::GameEngine::KimodoMotion::KimodoSkeletonProfile::Soma77;
    }

    void SetSkeletonProfile(::GameEngine::KimodoMotion::KimodoSkeletonProfile profile)
    {
        switch (profile)
        {
        case ::GameEngine::KimodoMotion::KimodoSkeletonProfile::Soma77:
            SkeletonKind = ::GameEngine::KimodoMotion::KimodoSkeletonKind::Soma;
            Core30Only = false;
            Dataset = ::GameEngine::KimodoMotion::KimodoDataset::BonesSeed;
            break;
        case ::GameEngine::KimodoMotion::KimodoSkeletonProfile::Soma30Core:
            SkeletonKind = ::GameEngine::KimodoMotion::KimodoSkeletonKind::Soma;
            Core30Only = true;
            Dataset = ::GameEngine::KimodoMotion::KimodoDataset::BonesSeed;
            break;
        case ::GameEngine::KimodoMotion::KimodoSkeletonProfile::G1_34:
            SkeletonKind = ::GameEngine::KimodoMotion::KimodoSkeletonKind::G1;
            Core30Only = true;
            Dataset = ::GameEngine::KimodoMotion::KimodoDataset::UnitreeG1;
            break;
        }
        ++DirtyRevision;
    }

    uint32 UpsertConstraint(const ::GameEngine::KimodoMotion::KimodoStoredConstraint& item)
    {
        const uint32 count = std::min(ConstraintCount, ::GameEngine::KimodoMotion::kMaxKimodoConstraints);
        for (uint32 i = 0u; i < count; ++i)
        {
            const auto& existing = Constraints[i];
            const bool sameKind = existing.Kind == item.Kind;
            const bool sameEffector =
                (item.Kind != ::GameEngine::KimodoMotion::KimodoConstraintKind::EndEffector) ||
                (existing.Effector == item.Effector);
            if (sameKind && sameEffector && std::fabs(existing.TimeSeconds - item.TimeSeconds) <= 0.04f)
            {
                Constraints[i] = item;
                ActiveConstraintIndex = i;
                ++DirtyRevision;
                return i;
            }
        }

        if (count < ::GameEngine::KimodoMotion::kMaxKimodoConstraints)
        {
            Constraints[count] = item;
            ConstraintCount = count + 1u;
            ActiveConstraintIndex = count;
            ++DirtyRevision;
            return count;
        }

        const uint32 replaceIdx = std::min(ActiveConstraintIndex, ::GameEngine::KimodoMotion::kMaxKimodoConstraints - 1u);
        Constraints[replaceIdx] = item;
        ActiveConstraintIndex = replaceIdx;
        ++DirtyRevision;
        return replaceIdx;
    }

    bool RemoveConstraintAt(uint32 index)
    {
        const uint32 count = std::min(ConstraintCount, ::GameEngine::KimodoMotion::kMaxKimodoConstraints);
        if (index >= count)
            return false;
        for (uint32 i = index; i + 1u < count; ++i)
            Constraints[i] = Constraints[i + 1u];
        Constraints[count - 1u] = ::GameEngine::KimodoMotion::KimodoStoredConstraint{};
        ConstraintCount = count - 1u;
        if (ConstraintCount == 0u)
            ActiveConstraintIndex = 0u;
        else if (ActiveConstraintIndex >= ConstraintCount)
            ActiveConstraintIndex = ConstraintCount - 1u;
        ++DirtyRevision;
        return true;
    }

    void ClearAllConstraints()
    {
        ConstraintCount = 0u;
        ActiveConstraintIndex = 0u;
        UseHandConstraint = false;
        DensePath = false;
        for (uint32 i = 0u; i < ::GameEngine::KimodoMotion::kMaxKimodoConstraints; ++i)
            Constraints[i] = ::GameEngine::KimodoMotion::KimodoStoredConstraint{};
        ++DirtyRevision;
    }

    [[nodiscard]] int32 FindConstraintNearTime(float timeSeconds, float toleranceSeconds = 0.20f) const
    {
        const uint32 count = std::min(ConstraintCount, ::GameEngine::KimodoMotion::kMaxKimodoConstraints);
        int32 bestIdx = -1;
        float bestDist = toleranceSeconds;
        for (uint32 i = 0u; i < count; ++i)
        {
            const float dist = std::fabs(Constraints[i].TimeSeconds - timeSeconds);
            if (dist <= bestDist)
            {
                bestDist = dist;
                bestIdx = static_cast<int32>(i);
            }
        }
        return bestIdx;
    }
};

static_assert(std::is_trivially_copyable_v<KimodoMotion>,
              "KimodoMotion must be trivially copyable for ECS");
static_assert(std::is_standard_layout_v<KimodoMotion>,
              "KimodoMotion must be standard layout for ECS");

} // namespace GameEngine::Components
