#include "Animation/AnimationTimeline.h"
#include "Animation/TimelineAsset.h"
#include "Animation/TimelineSerializer.h"

#include <cmath>
#include <gtest/gtest.h>
#include <nlohmann/json.hpp>
#include <string>
#include <unordered_map>
#include <vector>

using namespace GameEngine;
using namespace GameEngine::Animation;

namespace
{

constexpr float32 kPi = 3.14159265358979323846f;

CameraCutClip MakeCut(std::string name,
                      std::string bindingId,
                      float32 startTime,
                      float32 endTime,
                      int32 priority = 0,
                      float32 blendIn = 0.0f,
                      float32 blendOut = 0.0f,
                      Math::TweenEasing inEasing = Math::TweenEasing::Linear,
                      Math::TweenEasing outEasing = Math::TweenEasing::Linear,
                      bool lockToCut = true)
{
    CameraCutClip cut;
    cut.Name = std::move(name);
    cut.CameraBindingId = std::move(bindingId);
    cut.CameraEntityGuid = GUID::Generate();
    cut.StartTime = startTime;
    cut.EndTime = endTime;
    cut.Priority = priority;
    cut.BlendInDuration = blendIn;
    cut.BlendOutDuration = blendOut;
    cut.BlendInEasing = inEasing;
    cut.BlendOutEasing = outEasing;
    cut.LockToCut = lockToCut;
    return cut;
}

} // namespace

TEST(SequencerCameraCutTests, EvaluatesHardCutsPriorityAndEndBoundary)
{
    Timeline timeline;
    CameraCutTrack cuts = MakeCameraCutTrack("Cuts");
    CameraCutClip shotA = MakeCut("ShotA", "Cameras/CamA", 1.0f, 3.0f, /*priority=*/0);
    CameraCutClip shotB = MakeCut("ShotB", "Cameras/CamB", 3.0f, 5.0f, /*priority=*/0);
    CameraCutClip overrideCut = MakeCut("Override", "Cameras/CamClose", 1.5f, 2.5f, /*priority=*/10);
    overrideCut.LockToCut = false;
    cuts.CameraCuts = {shotA, shotB, overrideCut};
    timeline.Tracks.push_back(std::move(cuts));

    TimelineEvaluationResult result;

    // Before first cut.
    EvaluateTimeline(timeline, 0.0f, 0.5f, result);
    EXPECT_FALSE(result.ActiveCameraCut.HasActiveCut);
    EXPECT_FALSE(result.ActiveCameraCut.HasSecondaryCut);

    // Inside ShotA before override.
    EvaluateTimeline(timeline, 0.5f, 1.2f, result);
    ASSERT_TRUE(result.ActiveCameraCut.HasActiveCut);
    EXPECT_EQ(result.ActiveCameraCut.PrimaryBindingId, "Cameras/CamA");
    EXPECT_EQ(result.ActiveCameraCut.PrimaryCameraGuid, shotA.CameraEntityGuid);
    EXPECT_TRUE(result.ActiveCameraCut.LockToCut);
    EXPECT_FLOAT_EQ(result.ActiveCameraCut.BlendWeight, 1.0f);
    EXPECT_FALSE(result.ActiveCameraCut.IsBlending);
    EXPECT_FALSE(result.ActiveCameraCut.HasSecondaryCut);

    // Higher-priority override wins over ShotA and exposes ShotA as secondary.
    EvaluateTimeline(timeline, 1.2f, 2.0f, result);
    ASSERT_TRUE(result.ActiveCameraCut.HasActiveCut);
    EXPECT_EQ(result.ActiveCameraCut.PrimaryBindingId, "Cameras/CamClose");
    EXPECT_FALSE(result.ActiveCameraCut.LockToCut);
    EXPECT_TRUE(result.ActiveCameraCut.HasSecondaryCut);
    EXPECT_EQ(result.ActiveCameraCut.SecondaryBindingId, "Cameras/CamA");
    EXPECT_FLOAT_EQ(result.ActiveCameraCut.BlendWeight, 1.0f);

    // Exact boundary between back-to-back ShotA [1, 3) and ShotB [3, 5] selects ShotB cleanly.
    EvaluateTimeline(timeline, 2.8f, 3.0f, result);
    ASSERT_TRUE(result.ActiveCameraCut.HasActiveCut);
    EXPECT_EQ(result.ActiveCameraCut.PrimaryBindingId, "Cameras/CamB");
    EXPECT_FALSE(result.ActiveCameraCut.HasSecondaryCut);

    // Final timeline end boundary holds ShotB.
    EvaluateTimeline(timeline, 4.9f, 5.0f, result);
    ASSERT_TRUE(result.ActiveCameraCut.HasActiveCut);
    EXPECT_EQ(result.ActiveCameraCut.PrimaryBindingId, "Cameras/CamB");

    // Past the end boundary is inactive.
    EvaluateTimeline(timeline, 5.0f, 5.1f, result);
    EXPECT_FALSE(result.ActiveCameraCut.HasActiveCut);
}

TEST(SequencerCameraCutTests, CrossFadesOverlappingCutsDeterministicallyWhenScrubbingBackwards)
{
    Timeline timeline;
    CameraCutTrack cuts = MakeCameraCutTrack("Cuts");
    CameraCutClip base = MakeCut("Base", "Cam/Base", 0.0f, 6.0f, /*priority=*/0);
    // Equal priority, later StartTime wins over base and blends in over 1 s and out over 1 s.
    CameraCutClip insert = MakeCut("Insert", "Cam/Insert", 2.0f, 5.0f, /*priority=*/0,
                                   /*blendIn=*/1.0f, /*blendOut=*/1.0f,
                                   Math::TweenEasing::Linear, Math::TweenEasing::Linear);
    cuts.CameraCuts = {base, insert};
    timeline.Tracks.push_back(std::move(cuts));

    struct Expectation
    {
        float32 Time;
        const char* Primary;
        bool HasSecondary;
        const char* Secondary;
        float32 BlendWeight;
        bool IsBlending;
    };

    const std::vector<Expectation> expectations = {
        {1.0f, "Cam/Base", false, "", 1.0f, false},
        {2.0f, "Cam/Insert", true, "Cam/Base", 0.0f, true},
        {2.5f, "Cam/Insert", true, "Cam/Base", 0.5f, true},
        {3.5f, "Cam/Insert", true, "Cam/Base", 1.0f, false},
        {4.5f, "Cam/Insert", true, "Cam/Base", 0.5f, true},
        {5.0f, "Cam/Base", false, "", 1.0f, false},
    };

    auto verifyAt = [&](float32 prevTime, const Expectation& exp) {
        TimelineEvaluationResult result;
        EvaluateTimeline(timeline, prevTime, exp.Time, result);
        ASSERT_TRUE(result.ActiveCameraCut.HasActiveCut) << exp.Time;
        EXPECT_EQ(result.ActiveCameraCut.PrimaryBindingId, exp.Primary) << exp.Time;
        EXPECT_EQ(result.ActiveCameraCut.HasSecondaryCut, exp.HasSecondary) << exp.Time;
        if (exp.HasSecondary)
            EXPECT_EQ(result.ActiveCameraCut.SecondaryBindingId, exp.Secondary) << exp.Time;
        EXPECT_NEAR(result.ActiveCameraCut.BlendWeight, exp.BlendWeight, 1e-5f) << exp.Time;
        EXPECT_EQ(result.ActiveCameraCut.IsBlending, exp.IsBlending) << exp.Time;
    };

    // Forward pass.
    float32 prev = 0.0f;
    for (const auto& exp : expectations)
    {
        verifyAt(prev, exp);
        prev = exp.Time;
    }

    // Backward scrub pass.
    prev = 6.0f;
    for (auto it = expectations.rbegin(); it != expectations.rend(); ++it)
    {
        verifyAt(prev, *it);
        prev = it->Time;
    }

    // Random seek from far away.
    verifyAt(5.9f, expectations[2]);
    verifyAt(0.1f, expectations[4]);
}

TEST(SequencerSubSequenceTests, FlattensTimeScaledTrimmedAndLoopedShots)
{
    const GUID shotGuid = GUID::Generate();

    Timeline child;
    TimelineTrack move;
    move.Type = TimelineTrackType::Position3D;
    move.Name = "HeroMove";
    move.TargetPath = "Hero";
    move.PropertyPath = "Transform.position";
    TimelineValueKey k0;
    k0.Time = 0.0f;
    k0.ComponentCount = 3;
    k0.Value = Mathematics::Vector4(0.0f, 0.0f, 0.0f, 0.0f);
    TimelineValueKey k1;
    k1.Time = 2.0f;
    k1.ComponentCount = 3;
    k1.Value = Mathematics::Vector4(20.0f, 0.0f, 0.0f, 0.0f);
    move.ValueKeys = {k0, k1};
    child.Tracks.push_back(move);

    TimelineTrack childEvents;
    childEvents.Type = TimelineTrackType::Method;
    childEvents.Name = "ShotEvents";
    TimelineMethodKey cue;
    cue.Time = 1.0f;
    cue.MethodName = "Footstep";
    childEvents.MethodKeys = {cue};
    child.Tracks.push_back(childEvents);

    CameraCutTrack childCuts = MakeCameraCutTrack("ShotCam");
    childCuts.CameraCuts.push_back(MakeCut("CloseUp", "Cam", 0.5f, 1.5f, /*priority=*/5));
    child.Tracks.push_back(childCuts);

    // Master sequence places trimmed child [0.5, 1.5) (1.0 s) at StartOffset = 1.0, TimeScale = 2.0
    // (0.5 s per loop) with Loop = true and DurationOverride = 1.0 (two full loops across [1.0, 2.0)).
    Timeline master;
    CameraCutTrack masterCuts = MakeCameraCutTrack("MasterCam");
    masterCuts.CameraCuts.push_back(MakeCut("Wide", "Master/WideCam", 0.0f, 3.0f, /*priority=*/0));
    master.Tracks.push_back(masterCuts);

    ShotTrack shots = MakeShotTrack("Shots");
    SubSequenceClip shot;
    shot.Name = "RunLoop";
    shot.SequenceGuid = shotGuid;
    shot.TargetPathPrefix = "StageA";
    shot.StartOffset = 1.0f;
    shot.TimeScale = 2.0f;
    shot.TrimStart = 0.5f;
    shot.TrimEnd = 1.5f;
    shot.Loop = true;
    shot.DurationOverride = 1.0f;
    shot.Weight = 0.75f;
    shots.SubSequences.push_back(shot);
    master.Tracks.push_back(shots);

    std::unordered_map<GUID, Timeline> library;
    library.emplace(shotGuid, child);

    SubSequenceResolver resolver;
    resolver.RootSequenceGuid = GUID::Generate();
    resolver.Resolve = [&library](const GUID& guid, const std::filesystem::path&) -> const Timeline* {
        const auto it = library.find(guid);
        return it == library.end() ? nullptr : &it->second;
    };

    TimelineEvaluateOptions options;
    options.SubSequences = &resolver;

    // Sample at parent time 1.25 -> 0.25 s elapsed * 2.0 = 0.5 s into trim [0.5, 1.5) -> child time 1.0 s!
    FlattenedSequenceResult flattened;
    EvaluateSequenceFlattened(master, 0.0f, 1.25f, flattened, options);
    EXPECT_TRUE(flattened.Diagnostics.empty());

    ASSERT_EQ(flattened.ValueSamples.size(), 1u);
    EXPECT_EQ(flattened.ValueSamples[0].TargetPath, "StageA/Hero");
    EXPECT_EQ(flattened.ValueSamples[0].Depth, 1u);
    EXPECT_FLOAT_EQ(flattened.ValueSamples[0].LocalTime, 1.0f);
    EXPECT_FLOAT_EQ(flattened.ValueSamples[0].Value[0], 10.0f);
    EXPECT_FLOAT_EQ(flattened.ValueSamples[0].Weight, 0.75f);

    // Child camera cut (priority 5) overrides master camera cut (priority 0) with TargetPathPrefix joined.
    ASSERT_TRUE(flattened.ActiveCameraCut.HasActiveCut);
    EXPECT_EQ(flattened.ActiveCameraCut.PrimaryBindingId, "StageA/Cam");
    EXPECT_EQ(flattened.ActiveCameraCut.PrimaryDepth, 1u);
    ASSERT_TRUE(flattened.ActiveCameraCut.HasSecondaryCut);
    EXPECT_EQ(flattened.ActiveCameraCut.SecondaryBindingId, "Master/WideCam");

    // Stepping across the entire two-loop shot [0.0, 2.0] fires Footstep twice: at 1.25 s and 1.75 s.
    EvaluateSequenceFlattened(master, 0.0f, 2.0f, flattened, options);
    ASSERT_EQ(flattened.MethodEvents.size(), 2u);
    EXPECT_NEAR(flattened.MethodEvents[0].Time, 1.25f, 1e-5f);
    EXPECT_NEAR(flattened.MethodEvents[1].Time, 1.75f, 1e-5f);
    EXPECT_EQ(flattened.MethodEvents[0].MethodName, "Footstep");

    // EvaluateTimeline also evaluates nested camera cuts & events while preserving valid direct TrackIndex semantics.
    TimelineEvaluationResult directEval;
    EvaluateTimeline(master, 0.0f, 2.0f, directEval, options);
    EXPECT_EQ(directEval.MethodEvents.size(), 2u);
    EXPECT_TRUE(directEval.ValueSamples.empty());
}

TEST(SequencerSubSequenceTests, RejectsSelfMutualCyclesAndExcessiveDepthWhileAllowingDagReuse)
{
    const GUID guidA = GUID::Generate();
    const GUID guidB = GUID::Generate();
    const GUID guidShared = GUID::Generate();

    std::unordered_map<GUID, Timeline> library;

    // 1. Self-cycle: A -> A.
    Timeline selfSeq;
    ShotTrack selfTrack = MakeShotTrack("Self");
    SubSequenceClip selfRef;
    selfRef.Name = "SelfRef";
    selfRef.SequenceGuid = guidA;
    selfRef.DurationOverride = 1.0f;
    selfTrack.SubSequences.push_back(selfRef);
    selfSeq.Tracks.push_back(selfTrack);
    library[guidA] = selfSeq;

    SubSequenceResolver resolver;
    resolver.RootSequenceGuid = guidA;
    resolver.Resolve = [&library](const GUID& guid, const std::filesystem::path&) -> const Timeline* {
        const auto it = library.find(guid);
        return it == library.end() ? nullptr : &it->second;
    };

    std::vector<TimelineDiagnostic> diagnostics;
    EXPECT_FALSE(ValidateTimelineHierarchy(selfSeq, resolver, diagnostics));
    ASSERT_FALSE(diagnostics.empty());
    EXPECT_EQ(diagnostics[0].Code, TimelineDiagnosticCode::SubSequenceCycleDetected);

    // 2. Mutual cycle: A -> B -> A.
    Timeline seqA;
    ShotTrack trackA = MakeShotTrack("ToB");
    SubSequenceClip refB;
    refB.Name = "RefB";
    refB.SequenceGuid = guidB;
    refB.DurationOverride = 2.0f;
    trackA.SubSequences.push_back(refB);
    seqA.Tracks.push_back(trackA);

    Timeline seqB;
    ShotTrack trackB = MakeShotTrack("ToA");
    SubSequenceClip refA;
    refA.Name = "RefA";
    refA.SequenceGuid = guidA;
    refA.DurationOverride = 2.0f;
    trackB.SubSequences.push_back(refA);
    seqB.Tracks.push_back(trackB);

    library[guidA] = seqA;
    library[guidB] = seqB;

    FlattenedSequenceResult flattened;
    TimelineEvaluateOptions options;
    options.SubSequences = &resolver;
    EvaluateSequenceFlattened(seqA, 0.0f, 0.5f, flattened, options);
    ASSERT_FALSE(flattened.Diagnostics.empty());
    EXPECT_EQ(flattened.Diagnostics[0].Code, TimelineDiagnosticCode::SubSequenceCycleDetected);

    // 3. Max nesting depth guard (chain longer than MaxNestingDepth = 3).
    std::vector<GUID> chainGuids;
    for (int i = 0; i < 6; ++i)
        chainGuids.push_back(GUID::Generate());
    for (int i = 0; i < 6; ++i)
    {
        Timeline node;
        if (i + 1 < 6)
        {
            ShotTrack s = MakeShotTrack("Next");
            SubSequenceClip c;
            c.Name = "Next";
            c.SequenceGuid = chainGuids[i + 1];
            c.DurationOverride = 1.0f;
            s.SubSequences.push_back(c);
            node.Tracks.push_back(s);
        }
        library[chainGuids[i]] = node;
    }

    SubSequenceResolver depthResolver;
    depthResolver.RootSequenceGuid = chainGuids[0];
    depthResolver.MaxNestingDepth = 3;
    depthResolver.Resolve = resolver.Resolve;

    EXPECT_FALSE(ValidateTimelineHierarchy(library[chainGuids[0]], depthResolver, diagnostics));
    ASSERT_FALSE(diagnostics.empty());
    EXPECT_EQ(diagnostics[0].Code, TimelineDiagnosticCode::SubSequenceMaxDepthExceeded);

    // 4. DAG reuse (two sibling shots referencing the same shared sequence) is valid.
    Timeline shared;
    TimelineTrack prop;
    prop.Type = TimelineTrackType::Property;
    prop.Name = "Glow";
    TimelineValueKey gk;
    gk.Time = 0.0f;
    gk.Value[0] = 2.0f;
    prop.ValueKeys.push_back(gk);
    shared.Tracks.push_back(prop);
    library[guidShared] = shared;

    Timeline dagRoot;
    ShotTrack dagShots = MakeShotTrack("DagShots");
    SubSequenceClip firstUse;
    firstUse.Name = "Use1";
    firstUse.SequenceGuid = guidShared;
    firstUse.StartOffset = 0.0f;
    firstUse.DurationOverride = 1.0f;
    SubSequenceClip secondUse = firstUse;
    secondUse.Name = "Use2";
    secondUse.StartOffset = 2.0f;
    dagShots.SubSequences = {firstUse, secondUse};
    dagRoot.Tracks.push_back(dagShots);

    SubSequenceResolver dagResolver;
    dagResolver.RootSequenceGuid = GUID::Generate();
    dagResolver.Resolve = resolver.Resolve;

    EXPECT_TRUE(ValidateTimelineHierarchy(dagRoot, dagResolver, diagnostics));
    EXPECT_TRUE(diagnostics.empty());
    EXPECT_FLOAT_EQ(GetTimelineDuration(dagRoot, &dagResolver), 3.0f);
}

TEST(SequencerTakeRecorderTests, RecordsResamplesReducesPausesCancelsAndRoundTripsDeterministically)
{
    TakeRecorderConfig config;
    config.FixedSampleInterval = 0.25f;
    config.EnableKeyReduction = true;
    config.PositionTolerance = 0.01f;
    config.RotationTolerance = 0.01f;
    config.ScaleTolerance = 0.01f;
    config.FloatTolerance = 0.01f;

    TakeRecorderSession session(config);
    session.Start();
    ASSERT_TRUE(session.IsRecording());

    const uint32 camTrack = session.AddTrack("CameraCuts", TakeRecorderChannelType::CameraCut);
    const GUID camAGuid = GUID::Generate();
    const GUID camBGuid = GUID::Generate();

    // Linear motion on X from 0 to 10 over 1.0 s should reduce down to 2 keys under RDP.
    for (int step = 0; step <= 10; ++step)
    {
        const float32 t = static_cast<float32>(step) * 0.1f;
        const Mathematics::Vector3 pos(t * 10.0f, 0.0f, 0.0f);
        const Mathematics::Quaternion rot = Mathematics::Quaternion::FromAxisAngle(
            Mathematics::Vector3(0.0f, 1.0f, 0.0f), t * (kPi * 0.5f));
        const Mathematics::Vector3 scale(1.0f, 1.0f, 1.0f);
        session.RecordTransform("Actor", pos, rot, scale);
        session.RecordFloat("Actor", "Light.intensity", (step == 5) ? 5.0f : 1.0f); // Sharp spike must stay!
        if (step == 0)
            session.RecordCameraCut(camTrack, "CamA", camAGuid, "ShotA", 0.0f, 0.0f, Math::TweenEasing::Smooth, Math::TweenEasing::Smooth, 0, true);
        if (step == 5)
            session.RecordCameraCut(camTrack, "CamB", camBGuid, "ShotB", 0.2f, 0.0f, Math::TweenEasing::Linear, Math::TweenEasing::Smooth, 1, false);
        if (step == 6)
            session.RecordCameraCut(camTrack, "CamB", camBGuid, "ShotB", 0.2f, 0.0f, Math::TweenEasing::Linear, Math::TweenEasing::Smooth, 1, false);

        if (step == 3)
        {
            // Pause ignores Advance and Record calls, then Resume continues without a time gap.
            session.Pause();
            ASSERT_TRUE(session.IsPaused());
            EXPECT_FLOAT_EQ(session.Advance(5.0f), session.GetElapsedTime());
            session.RecordFloat("Actor", "Light.intensity", 999.0f);
            session.Resume();
            ASSERT_TRUE(session.IsRecording());
        }

        if (step < 10)
            session.Advance(0.1f);
    }

    Timeline baked;
    ASSERT_TRUE(session.Finalize(baked));
    EXPECT_EQ(session.GetState(), TakeRecorderState::Finalized);
    ASSERT_FALSE(baked.Tracks.empty());

    // Position and Scale are collinear/constant, so RDP collapses them to 2 endpoints.
    bool sawPosition = false;
    bool sawRotation = false;
    bool sawIntensity = false;
    bool sawCamera = false;
    for (const auto& track : baked.Tracks)
    {
        EXPECT_EQ(track.UpdateMode, TimelineTrackUpdateMode::Capture);
        if (track.Type == TimelineTrackType::Position3D)
        {
            sawPosition = true;
            EXPECT_EQ(track.ValueKeys.size(), 2u);
            EXPECT_NEAR(track.ValueKeys.back().Value[0], 10.0f, 1e-4f);
        }
        else if (track.Type == TimelineTrackType::Rotation3D)
        {
            sawRotation = true;
            EXPECT_EQ(track.ValueKeys.front().ComponentCount, 4u);
            EXPECT_LE(track.ValueKeys.size(), 3u);
        }
        else if (track.Type == TimelineTrackType::Property && track.PropertyPath == "Light.intensity")
        {
            sawIntensity = true;
            bool preservedSpike = false;
            for (const auto& key : track.ValueKeys)
            {
                EXPECT_LT(key.Value[0], 100.0f); // Paused sample was ignored.
                if (key.Value[0] > 4.0f)
                    preservedSpike = true;
            }
            EXPECT_TRUE(preservedSpike);
        }
        else if (track.Type == TimelineTrackType::CameraCut)
        {
            sawCamera = true;
            // Consecutive CamB samples merged into one cut.
            ASSERT_EQ(track.CameraCuts.size(), 2u);
            EXPECT_EQ(track.CameraCuts[0].CameraBindingId, "CamA");
            EXPECT_NEAR(track.CameraCuts[0].EndTime, 0.5f, 1e-4f);
            EXPECT_EQ(track.CameraCuts[1].CameraBindingId, "CamB");
            EXPECT_NEAR(track.CameraCuts[1].EndTime, 1.0f, 1e-4f);
        }
    }
    EXPECT_TRUE(sawPosition);
    EXPECT_TRUE(sawRotation);
    EXPECT_TRUE(sawIntensity);
    EXPECT_TRUE(sawCamera);

    // Deterministic JSON serialization round-trip.
    const std::string jsonA = SaveTimelineToJson(baked).dump();
    Timeline reloaded;
    std::string error;
    ASSERT_TRUE(LoadTimelineFromJson(nlohmann::json::parse(jsonA), reloaded, &error)) << error;
    const std::string jsonB = SaveTimelineToJson(reloaded).dump();
    EXPECT_EQ(jsonA, jsonB);

    // FinalizeToAsset compiles cleanly into a TimelineAsset.
    TakeRecorderSession assetSession;
    assetSession.Start();
    assetSession.RecordFloat("Lamp", "Light.intensity", 2.5f);
    assetSession.Advance(0.5f);
    assetSession.RecordFloat("Lamp", "Light.intensity", 4.0f);
    TimelineAsset compiledAsset(GUID::Generate(), std::filesystem::path("take.timeline"));
    ASSERT_TRUE(assetSession.FinalizeToAsset(compiledAsset));
    ASSERT_NE(compiledAsset.GetCompiled(), nullptr);
    EXPECT_FLOAT_EQ(compiledAsset.GetCompiled()->Duration, 0.5f);

    // Cancel discards data and prevents Finalize from modifying outTimeline.
    TakeRecorderSession canceledSession;
    canceledSession.Start();
    canceledSession.RecordFloat("Lamp", "Light.intensity", 9.0f);
    canceledSession.Cancel();
    EXPECT_EQ(canceledSession.GetState(), TakeRecorderState::Canceled);
    EXPECT_TRUE(canceledSession.GetTracks().empty());
    Timeline sentinel = reloaded;
    EXPECT_FALSE(canceledSession.Finalize(sentinel));
    EXPECT_EQ(sentinel.Tracks.size(), reloaded.Tracks.size());
}

TEST(SequencerSerializationTests, RoundTripsNewTracksValidatesFieldsAndLoadsLegacyTimelines)
{
    const GUID camGuid = GUID::Generate();
    const GUID seqGuid = GUID::Generate();

    Timeline timeline;
    CameraCutTrack cutTrack = MakeCameraCutTrack("CameraCuts");
    CameraCutClip lateCut;
    lateCut.Name = "Late";
    lateCut.CameraBindingId = "Cam/B";
    lateCut.CameraEntityGuid = camGuid;
    lateCut.StartTime = 2.0f;
    lateCut.EndTime = 4.0f;
    lateCut.BlendInDuration = 0.5f;
    lateCut.BlendOutDuration = 0.25f;
    lateCut.BlendInEasing = Math::TweenEasing::QuadInOut;
    lateCut.BlendOutEasing = Math::TweenEasing::SineOut;
    lateCut.Priority = 3;
    lateCut.LockToCut = false;
    CameraCutClip earlyCut = lateCut;
    earlyCut.Name = "Early";
    earlyCut.StartTime = 0.0f;
    earlyCut.EndTime = 2.0f;
    cutTrack.CameraCuts = {lateCut, earlyCut}; // Unsorted intentionally.
    timeline.Tracks.push_back(std::move(cutTrack));

    ShotTrack shotTrack = MakeShotTrack("Shots");
    SubSequenceClip sub;
    sub.Name = "Shot1";
    sub.SequenceGuid = seqGuid;
    sub.SourcePath = "Cinematics/Shot1.timeline";
    sub.TargetPathPrefix = "Stage1";
    sub.StartOffset = 1.0f;
    sub.TimeScale = 1.5f;
    sub.TrimStart = 0.2f;
    sub.TrimEnd = 2.2f;
    sub.Loop = true;
    sub.DurationOverride = 3.0f;
    sub.Weight = 0.8f;
    shotTrack.SubSequences.push_back(sub);
    timeline.Tracks.push_back(std::move(shotTrack));

    const nlohmann::json saved = SaveTimelineToJson(timeline);
    Timeline loaded;
    std::string error;
    ASSERT_TRUE(LoadTimelineFromJson(saved, loaded, &error)) << error;
    ASSERT_EQ(loaded.Tracks.size(), 2u);
    ASSERT_EQ(loaded.Tracks[0].CameraCuts.size(), 2u);
    EXPECT_EQ(loaded.Tracks[0].CameraCuts[0].Name, "Early");
    EXPECT_EQ(loaded.Tracks[0].CameraCuts[1].Name, "Late");
    EXPECT_EQ(loaded.Tracks[0].CameraCuts[1].BlendInEasing, Math::TweenEasing::QuadInOut);
    EXPECT_EQ(loaded.Tracks[0].CameraCuts[1].BlendOutEasing, Math::TweenEasing::SineOut);
    EXPECT_EQ(loaded.Tracks[0].CameraCuts[1].Priority, 3);
    EXPECT_FALSE(loaded.Tracks[0].CameraCuts[1].LockToCut);
    ASSERT_EQ(loaded.Tracks[1].SubSequences.size(), 1u);
    EXPECT_EQ(loaded.Tracks[1].SubSequences[0].SequenceGuid, seqGuid);
    EXPECT_EQ(loaded.Tracks[1].SubSequences[0].TargetPathPrefix, "Stage1");
    EXPECT_FLOAT_EQ(loaded.Tracks[1].SubSequences[0].TimeScale, 1.5f);
    EXPECT_TRUE(loaded.Tracks[1].SubSequences[0].Loop);

    // Invalid camera cut and sub-sequence fields are rejected cleanly.
    const nlohmann::json badCut = {
        {"schemaVersion", 1},
        {"tracks", nlohmann::json::array({{
            {"type", "camera_cut"},
            {"name", "Bad"},
            {"cameraCuts", nlohmann::json::array({{{"startTime", 3.0f}, {"endTime", 1.0f}}})}
        }})}
    };
    EXPECT_FALSE(LoadTimelineFromJson(badCut, loaded, &error));
    EXPECT_NE(error.find("endTime"), std::string::npos) << error;

    const nlohmann::json badEasing = {
        {"schemaVersion", 1},
        {"tracks", nlohmann::json::array({{
            {"type", "camera_cut"},
            {"name", "BadEase"},
            {"cameraCuts", nlohmann::json::array({{{"startTime", 0.0f}, {"endTime", 1.0f}, {"blendInEasing", "wobbly"}}})}
        }})}
    };
    EXPECT_FALSE(LoadTimelineFromJson(badEasing, loaded, &error));
    EXPECT_NE(error.find("blendInEasing"), std::string::npos) << error;

    const nlohmann::json badSub = {
        {"schemaVersion", 1},
        {"tracks", nlohmann::json::array({{
            {"type", "sub_sequence"},
            {"name", "BadSub"},
            {"subSequences", nlohmann::json::array({{{"startOffset", 0.0f}, {"timeScale", -1.0f}}})}
        }})}
    };
    EXPECT_FALSE(LoadTimelineFromJson(badSub, loaded, &error));
    EXPECT_NE(error.find("timeScale"), std::string::npos) << error;

    // Legacy schemaVersion 1 document lacking cameraCuts/subSequences loads unchanged and omits them on save.
    const nlohmann::json legacy = {
        {"schemaVersion", 1},
        {"assetType", "Timeline"},
        {"tracks", nlohmann::json::array({{
            {"type", "property"},
            {"name", "LegacyFade"},
            {"propertyPath", "PostProcessVolume.weight"},
            {"valueKeys", nlohmann::json::array({{{"time", 0.0f}, {"value", 0.5f}}})}
        }})}
    };
    Timeline legacyLoaded;
    ASSERT_TRUE(LoadTimelineFromJson(legacy, legacyLoaded, &error)) << error;
    ASSERT_EQ(legacyLoaded.Tracks.size(), 1u);
    const nlohmann::json legacySaved = SaveTimelineToJson(legacyLoaded);
    EXPECT_FALSE(legacySaved["tracks"][0].contains("cameraCuts"));
    EXPECT_FALSE(legacySaved["tracks"][0].contains("subSequences"));
}
