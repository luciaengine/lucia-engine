#pragma once

#include "AssetCore/AssetTypes.h"
#include "AssetCore/GUID.h"
#include "Mathematics/Easing.h"
#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector2.h"
#include "Mathematics/Vector3.h"
#include "Mathematics/Vector4.h"
#include "Types/Types.h"

#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace GameEngine
{
namespace Animation
{

class TimelineAsset;

inline constexpr const char* kTransformRotationPropertyPath = "Transform.rotation";
inline constexpr uint32 kDefaultMaxTimelineNestingDepth = 16;

enum class TimelineTrackType : uint8
{
    Animation,
    Audio,
    Property,
    Position3D,
    Rotation3D,
    Scale3D,
    BlendShape,
    Method,
    Event,
    Bezier,
    SpriteFrames,
    CameraCut,
    SubSequence
};

enum class TimelineTrackUpdateMode : uint8
{
    Continuous,
    Discrete,
    Capture
};

enum class TimelineTrackInterpolation : uint8
{
    Nearest,
    Linear,
    Cubic
};

enum class TimelineBezierHandleMode : uint8
{
    Free,
    Linear,
    Balanced,
    Mirrored
};

struct TimelineMarker
{
    float32 Time = 0.0f;
    std::string Name;
};

struct TimelineValueKey
{
    float32 Time = 0.0f;
    // Position3D/Scale3D: x,y,z.
    // Rotation (Rotation3D, or Property/Bezier Transform.rotation):
    //   ComponentCount 4 — quaternion x,y,z,w, slerped on sample.
    //   ComponentCount 3 — Euler XYZ in degrees, lerped per-component.
    // Timeline playback consumes both layouts.
    Mathematics::Vector4 Value;
    uint8 ComponentCount = 1;
    std::string Label;
    // Bezier handles, as offsets from the key: x in seconds, y in the unit of the value.
    Mathematics::Vector2 InHandle{-0.1f, 0.0f};
    Mathematics::Vector2 OutHandle{0.1f, 0.0f};
    TimelineBezierHandleMode HandleMode = TimelineBezierHandleMode::Balanced;
};

struct TimelineMethodArgument
{
    std::string Type = "string";
    std::string Value;
};

struct TimelineMethodKey
{
    float32 Time = 0.0f;
    std::string MethodName;
    std::string Arguments;
    std::vector<TimelineMethodArgument> TypedArguments;
};

struct TimelineAudioKey
{
    float32 Time = 0.0f;
    GUID AudioGuid;
    std::filesystem::path SourcePath;
    std::string Name;
    float32 StartOffset = 0.0f;
    float32 EndOffset = 0.0f;
    float32 VolumeDb = 0.0f;
    float32 PitchScale = 1.0f;
};

struct TimelineAnimationKey
{
    float32 Time = 0.0f;
    std::string AnimationName;
    GUID AnimationGuid;
    std::filesystem::path SourcePath;
    float32 SpeedScale = 1.0f;
};

struct TimelineSpriteKey
{
    float32 Time = 0.0f;
    GUID SpriteFramesGuid;
    std::filesystem::path SourcePath;
    std::string AnimationName;
    int32 FrameIndex = -1; // -1 = play animation continuously from key time
    float32 SpeedScale = 1.0f;
    bool FlipX = false;
    bool FlipY = false;
};

struct TimelineClip
{
    GUID ClipGuid;
    AssetType ClipAssetType = AssetType::Animation;
    std::string Name;
    std::filesystem::path SourcePath;
    float32 OffsetOnTimeline = 0.0f;
    float32 InTime = 0.0f;
    float32 OutTime = 0.0f;
    bool Muted = false;
    float32 FadeInDuration = 0.0f;
    float32 FadeOutDuration = 0.0f;
    std::vector<TimelineMarker> Markers;
};

struct CameraCutClip
{
    std::string Name;
    std::string CameraBindingId;   ///< Target path or named binding for the camera entity.
    GUID CameraEntityGuid;         ///< Optional stable camera entity or asset GUID.
    float32 StartTime = 0.0f;      ///< Start time on the timeline, in seconds (>= 0).
    float32 EndTime = 0.0f;        ///< End time on the timeline, in seconds (>= StartTime).
    float32 BlendInDuration = 0.0f;  ///< Optional cross-fade in duration (seconds, >= 0).
    float32 BlendOutDuration = 0.0f; ///< Optional cross-fade out duration (seconds, >= 0).
    Math::TweenEasing BlendInEasing = Math::TweenEasing::Smooth;
    Math::TweenEasing BlendOutEasing = Math::TweenEasing::Smooth;
    int32 Priority = 0;            ///< Higher priority wins when cuts overlap.
    bool LockToCut = true;         ///< When true, locks camera control to this cut while active.
    bool Muted = false;
};

struct SubSequenceClip
{
    std::string Name;
    GUID SequenceGuid;             ///< Child TimelineAsset GUID resolved via SubSequenceResolver.
    std::filesystem::path SourcePath; ///< Optional path hint for resolver lookup and diagnostics.
    std::string TargetPathPrefix;  ///< Optional target path prefix applied to child tracks when flattened.
    float32 StartOffset = 0.0f;    ///< Start time on the parent timeline, in seconds (>= 0).
    float32 TimeScale = 1.0f;      ///< Playback rate multiplier (>= 0).
    float32 TrimStart = 0.0f;      ///< In-point inside child timeline time, in seconds (>= 0).
    float32 TrimEnd = 0.0f;        ///< Out-point inside child timeline time, in seconds (0 = child duration).
    bool Loop = false;             ///< Loop child timeline within [TrimStart, effectiveTrimEnd).
    float32 DurationOverride = 0.0f; ///< Optional explicit clip length on parent timeline (0 = derived from trim/scale).
    bool Muted = false;
    float32 Weight = 1.0f;         ///< Optional blend weight multiplier for nested clip/value samples.
};

struct TimelineTrack
{
    TimelineTrackType Type = TimelineTrackType::Animation;
    std::string Name;
    std::string TargetPath;
    std::string PropertyPath;
    std::vector<TimelineClip> Clips;
    std::vector<TimelineValueKey> ValueKeys;
    std::vector<TimelineMethodKey> MethodKeys;
    std::vector<TimelineAudioKey> AudioKeys;
    std::vector<TimelineAnimationKey> AnimationKeys;
    std::vector<TimelineSpriteKey> SpriteKeys;
    std::vector<CameraCutClip> CameraCuts;
    std::vector<SubSequenceClip> SubSequences;
    std::vector<TimelineMarker> Markers;
    TimelineTrackUpdateMode UpdateMode = TimelineTrackUpdateMode::Continuous;
    TimelineTrackInterpolation Interpolation = TimelineTrackInterpolation::Linear;
    bool LoopWrap = true;
    bool Enabled = true;
    bool Imported = false;
    bool UseBlend = true;
    uint32 Color = 0;
};

inline TimelineTrack MakeCameraCutTrack(std::string name = {})
{
    TimelineTrack track;
    track.Type = TimelineTrackType::CameraCut;
    track.Name = std::move(name);
    return track;
}

inline TimelineTrack MakeShotTrack(std::string name = {})
{
    TimelineTrack track;
    track.Type = TimelineTrackType::SubSequence;
    track.Name = std::move(name);
    return track;
}

using CameraCutTrack = TimelineTrack;
using ShotTrack = TimelineTrack;

struct Timeline
{
    int32 SchemaVersion = 1;
    std::vector<TimelineTrack> Tracks;
};

/// A timeline that a TimelineAsset compiles once from its file. It does not change: a reload of
/// the file makes a new one.
struct CompiledTimeline
{
    Timeline Content;        ///< Checked; keys sorted by time, and keys at one time in file order.
    float32 Duration = 0.0f; ///< GetTimelineDuration(Content), in seconds.
};

/// Optional resolver callback for nested Shot / Sub-Sequence clips, keeping Animation free of AssetManager.
struct SubSequenceResolver
{
    std::function<const Timeline*(const GUID& sequenceGuid, const std::filesystem::path& sourcePath)> Resolve;
    GUID RootSequenceGuid;                ///< Optional GUID of the root timeline for self-cycle detection.
    std::filesystem::path RootSourcePath; ///< Optional path of the root timeline for self-cycle detection.
    uint32 MaxNestingDepth = kDefaultMaxTimelineNestingDepth;
};

enum class TimelineDiagnosticCode : uint8
{
    SubSequenceCycleDetected,
    SubSequenceMaxDepthExceeded,
    SubSequenceUnresolved
};

struct TimelineDiagnostic
{
    TimelineDiagnosticCode Code = TimelineDiagnosticCode::SubSequenceUnresolved;
    GUID SequenceGuid;
    std::filesystem::path SourcePath;
    uint32 Depth = 0;
    std::string Message;
};

struct TimelineEvaluateOptions
{
    bool Loop = false;
    float32 DurationOverride = 0.0f;
    const SubSequenceResolver* SubSequences = nullptr; ///< Optional; must outlive the Evaluate call.
};

/// The value of one value track at the sample time. It names its track by index and holds no copy of the
/// track's strings: read the name and the paths from the timeline that the evaluation read.
struct TimelineValueSample
{
    uint32 TrackIndex = 0; ///< Index in Timeline::Tracks of the evaluated timeline.
    TimelineTrackType TrackType = TimelineTrackType::Property;
    // Same layout as TimelineValueKey::Value.
    Mathematics::Vector4 Value;
    uint8 ComponentCount = 1;
};

struct TimelineMethodEvent
{
    uint32 TrackIndex = 0;
    TimelineTrackType TrackType = TimelineTrackType::Method;
    std::string TrackName;
    float32 Time = 0.0f;
    std::string MethodName;
    std::string Arguments;
    std::vector<TimelineMethodArgument> TypedArguments;
};

struct TimelineAudioEvent
{
    uint32 TrackIndex = 0;
    std::string TrackName;
    float32 Time = 0.0f;
    GUID AudioGuid;
    std::filesystem::path SourcePath;
    std::string Name;
    float32 StartOffset = 0.0f;
    float32 EndOffset = 0.0f;
    float32 VolumeDb = 0.0f;
    float32 PitchScale = 1.0f;
    bool UseBlend = true;
};

/// The list of a track that holds the clip of a TimelineClipSample.
enum class TimelineClipSource : uint8
{
    Clip,        ///< TimelineTrack::Clips
    AnimationKey ///< TimelineTrack::AnimationKeys
};

/// A clip that plays at the sample time. It names its track and its clip or animation key by index and holds
/// no copy of their strings: read the name from the timeline that the evaluation read.
struct TimelineClipSample
{
    uint32 TrackIndex = 0; ///< Index in Timeline::Tracks of the evaluated timeline.
    TimelineTrackType TrackType = TimelineTrackType::Animation;
    TimelineClipSource Source = TimelineClipSource::Clip;
    uint32 SourceIndex = 0; ///< Index in the track's Clips or AnimationKeys, as Source says.
    GUID ClipGuid;
    AssetType ClipAssetType = AssetType::Animation;
    float32 LocalTime = 0.0f;
    float32 Weight = 1.0f;
};

struct TimelineSpriteSample
{
    uint32 TrackIndex = 0;
    uint32 KeyIndex = 0;
    GUID SpriteFramesGuid;
    std::string AnimationName;
    int32 FrameIndex = -1;
    float32 LocalTime = 0.0f;
    float32 SpeedScale = 1.0f;
    bool FlipX = false;
    bool FlipY = false;
};

struct TimelineSubSequenceSample
{
    uint32 TrackIndex = 0;
    uint32 ClipIndex = 0;
    GUID SequenceGuid;
    float32 LocalTime = 0.0f;
    float32 Weight = 1.0f;
};

/// Evaluated active camera cut and optional cross-fade blend state at a timeline instant.
/// Self-contained (carries camera GUID, binding ID, and clip name) so it works identically for
/// direct tracks and nested sub-sequence shots.
struct CameraCutEvaluation
{
    bool HasActiveCut = false;
    bool IsBlending = false;
    bool LockToCut = false;
    uint32 PrimaryTrackIndex = 0;
    uint32 PrimaryClipIndex = 0;
    uint32 PrimaryDepth = 0;
    GUID PrimaryCameraGuid;
    std::string PrimaryBindingId;
    std::string PrimaryClipName;
    float32 PrimaryLocalTime = 0.0f;
    int32 PrimaryPriority = 0;

    bool HasSecondaryCut = false;
    uint32 SecondaryTrackIndex = 0;
    uint32 SecondaryClipIndex = 0;
    uint32 SecondaryDepth = 0;
    GUID SecondaryCameraGuid;
    std::string SecondaryBindingId;
    std::string SecondaryClipName;
    float32 SecondaryLocalTime = 0.0f;
    int32 SecondaryPriority = 0;

    float32 BlendWeight = 0.0f; ///< 1.0 = full primary camera, 0.0 = secondary (or external camera).
};

struct TimelineEvaluationResult
{
    std::vector<TimelineValueSample> ValueSamples;
    std::vector<TimelineMethodEvent> MethodEvents;
    std::vector<TimelineAudioEvent> AudioEvents;
    std::vector<TimelineClipSample> ActiveClips;
    std::vector<TimelineSpriteSample> SpriteSamples;
    std::vector<TimelineSubSequenceSample> ActiveSubSequences;
    CameraCutEvaluation ActiveCameraCut;
    std::vector<TimelineDiagnostic> Diagnostics;
};

struct FlattenedValueSample
{
    std::string TrackName;
    std::string TargetPath;
    std::string PropertyPath;
    TimelineTrackType TrackType = TimelineTrackType::Property;
    Mathematics::Vector4 Value;
    uint8 ComponentCount = 1;
    uint32 Depth = 0;
    float32 ParentTime = 0.0f;
    float32 LocalTime = 0.0f;
    float32 Weight = 1.0f;
};

struct FlattenedClipSample
{
    std::string TrackName;
    std::string TargetPath;
    std::string ClipName;
    TimelineTrackType TrackType = TimelineTrackType::Animation;
    GUID ClipGuid;
    AssetType ClipAssetType = AssetType::Animation;
    uint32 Depth = 0;
    float32 ParentTime = 0.0f;
    float32 LocalTime = 0.0f;
    float32 Weight = 1.0f;
};

struct FlattenedSpriteSample
{
    std::string TrackName;
    std::string TargetPath;
    GUID SpriteFramesGuid;
    std::string AnimationName;
    int32 FrameIndex = -1;
    uint32 Depth = 0;
    float32 ParentTime = 0.0f;
    float32 LocalTime = 0.0f;
    float32 SpeedScale = 1.0f;
    bool FlipX = false;
    bool FlipY = false;
};

struct FlattenedSequenceResult
{
    std::vector<FlattenedValueSample> ValueSamples;
    std::vector<TimelineMethodEvent> MethodEvents;
    std::vector<TimelineAudioEvent> AudioEvents;
    std::vector<FlattenedClipSample> ActiveClips;
    std::vector<FlattenedSpriteSample> SpriteSamples;
    CameraCutEvaluation ActiveCameraCut;
    std::vector<TimelineDiagnostic> Diagnostics;
};

const char* TimelineTrackTypeToString(TimelineTrackType type);
uint8 TimelineTrackTypeComponentCount(TimelineTrackType type);
bool TimelineTrackTypeUsesValueKeys(TimelineTrackType type);
bool TimelineTrackTypeUsesClips(TimelineTrackType type);
bool TimelineTrackTypeUsesAudioKeys(TimelineTrackType type);
bool TimelineTrackTypeUsesAnimationKeys(TimelineTrackType type);
bool TimelineTrackTypeUsesSpriteKeys(TimelineTrackType type);
bool TimelineTrackTypeUsesCameraCuts(TimelineTrackType type);
bool TimelineTrackTypeUsesSubSequences(TimelineTrackType type);

/// The name of the clip or the animation key that `sample` names. `timeline` is the timeline of the
/// EvaluateTimeline call that made `sample`.
const std::string& GetTimelineClipName(const Timeline& timeline, const TimelineClipSample& sample);

float32 GetTimelineDuration(const Timeline& timeline);
float32 GetTimelineDuration(const Timeline& timeline, const SubSequenceResolver* resolver);

/// Checks nested sub-sequence references for cycles and excessive depth without evaluating tracks.
/// Returns true when the hierarchy is valid (zero cycle/depth errors).
bool ValidateTimelineHierarchy(const Timeline& rootTimeline,
                               const SubSequenceResolver& resolver,
                               std::vector<TimelineDiagnostic>& outDiagnostics);

/// Fills `outResult` with the samples at `currentTime` and the events of the keys that the time crosses
/// from `previousTime` to `currentTime`. It clears each list of `outResult` first and keeps its capacity,
/// so a result that a caller keeps from frame to frame asks no new memory for its lists.
/// When `options.SubSequences` is provided, nested camera cuts and events are also evaluated with cycle
/// and max-depth protection (and recorded in `outResult.Diagnostics`).
void EvaluateTimeline(const Timeline& timeline,
                      float32 previousTime,
                      float32 currentTime,
                      TimelineEvaluationResult& outResult,
                      const TimelineEvaluateOptions& options = {});

/// Evaluates `rootTimeline` and recursively flattens nested sub-sequence transforms/values, clips,
/// sprites, camera cuts, and events into parent time space with cycle and max-depth protection.
void EvaluateSequenceFlattened(const Timeline& rootTimeline,
                               float32 previousTime,
                               float32 currentTime,
                               FlattenedSequenceResult& outResult,
                               const TimelineEvaluateOptions& options = {});

enum class TakeRecorderState : uint8
{
    Idle,
    Recording,
    Paused,
    Finalized,
    Canceled
};

enum class TakeRecorderChannelType : uint8
{
    Position3D,
    Rotation3D,    ///< Quaternion (x, y, z, w), ComponentCount = 4.
    Scale3D,
    FloatProperty,
    CameraCut
};

struct TakeRecorderSample
{
    float32 Time = 0.0f;
    Mathematics::Vector4 Value;
    uint8 ComponentCount = 1;
    std::string CameraBindingId;
    GUID CameraEntityGuid;
    std::string ClipName;
    float32 BlendInDuration = 0.0f;
    float32 BlendOutDuration = 0.0f;
    Math::TweenEasing BlendInEasing = Math::TweenEasing::Smooth;
    Math::TweenEasing BlendOutEasing = Math::TweenEasing::Smooth;
    int32 Priority = 0;
    bool LockToCut = true;
};

struct TakeRecorderTrack
{
    std::string Name;
    std::string TargetPath;
    std::string PropertyPath;
    TakeRecorderChannelType Channel = TakeRecorderChannelType::FloatProperty;
    std::vector<TakeRecorderSample> Samples;
};

struct TakeRecorderConfig
{
    /// When > 0, value tracks are resampled onto fixed intervals of this duration (seconds).
    /// When == 0, variable-dt sample timestamps are preserved as recorded.
    float32 FixedSampleInterval = 0.0f;
    /// When true, applies iterative Ramer-Douglas-Peucker linear simplification during Finalize().
    bool EnableKeyReduction = false;
    float32 PositionTolerance = 0.001f;
    float32 RotationTolerance = 0.001f; ///< Geodesic quaternion angle tolerance, in radians.
    float32 ScaleTolerance = 0.001f;
    float32 FloatTolerance = 0.001f;
};

/// Records timestamped transform, float/property, and camera cut samples at fixed or variable dt
/// and bakes them into a deterministic Timeline / TimelineAsset with optional key reduction.
class TakeRecorderSession
{
  public:
    explicit TakeRecorderSession(TakeRecorderConfig config = {});

    void Configure(TakeRecorderConfig config);
    const TakeRecorderConfig& GetConfig() const { return m_Config; }

    TakeRecorderState GetState() const { return m_State; }
    float32 GetElapsedTime() const { return m_ElapsedTime; }
    bool IsRecording() const { return m_State == TakeRecorderState::Recording; }
    bool IsPaused() const { return m_State == TakeRecorderState::Paused; }

    void Start();
    void Pause();
    void Resume();
    void Cancel();
    void Reset();

    /// Advances the session clock by `deltaSeconds` while Recording. Returns the updated elapsed time.
    float32 Advance(float32 deltaSeconds);

    /// Declares or returns an existing track matching `(name, channel, targetPath, propertyPath)`.
    uint32 AddTrack(std::string name,
                    TakeRecorderChannelType channel,
                    std::string targetPath = {},
                    std::string propertyPath = {});

    void RecordTransform(uint32 posTrack,
                         uint32 rotTrack,
                         uint32 scaleTrack,
                         const Mathematics::Vector3& position,
                         const Mathematics::Quaternion& rotation,
                         const Mathematics::Vector3& scale,
                         float32 timeOverride = -1.0f);

    void RecordTransform(const std::string& targetPath,
                         const Mathematics::Vector3& position,
                         const Mathematics::Quaternion& rotation,
                         const Mathematics::Vector3& scale,
                         float32 timeOverride = -1.0f);

    void RecordFloat(uint32 trackIndex, float32 value, float32 timeOverride = -1.0f);
    void RecordFloat(const std::string& targetPath,
                     const std::string& propertyPath,
                     float32 value,
                     float32 timeOverride = -1.0f);

    void RecordValue(uint32 trackIndex,
                     const Mathematics::Vector4& value,
                     uint8 componentCount,
                     float32 timeOverride = -1.0f);

    void RecordCameraCut(uint32 trackIndex,
                         std::string cameraBindingId,
                         const GUID& cameraEntityGuid = {},
                         std::string clipName = {},
                         float32 blendInDuration = 0.0f,
                         float32 blendOutDuration = 0.0f,
                         Math::TweenEasing blendInEasing = Math::TweenEasing::Smooth,
                         Math::TweenEasing blendOutEasing = Math::TweenEasing::Smooth,
                         int32 priority = 0,
                         bool lockToCut = true,
                         float32 timeOverride = -1.0f);

    const std::vector<TakeRecorderTrack>& GetTracks() const { return m_Tracks; }

    /// Bakes recorded tracks into `outTimeline` and transitions to Finalized.
    /// Returns false (leaving `outTimeline` unchanged) if Idle or Canceled.
    bool Finalize(Timeline& outTimeline);

    /// Bakes recorded tracks into a Timeline, serializes deterministically via TimelineSerializer,
    /// and compiles into `outAsset`.
    bool FinalizeToAsset(TimelineAsset& outAsset);

  private:
    float32 ResolveSampleTime(float32 timeOverride) const;
    uint32 FindOrCreateTrack(const std::string& name,
                             TakeRecorderChannelType channel,
                             const std::string& targetPath,
                             const std::string& propertyPath);

    TakeRecorderConfig m_Config;
    TakeRecorderState m_State = TakeRecorderState::Idle;
    float32 m_ElapsedTime = 0.0f;
    std::vector<TakeRecorderTrack> m_Tracks;
};

} // namespace Animation
} // namespace GameEngine
