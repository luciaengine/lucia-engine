using System.Text;
using System.Text.Json;

namespace GameEngine.UnrealConverter.Emitters;

public sealed record LuciaTimelineMarker(float Time, string Name);

public sealed record LuciaTimelineValueKey(
    float Time,
    float[] Value,
    string Label = "",
    string HandleMode = "balanced");

public sealed record LuciaTimelineClip(
    string AssetType, // "Animation" | "Audio" | "Timeline"
    string Name,
    string SourcePath,
    float OffsetOnTimeline,
    float InTime,
    float OutTime,
    bool Muted = false,
    float FadeInDuration = 0f,
    float FadeOutDuration = 0f);

public sealed record LuciaTimelineAudioKey(
    float Time,
    string Name,
    string SourcePath,
    float StartOffset = 0f,
    float EndOffset = 0f,
    float VolumeDb = 0f,
    float PitchScale = 1f);

public sealed record LuciaTimelineAnimationKey(
    float Time,
    string AnimationName,
    string SourcePath,
    float SpeedScale = 1f);

public sealed record LuciaTimelineMethodKey(
    float Time,
    string MethodName,
    string Arguments = "");

public sealed record LuciaTimelineTrack(
    string Type, // "animation" | "audio" | "property" | "position3d" | "rotation3d" | "scale3d" | "blendShape" | "method" | "event" | "bezier"
    string Name,
    string TargetPath = "",
    string PropertyPath = "",
    string Interpolation = "linear",
    string UpdateMode = "continuous",
    List<LuciaTimelineMarker>? Markers = null,
    List<LuciaTimelineClip>? Clips = null,
    List<LuciaTimelineValueKey>? ValueKeys = null,
    List<LuciaTimelineAudioKey>? AudioKeys = null,
    List<LuciaTimelineAnimationKey>? AnimationKeys = null,
    List<LuciaTimelineMethodKey>? MethodKeys = null);

public sealed record LuciaTimelineDocument(
    string Name,
    List<LuciaTimelineTrack> Tracks);

/// <summary>
/// Emits strict Lucia native .timeline JSON documents matching
/// Engine/Modules/Animation/Source/TimelineSerializer.cpp::LoadTimelineFromJson (schemaVersion 1).
/// Only emits allowed keys per kRootFields / kTrackFields / kValueKeyFields / kAudioKeyFields /
/// kAnimationKeyFields / kMethodKeyFields / kClipFields so strict unknown-field checks always pass.
/// </summary>
public static class LuciaTimelineEmitter
{
    private static readonly JsonSerializerOptions PrettyJson = new() { WriteIndented = true };

    public static string BuildTimelineJson(LuciaTimelineDocument doc)
    {
        var tracksJson = new List<Dictionary<string, object>>(doc.Tracks.Count);

        foreach (var tr in doc.Tracks)
        {
            var tObj = new Dictionary<string, object>
            {
                ["type"] = tr.Type,
                ["name"] = string.IsNullOrWhiteSpace(tr.Name) ? tr.Type : tr.Name,
                ["enabled"] = true,
                ["imported"] = true,
                ["updateMode"] = tr.UpdateMode,
                ["interpolation"] = tr.Interpolation,
                ["loopWrap"] = false
            };

            if (!string.IsNullOrWhiteSpace(tr.TargetPath))
                tObj["targetPath"] = tr.TargetPath;
            if (!string.IsNullOrWhiteSpace(tr.PropertyPath))
                tObj["propertyPath"] = tr.PropertyPath;
            if (tr.Type == "audio")
                tObj["useBlend"] = false;

            tObj["markers"] = (tr.Markers ?? []).OrderBy(m => m.Time).Select(m => new Dictionary<string, object>
            {
                ["time"] = MathF.Max(0f, m.Time),
                ["name"] = m.Name
            }).ToList();

            tObj["clips"] = (tr.Clips ?? []).OrderBy(c => c.OffsetOnTimeline).Select(c => new Dictionary<string, object>
            {
                ["clipGuid"] = "00000000-0000-0000-0000-000000000000",
                ["assetType"] = c.AssetType,
                ["name"] = c.Name,
                ["sourcePath"] = c.SourcePath,
                ["offsetOnTimeline"] = MathF.Max(0f, c.OffsetOnTimeline),
                ["inTime"] = MathF.Max(0f, c.InTime),
                ["outTime"] = MathF.Max(c.InTime, c.OutTime),
                ["muted"] = c.Muted,
                ["fadeInDuration"] = MathF.Max(0f, c.FadeInDuration),
                ["fadeOutDuration"] = MathF.Max(0f, c.FadeOutDuration),
                ["markers"] = Array.Empty<object>()
            }).ToList();

            tObj["valueKeys"] = (tr.ValueKeys ?? []).OrderBy(k => k.Time).Select(k =>
            {
                int cc = System.Math.Clamp(k.Value.Length, 1, 4);
                var vals = k.Value.Take(cc).ToArray();
                var ko = new Dictionary<string, object>
                {
                    ["time"] = MathF.Max(0f, k.Time),
                    ["value"] = vals,
                    ["componentCount"] = cc,
                    ["inHandle"] = new[] { 0f, 0f },
                    ["outHandle"] = new[] { 0f, 0f },
                    ["handleMode"] = k.HandleMode
                };
                if (!string.IsNullOrWhiteSpace(k.Label))
                    ko["label"] = k.Label;
                return ko;
            }).ToList();

            tObj["methodKeys"] = (tr.MethodKeys ?? []).OrderBy(k => k.Time).Select(k => new Dictionary<string, object>
            {
                ["time"] = MathF.Max(0f, k.Time),
                ["methodName"] = k.MethodName,
                ["arguments"] = k.Arguments
            }).ToList();

            tObj["audioKeys"] = (tr.AudioKeys ?? []).OrderBy(k => k.Time).Select(k => new Dictionary<string, object>
            {
                ["time"] = MathF.Max(0f, k.Time),
                ["audioGuid"] = "00000000-0000-0000-0000-000000000000",
                ["sourcePath"] = k.SourcePath,
                ["name"] = k.Name,
                ["startOffset"] = MathF.Max(0f, k.StartOffset),
                ["endOffset"] = MathF.Max(0f, k.EndOffset),
                ["volumeDb"] = k.VolumeDb,
                ["pitchScale"] = k.PitchScale > 0f ? k.PitchScale : 1f
            }).ToList();

            tObj["animationKeys"] = (tr.AnimationKeys ?? []).OrderBy(k => k.Time).Select(k => new Dictionary<string, object>
            {
                ["time"] = MathF.Max(0f, k.Time),
                ["animationName"] = k.AnimationName,
                ["animationGuid"] = "00000000-0000-0000-0000-000000000000",
                ["sourcePath"] = k.SourcePath,
                ["speedScale"] = k.SpeedScale > 0f ? k.SpeedScale : 1f
            }).ToList();

            tracksJson.Add(tObj);
        }

        var root = new Dictionary<string, object>
        {
            ["schemaVersion"] = 1,
            ["assetType"] = "Timeline",
            ["tracks"] = tracksJson
        };

        return JsonSerializer.Serialize(root, PrettyJson);
    }

    public static void WriteTimeline(string outputPath, LuciaTimelineDocument doc)
    {
        Directory.CreateDirectory(Path.GetDirectoryName(outputPath) ?? ".");
        File.WriteAllText(outputPath, BuildTimelineJson(doc), new UTF8Encoding(false));
    }
}
