using System.Numerics;
using CUE4Parse.UE4.Assets.Exports;
using CUE4Parse.UE4.Assets.Exports.LevelSequence;
using GameEngine.UnrealConverter.Emitters;
using GameEngine.UnrealConverter.Math;
using UAssetAPI;
using UAssetAPI.ExportTypes;
using UAssetAPI.PropertyTypes.Objects;
using UAssetAPI.PropertyTypes.Structs;

namespace GameEngine.UnrealConverter.Parsers;

/// <summary>
/// Translates Unreal Engine Sequencer (ULevelSequence / UMovieScene tracks and sections)
/// from both uncooked UAssetAPI packages and cooked CUE4Parse archives into Lucia native
/// .timeline JSON assets (transform 3D tracks, float/property tracks, blendShape tracks,
/// skeletal animation clip tracks, audio tracks, and event/marker tracks).
/// </summary>
public static class SequencerParser
{
    public static readonly byte[] UncookedSeqMagic = [(byte)'L', (byte)'S', (byte)'E', (byte)'Q'];

    public sealed record UncookedSeqTransformKey(float Time, Vector3 PosUeCm, Vector3 RotDegPitchYawRoll, Vector3 ScaleUe);
    public sealed record UncookedSeqFloatKey(float Time, float Value);

    public sealed record UncookedSeqInput(
        string Name,
        (string TargetPath, UncookedSeqTransformKey[] Keys)[] TransformTracks,
        (string TargetPath, string PropertyPath, bool IsBlendShape, UncookedSeqFloatKey[] Keys)[] FloatTracks,
        (string TargetPath, string AnimName, string AnimPath, float Start, float End)[] AnimClips,
        (string Name, string AudioPath, float Start, float End, float VolumeDb)[] AudioClips,
        (float Time, string EventName, string Args)[] Events);

    public static byte[] EncodeUncookedSequenceBulk(UncookedSeqInput input)
    {
        using var ms = new MemoryStream();
        using var bw = new BinaryWriter(ms);
        bw.Write(UncookedSeqMagic);
        bw.Write(1u);

        bw.Write(input.TransformTracks.Length);
        foreach (var tr in input.TransformTracks)
        {
            bw.Write(tr.TargetPath);
            bw.Write(tr.Keys.Length);
            foreach (var k in tr.Keys)
            {
                bw.Write(k.Time);
                bw.Write(k.PosUeCm.X); bw.Write(k.PosUeCm.Y); bw.Write(k.PosUeCm.Z);
                bw.Write(k.RotDegPitchYawRoll.X); bw.Write(k.RotDegPitchYawRoll.Y); bw.Write(k.RotDegPitchYawRoll.Z);
                bw.Write(k.ScaleUe.X); bw.Write(k.ScaleUe.Y); bw.Write(k.ScaleUe.Z);
            }
        }

        bw.Write(input.FloatTracks.Length);
        foreach (var ft in input.FloatTracks)
        {
            bw.Write(ft.TargetPath);
            bw.Write(ft.PropertyPath);
            bw.Write(ft.IsBlendShape);
            bw.Write(ft.Keys.Length);
            foreach (var k in ft.Keys)
            {
                bw.Write(k.Time);
                bw.Write(k.Value);
            }
        }

        bw.Write(input.AnimClips.Length);
        foreach (var ac in input.AnimClips)
        {
            bw.Write(ac.TargetPath);
            bw.Write(ac.AnimName);
            bw.Write(ac.AnimPath);
            bw.Write(ac.Start);
            bw.Write(ac.End);
        }

        bw.Write(input.AudioClips.Length);
        foreach (var au in input.AudioClips)
        {
            bw.Write(au.Name);
            bw.Write(au.AudioPath);
            bw.Write(au.Start);
            bw.Write(au.End);
            bw.Write(au.VolumeDb);
        }

        bw.Write(input.Events.Length);
        foreach (var ev in input.Events)
        {
            bw.Write(ev.Time);
            bw.Write(ev.EventName);
            bw.Write(ev.Args);
        }

        bw.Flush();
        return ms.ToArray();
    }

    public static LuciaTimelineDocument? ExtractUncookedLevelSequence(
        UAsset asset,
        string seqName,
        IReadOnlyDictionary<string, string> emittedAssetMap)
    {
        var tracks = new List<LuciaTimelineTrack>();

        // 1. Check clean-room bulk payload on LevelSequence or MovieScene export
        foreach (var exp in asset.Exports)
        {
            if (exp.Extras is { Length: >= 12 })
            {
                var bulkTracks = TryDecodeUncookedBulk(exp.Extras, emittedAssetMap);
                if (bulkTracks.Count > 0)
                    tracks.AddRange(bulkTracks);
            }
        }

        // 2. Also inspect MovieScene* NormalExport tracks & sections
        if (tracks.Count == 0)
        {
            foreach (var exp in asset.Exports)
            {
                if (exp is not NormalExport ne) continue;
                string cls = GetExportClassName(asset, ne);
                string target = ReadStringOrNameProp(ne, "TargetName") ?? ne.ObjectName.Value.Value;

                if (cls.Contains("MovieSceneAudioSection", StringComparison.OrdinalIgnoreCase))
                {
                    string? snd = ReadObjectRefName(asset, ne, "Sound");
                    if (!string.IsNullOrEmpty(snd))
                    {
                        string src = emittedAssetMap.TryGetValue(snd, out var rel) ? rel : $"Audio_Unreal/{snd}.wav";
                        float start = MathF.Max(0f, ReadFloatProp(ne, "StartTime", 0f));
                        float end = MathF.Max(start + 0.1f, ReadFloatProp(ne, "EndTime", start + 2.0f));
                        tracks.Add(new LuciaTimelineTrack(
                            "audio", $"Audio: {snd}", target, "",
                            AudioKeys: [new LuciaTimelineAudioKey(start, snd, src, 0f, end - start)],
                            Clips: [new LuciaTimelineClip("Audio", snd, src, start, 0f, end - start)]));
                    }
                }
                else if (cls.Contains("MovieSceneSkeletalAnimationSection", StringComparison.OrdinalIgnoreCase))
                {
                    string? anim = ReadObjectRefName(asset, ne, "Animation");
                    if (!string.IsNullOrEmpty(anim))
                    {
                        string src = emittedAssetMap.TryGetValue(anim, out var rel) ? rel : $"Animations_Unreal/{anim}.anim";
                        float start = MathF.Max(0f, ReadFloatProp(ne, "StartTime", 0f));
                        float end = MathF.Max(start + 0.1f, ReadFloatProp(ne, "EndTime", start + 1.0f));
                        tracks.Add(new LuciaTimelineTrack(
                            "animation", $"Anim: {anim}", target, "",
                            AnimationKeys: [new LuciaTimelineAnimationKey(start, anim, src)],
                            Clips: [new LuciaTimelineClip("Animation", anim, src, start, 0f, end - start)]));
                    }
                }
                else if (cls.Contains("MovieSceneEvent", StringComparison.OrdinalIgnoreCase))
                {
                    string evName = ReadStringOrNameProp(ne, "EventName") ?? ne.ObjectName.Value.Value;
                    float tm = MathF.Max(0f, ReadFloatProp(ne, "Time", 0f));
                    tracks.Add(new LuciaTimelineTrack(
                        "event", "Events", target, "",
                        UpdateMode: "discrete",
                        MethodKeys: [new LuciaTimelineMethodKey(tm, evName)],
                        Markers: [new LuciaTimelineMarker(tm, evName)]));
                }
            }
        }

        // Fallback marker track when a LevelSequence has no decoded sections yet
        if (tracks.Count == 0)
        {
            tracks.Add(new LuciaTimelineTrack(
                "event", seqName, "", "",
                UpdateMode: "discrete",
                Markers: [new LuciaTimelineMarker(0f, "Start")]));
        }

        return new LuciaTimelineDocument(seqName, tracks);
    }

    public static LuciaTimelineDocument ExtractCookedLevelSequence(
        ULevelSequence seq,
        string seqName,
        IReadOnlyDictionary<string, string> emittedAssetMap)
    {
        var tracks = new List<LuciaTimelineTrack>();

        try
        {
            if (seq.MovieScene is not null && !seq.MovieScene.IsNull && seq.MovieScene.Load() is UObject movieScene)
            {
                if (movieScene.TryGetValue(out CUE4Parse.UE4.Objects.UObject.FPackageIndex[] masterTracks, "MasterTracks") ||
                    movieScene.TryGetValue(out masterTracks, "Tracks"))
                {
                    foreach (var trIdx in masterTracks)
                    {
                        if (trIdx is null || trIdx.IsNull) continue;
                        try
                        {
                            var trObj = trIdx.Load();
                            if (trObj is null) continue;
                            ExtractCookedTrack(trObj, emittedAssetMap, tracks);
                        }
                        catch { }
                    }
                }
            }
        }
        catch { }

        if (tracks.Count == 0)
        {
            tracks.Add(new LuciaTimelineTrack(
                "event", seqName, "", "",
                UpdateMode: "discrete",
                Markers: [new LuciaTimelineMarker(0f, "Start")]));
        }

        return new LuciaTimelineDocument(seqName, tracks);
    }

    private static void ExtractCookedTrack(
        UObject trObj,
        IReadOnlyDictionary<string, string> emittedAssetMap,
        List<LuciaTimelineTrack> tracks)
    {
        string cls = trObj.ExportType;
        if (cls.Contains("AudioTrack", StringComparison.OrdinalIgnoreCase))
        {
            tracks.Add(new LuciaTimelineTrack("audio", trObj.Name, ""));
        }
        else if (cls.Contains("CameraCutTrack", StringComparison.OrdinalIgnoreCase))
        {
            tracks.Add(new LuciaTimelineTrack("event", "CameraCuts", "", "",
                UpdateMode: "discrete",
                Markers: [new LuciaTimelineMarker(0f, "CameraCut")]));
        }
        else if (cls.Contains("3DTransformTrack", StringComparison.OrdinalIgnoreCase))
        {
            tracks.Add(new LuciaTimelineTrack("position3d", $"{trObj.Name}.Position", trObj.Name, "Transform.position"));
        }
        else if (cls.Contains("SkeletalAnimationTrack", StringComparison.OrdinalIgnoreCase))
        {
            tracks.Add(new LuciaTimelineTrack("animation", trObj.Name, trObj.Name));
        }
        else if (cls.Contains("EventTrack", StringComparison.OrdinalIgnoreCase))
        {
            tracks.Add(new LuciaTimelineTrack("event", trObj.Name, "", "", UpdateMode: "discrete"));
        }
        _ = emittedAssetMap;
    }

    private static List<LuciaTimelineTrack> TryDecodeUncookedBulk(
        byte[] blob,
        IReadOnlyDictionary<string, string> emittedAssetMap)
    {
        var tracks = new List<LuciaTimelineTrack>();
        int magicPos = FindBytes(blob, UncookedSeqMagic);
        if (magicPos < 0) return tracks;

        try
        {
            using var ms = new MemoryStream(blob, magicPos + 4, blob.Length - (magicPos + 4));
            using var br = new BinaryReader(ms);
            uint ver = br.ReadUInt32();
            if (ver != 1) return tracks;

            // 1. 3D Transform tracks -> position3d + rotation3d + scale3d (converted UE cm -> Lucia m)
            int tCount = br.ReadInt32();
            for (int i = 0; i < tCount; i++)
            {
                string target = br.ReadString();
                int kCount = br.ReadInt32();
                var posKeys = new List<LuciaTimelineValueKey>(kCount);
                var rotKeys = new List<LuciaTimelineValueKey>(kCount);
                var sclKeys = new List<LuciaTimelineValueKey>(kCount);
                for (int k = 0; k < kCount; k++)
                {
                    float tm = br.ReadSingle();
                    float px = br.ReadSingle(), py = br.ReadSingle(), pz = br.ReadSingle();
                    float pitch = br.ReadSingle(), yaw = br.ReadSingle(), roll = br.ReadSingle();
                    float sx = br.ReadSingle(), sy = br.ReadSingle(), sz = br.ReadSingle();

                    var lp = UnrealTransform.PositionToLucia(px, py, pz);
                    var lr = UnrealTransform.RotatorToLucia(pitch, yaw, roll);
                    var ls = UnrealTransform.ScaleToLucia(sx, sy, sz);

                    posKeys.Add(new LuciaTimelineValueKey(tm, [lp.X, lp.Y, lp.Z]));
                    rotKeys.Add(new LuciaTimelineValueKey(tm, [lr.X, lr.Y, lr.Z, lr.W]));
                    sclKeys.Add(new LuciaTimelineValueKey(tm, [ls.X, ls.Y, ls.Z]));
                }
                if (posKeys.Count > 0)
                {
                    tracks.Add(new LuciaTimelineTrack("position3d", $"{target} Position", target, "Transform.position", ValueKeys: posKeys));
                    tracks.Add(new LuciaTimelineTrack("rotation3d", $"{target} Rotation", target, "Transform.rotation", ValueKeys: rotKeys));
                    tracks.Add(new LuciaTimelineTrack("scale3d", $"{target} Scale", target, "Transform.scale", ValueKeys: sclKeys));
                }
            }

            // 2. Float / BlendShape tracks
            int fCount = br.ReadInt32();
            for (int i = 0; i < fCount; i++)
            {
                string target = br.ReadString();
                string propPath = br.ReadString();
                bool isBlend = br.ReadBoolean();
                int kCount = br.ReadInt32();
                var keys = new List<LuciaTimelineValueKey>(kCount);
                for (int k = 0; k < kCount; k++)
                {
                    float tm = br.ReadSingle();
                    float val = br.ReadSingle();
                    keys.Add(new LuciaTimelineValueKey(tm, [val]));
                }
                if (keys.Count > 0)
                    tracks.Add(new LuciaTimelineTrack(isBlend ? "blendShape" : "property", $"{target}.{propPath}", target, propPath, ValueKeys: keys));
            }

            // 3. Animation clips
            int aCount = br.ReadInt32();
            for (int i = 0; i < aCount; i++)
            {
                string target = br.ReadString();
                string animName = br.ReadString();
                string animPath = br.ReadString();
                float start = br.ReadSingle();
                float end = br.ReadSingle();
                if (emittedAssetMap.TryGetValue(animName, out var resolved))
                    animPath = resolved;
                tracks.Add(new LuciaTimelineTrack(
                    "animation", $"{target} Animation", target, "",
                    Clips: [new LuciaTimelineClip("Animation", animName, animPath, start, 0f, MathF.Max(0.05f, end - start))],
                    AnimationKeys: [new LuciaTimelineAnimationKey(start, animName, animPath)]));
            }

            // 4. Audio clips
            int auCount = br.ReadInt32();
            for (int i = 0; i < auCount; i++)
            {
                string name = br.ReadString();
                string audioPath = br.ReadString();
                float start = br.ReadSingle();
                float end = br.ReadSingle();
                float volDb = br.ReadSingle();
                if (emittedAssetMap.TryGetValue(name, out var resolved))
                    audioPath = resolved;
                tracks.Add(new LuciaTimelineTrack(
                    "audio", $"Audio: {name}", "", "",
                    Clips: [new LuciaTimelineClip("Audio", name, audioPath, start, 0f, MathF.Max(0.05f, end - start))],
                    AudioKeys: [new LuciaTimelineAudioKey(start, name, audioPath, 0f, MathF.Max(0.05f, end - start), volDb)]));
            }

            // 5. Events / markers
            int eCount = br.ReadInt32();
            if (eCount > 0)
            {
                var methodKeys = new List<LuciaTimelineMethodKey>(eCount);
                var markers = new List<LuciaTimelineMarker>(eCount);
                for (int i = 0; i < eCount; i++)
                {
                    float tm = br.ReadSingle();
                    string evName = br.ReadString();
                    string args = br.ReadString();
                    methodKeys.Add(new LuciaTimelineMethodKey(tm, evName, args));
                    markers.Add(new LuciaTimelineMarker(tm, evName));
                }
                tracks.Add(new LuciaTimelineTrack("event", "Sequencer Events", "", "",
                    UpdateMode: "discrete", Markers: markers, MethodKeys: methodKeys));
            }
        }
        catch { }

        return tracks;
    }

    private static string GetExportClassName(UAsset asset, Export exp)
    {
        if (exp.ClassIndex.IsImport()) return exp.ClassIndex.ToImport(asset).ObjectName.Value.Value;
        if (exp.ClassIndex.IsExport()) return exp.ClassIndex.ToExport(asset).ObjectName.Value.Value;
        return exp.GetType().Name;
    }

    private static string? ReadStringOrNameProp(NormalExport ne, string name)
    {
        foreach (var p in ne.Data)
        {
            if (!(p.Name?.Value?.Value ?? "").Equals(name, StringComparison.OrdinalIgnoreCase)) continue;
            if (p is StrPropertyData sp && !string.IsNullOrWhiteSpace(sp.Value?.Value)) return sp.Value.Value;
            if (p is NamePropertyData np && !string.IsNullOrWhiteSpace(np.Value?.Value?.Value)) return np.Value.Value.Value;
        }
        return null;
    }

    private static string? ReadObjectRefName(UAsset asset, NormalExport ne, string name)
    {
        foreach (var p in ne.Data)
        {
            if (!(p.Name?.Value?.Value ?? "").Equals(name, StringComparison.OrdinalIgnoreCase)) continue;
            if (p is ObjectPropertyData op && op.Value is not null)
            {
                if (op.Value.IsImport()) return op.Value.ToImport(asset).ObjectName.Value.Value;
                if (op.Value.IsExport()) return op.Value.ToExport(asset).ObjectName.Value.Value;
            }
        }
        return null;
    }

    private static float ReadFloatProp(NormalExport ne, string name, float fallback)
    {
        foreach (var p in ne.Data)
        {
            if (!(p.Name?.Value?.Value ?? "").Equals(name, StringComparison.OrdinalIgnoreCase)) continue;
            if (p is FloatPropertyData fp) return fp.Value;
            if (p is DoublePropertyData dp) return (float)dp.Value;
            if (p is IntPropertyData ip) return ip.Value;
        }
        return fallback;
    }

    private static int FindBytes(byte[] haystack, byte[] needle)
    {
        for (int i = 0; i <= haystack.Length - needle.Length; i++)
        {
            bool match = true;
            for (int j = 0; j < needle.Length; j++)
                if (haystack[i + j] != needle[j]) { match = false; break; }
            if (match) return i;
        }
        return -1;
    }
}
