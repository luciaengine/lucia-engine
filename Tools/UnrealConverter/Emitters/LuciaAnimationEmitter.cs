using System.Numerics;
using System.Text;
using System.Text.Json;

namespace GameEngine.UnrealConverter.Emitters;

public sealed record LuciaAnimKey(
    float Time,
    Vector3 Translation,
    Quaternion Rotation,
    Vector3 Scale);

public sealed record LuciaAnimChannel(
    uint BoneIndex,
    string TargetName,
    string Path, // "Translation" | "Rotation" | "Scale" | "MorphWeight"
    LuciaAnimKey[] Keys,
    string Interpolation = "Linear");

public sealed record LuciaAnimClipDocument(
    string Name,
    float Duration,
    LuciaAnimChannel[] Channels,
    string? SourceModelPath = null,
    uint SourceAnimationIndex = 0);

public sealed record LuciaFaceClipDocument(
    string Name,
    float Fps,
    Dictionary<string, float[]> Tracks);

/// <summary>
/// Emits native editable Lucia animation clips (.anim, AnimationClip::LoadEditableData schema),
/// HumanoidRig bone maps (.humanoidrig, schemaVersion 1), and Humanoid Editor facial expression
/// clip libraries (.faceanim.json, FaceClip::Load schema).
/// </summary>
public static class LuciaAnimationEmitter
{
    private static readonly JsonSerializerOptions PrettyJson = new() { WriteIndented = true };

    public static void WriteAnimClip(string outputPath, LuciaAnimClipDocument clip)
    {
        Directory.CreateDirectory(Path.GetDirectoryName(outputPath) ?? ".");
        string json = BuildAnimClipJson(clip);
        File.WriteAllText(outputPath, json, new UTF8Encoding(false));
    }

    public static string BuildAnimClipJson(LuciaAnimClipDocument clip)
    {
        float duration = clip.Duration;
        if (duration <= 0f)
        {
            foreach (var ch in clip.Channels)
                foreach (var k in ch.Keys)
                    duration = MathF.Max(duration, k.Time);
        }

        var root = new Dictionary<string, object>
        {
            ["version"] = 1,
            ["duration"] = duration,
            ["selectedAnimationIndex"] = 0
        };

        if (!string.IsNullOrWhiteSpace(clip.SourceModelPath))
        {
            root["source"] = new Dictionary<string, object>
            {
                ["model"] = $"[path=\"{clip.SourceModelPath}\" guid=\"\"]",
                ["animationIndex"] = clip.SourceAnimationIndex
            };
        }

        var channelsList = new List<Dictionary<string, object>>(clip.Channels.Length);
        foreach (var ch in clip.Channels)
        {
            if (ch.Keys.Length == 0)
                continue;

            var keysList = new List<Dictionary<string, object>>(ch.Keys.Length);
            foreach (var k in ch.Keys.OrderBy(x => x.Time))
            {
                var q = k.Rotation.LengthSquared() > 1e-12f
                    ? Quaternion.Normalize(k.Rotation)
                    : Quaternion.Identity;
                keysList.Add(new Dictionary<string, object>
                {
                    ["time"] = k.Time,
                    ["translation"] = new[] { k.Translation.X, k.Translation.Y, k.Translation.Z },
                    ["rotation"] = new[] { q.X, q.Y, q.Z, q.W },
                    ["scale"] = new[] { k.Scale.X, k.Scale.Y, k.Scale.Z },
                    ["inTangent"] = new[] { 0f, 0f, 0f, 0f },
                    ["outTangent"] = new[] { 0f, 0f, 0f, 0f },
                    ["inWeight"] = new[] { 0.33333334f, 0.33333334f, 0.33333334f, 0.33333334f },
                    ["outWeight"] = new[] { 0.33333334f, 0.33333334f, 0.33333334f, 0.33333334f }
                });
            }

            channelsList.Add(new Dictionary<string, object>
            {
                ["boneIndex"] = ch.BoneIndex,
                ["targetName"] = ch.TargetName,
                ["path"] = ch.Path,
                ["interpolation"] = ch.Interpolation,
                ["keys"] = keysList
            });
        }

        root["channels"] = channelsList;
        return JsonSerializer.Serialize(root, PrettyJson);
    }

    public static void WriteFaceAnimLibrary(string outputPath, IReadOnlyList<LuciaFaceClipDocument> clips)
    {
        Directory.CreateDirectory(Path.GetDirectoryName(outputPath) ?? ".");
        var arr = new List<Dictionary<string, object>>(clips.Count);
        foreach (var c in clips)
        {
            if (c.Tracks.Count == 0)
                continue;
            arr.Add(new Dictionary<string, object>
            {
                ["name"] = string.IsNullOrWhiteSpace(c.Name) ? "FaceClip" : c.Name,
                ["fps"] = MathF.Max(1f, MathF.Min(240f, c.Fps)),
                ["tracks"] = c.Tracks
            });
        }
        File.WriteAllText(outputPath, JsonSerializer.Serialize(arr, PrettyJson), new UTF8Encoding(false));
    }

    /// <summary>
    /// Maps Unreal Engine (UE4/UE5 Mannequin, Quinn/Manny, MetaHuman body + facial)
    /// bone names to Lucia's canonical HumanBone names (Engine/Modules/Animation/Include/Animation/HumanBone.h).
    /// </summary>
    public static string? MapUnrealBoneToLuciaHumanBone(string unrealBoneName)
    {
        string n = unrealBoneName.Trim().ToLowerInvariant();
        if (n.Contains(':'))
            n = n[(n.LastIndexOf(':') + 1)..];

        return n switch
        {
            "pelvis" or "hips" or "hip" => "Hips",
            "spine_01" or "spine" => "Spine",
            "spine_02" or "spine_03" or "chest" or "spine1" => "Chest",
            "spine_04" or "spine_05" or "upperchest" or "spine2" => "UpperChest",
            "neck_01" or "neck_02" or "neck" => "Neck",
            "head" => "Head",

            "clavicle_l" or "leftshoulder" or "l_clavicle" => "LeftShoulder",
            "upperarm_l" or "leftarm" or "leftupperarm" or "l_upperarm" => "LeftUpperArm",
            "lowerarm_l" or "leftforearm" or "leftlowerarm" or "l_lowerarm" => "LeftLowerArm",
            "hand_l" or "lefthand" or "l_hand" => "LeftHand",

            "clavicle_r" or "rightshoulder" or "r_clavicle" => "RightShoulder",
            "upperarm_r" or "rightarm" or "rightupperarm" or "r_upperarm" => "RightUpperArm",
            "lowerarm_r" or "rightforearm" or "rightlowerarm" or "r_lowerarm" => "RightLowerArm",
            "hand_r" or "righthand" or "r_hand" => "RightHand",

            "thigh_l" or "leftupleg" or "leftupperleg" or "l_thigh" => "LeftUpperLeg",
            "calf_l" or "leftleg" or "leftlowerleg" or "l_calf" => "LeftLowerLeg",
            "foot_l" or "leftfoot" or "l_foot" => "LeftFoot",
            "ball_l" or "lefttoebase" or "lefttoes" or "l_ball" => "LeftToes",

            "thigh_r" or "rightupleg" or "rightupperleg" or "r_thigh" => "RightUpperLeg",
            "calf_r" or "rightleg" or "rightlowerleg" or "r_calf" => "RightLowerLeg",
            "foot_r" or "rightfoot" or "r_foot" => "RightFoot",
            "ball_r" or "righttoebase" or "righttoes" or "r_ball" => "RightToes",

            "facial_l_eye" or "eye_l" or "l_eye" or "left_eye" or "lefteye" => "LeftEye",
            "facial_r_eye" or "eye_r" or "r_eye" or "right_eye" or "righteye" => "RightEye",
            "facial_c_jaw" or "jaw" => "Jaw",

            // Fingers (UE5 Manny/Quinn & MetaHuman naming)
            "thumb_01_l" => "LeftThumbProximal",
            "thumb_02_l" => "LeftThumbIntermediate",
            "thumb_03_l" => "LeftThumbDistal",
            "index_01_l" => "LeftIndexProximal",
            "index_02_l" => "LeftIndexIntermediate",
            "index_03_l" => "LeftIndexDistal",
            "middle_01_l" => "LeftMiddleProximal",
            "middle_02_l" => "LeftMiddleIntermediate",
            "middle_03_l" => "LeftMiddleDistal",
            "ring_01_l" => "LeftRingProximal",
            "ring_02_l" => "LeftRingIntermediate",
            "ring_03_l" => "LeftRingDistal",
            "pinky_01_l" => "LeftLittleProximal",
            "pinky_02_l" => "LeftLittleIntermediate",
            "pinky_03_l" => "LeftLittleDistal",

            "thumb_01_r" => "RightThumbProximal",
            "thumb_02_r" => "RightThumbIntermediate",
            "thumb_03_r" => "RightThumbDistal",
            "index_01_r" => "RightIndexProximal",
            "index_02_r" => "RightIndexIntermediate",
            "index_03_r" => "RightIndexDistal",
            "middle_01_r" => "RightMiddleProximal",
            "middle_02_r" => "RightMiddleIntermediate",
            "middle_03_r" => "RightMiddleDistal",
            "ring_01_r" => "RightRingProximal",
            "ring_02_r" => "RightRingIntermediate",
            "ring_03_r" => "RightRingDistal",
            "pinky_01_r" => "RightLittleProximal",
            "pinky_02_r" => "RightLittleIntermediate",
            "pinky_03_r" => "RightLittleDistal",

            _ => null
        };
    }

    /// <summary>
    /// Emits a native Lucia HumanoidRig JSON file (.humanoidrig, schemaVersion 1) when the
    /// source skeleton contains recognizable humanoid bones. Returns true if a rig was written.
    /// </summary>
    public static bool TryWriteHumanoidRig(string outputPath, IReadOnlyList<SkeletonBoneData> bones)
    {
        var mapped = new Dictionary<string, string>(StringComparer.Ordinal);
        foreach (var b in bones)
        {
            string? canonical = MapUnrealBoneToLuciaHumanBone(b.Name);
            if (canonical is not null && !mapped.ContainsKey(canonical))
                mapped[canonical] = b.Name;
        }

        // Need at least Head or Hips + 2 other canonical bones to emit a meaningful humanoid rig
        if (mapped.Count < 3 || (!mapped.ContainsKey("Hips") && !mapped.ContainsKey("Head")))
            return false;

        Directory.CreateDirectory(Path.GetDirectoryName(outputPath) ?? ".");

        var boneMapList = mapped.Select(kv => new Dictionary<string, object>
        {
            ["canonical"] = kv.Key,
            ["sourceBoneName"] = kv.Value,
            ["sourceBoneOccurrence"] = 0,
            ["retargetPoseRotation"] = new[] { 1.0f, 0.0f, 0.0f, 0.0f } // [w, x, y, z] per HumanoidRig.cpp QuatToJson
        }).ToList();

        var chains = new List<Dictionary<string, object>>();
        void TryAddChain(string kind, params string[] chainBones)
        {
            var present = chainBones.Where(mapped.ContainsKey).ToArray();
            if (present.Length >= 2)
            {
                chains.Add(new Dictionary<string, object>
                {
                    ["kind"] = kind,
                    ["start"] = present[0],
                    ["end"] = present[^1],
                    ["includeBones"] = present
                });
            }
        }

        TryAddChain("Spine", "Hips", "Spine", "Chest", "UpperChest");
        TryAddChain("Head", "Neck", "Head");
        TryAddChain("LeftArm", "LeftShoulder", "LeftUpperArm", "LeftLowerArm", "LeftHand");
        TryAddChain("RightArm", "RightShoulder", "RightUpperArm", "RightLowerArm", "RightHand");
        TryAddChain("LeftLeg", "LeftUpperLeg", "LeftLowerLeg", "LeftFoot", "LeftToes");
        TryAddChain("RightLeg", "RightUpperLeg", "RightLowerLeg", "RightFoot", "RightToes");

        var doc = new Dictionary<string, object>
        {
            ["version"] = 1,
            ["auto"] = true,
            ["boneMap"] = boneMapList,
            ["chains"] = chains,
            ["translationBones"] = mapped.ContainsKey("Hips") ? new[] { "Hips" } : Array.Empty<string>(),
            ["attachments"] = Array.Empty<object>()
        };

        File.WriteAllText(outputPath, JsonSerializer.Serialize(doc, PrettyJson), new UTF8Encoding(false));
        return true;
    }
}
