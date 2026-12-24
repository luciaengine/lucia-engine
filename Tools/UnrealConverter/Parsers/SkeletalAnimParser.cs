using System.Buffers.Binary;
using System.Numerics;
using CUE4Parse.UE4.Assets.Exports.Animation;
using CUE4Parse.UE4.Assets.Exports.SkeletalMesh;
using CUE4Parse.UE4.Objects.Core.Math;
using CUE4Parse.UE4.Readers;
using GameEngine.UnrealConverter.Emitters;
using GameEngine.UnrealConverter.Math;
using UAssetAPI;
using UAssetAPI.ExportTypes;
using UAssetAPI.PropertyTypes.Objects;
using UAssetAPI.PropertyTypes.Structs;

namespace GameEngine.UnrealConverter.Parsers;

/// <summary>
/// Extracts USkeletalMesh, USkeleton, UMorphTarget, and UAnimSequence from both:
///   - Cooked Unreal archives (via Apache-2.0 CUE4Parse core)
///   - Uncooked editor .uasset files (via MIT UAssetAPI + clean-room bulk decoders)
/// </summary>
public static class SkeletalAnimParser
{
    public static readonly byte[] UncookedSkelMagic = [(byte)'L', (byte)'S', (byte)'K', (byte)'L'];
    public static readonly byte[] UncookedAnimMagic = [(byte)'L', (byte)'A', (byte)'N', (byte)'M'];

    // =========================================================================
    // Cooked CUE4Parse extractors
    // =========================================================================

    public static SkeletonBoneData[] ExtractCookedSkeleton(FReferenceSkeleton? refSkel)
    {
        if (refSkel?.FinalRefBoneInfo is null || refSkel.FinalRefBoneInfo.Length == 0)
            return [];

        int count = refSkel.FinalRefBoneInfo.Length;
        var bones = new SkeletonBoneData[count];
        for (int i = 0; i < count; i++)
        {
            var info = refSkel.FinalRefBoneInfo[i];
            string name = string.IsNullOrWhiteSpace(info.Name.Text) ? $"Bone_{i}" : info.Name.Text;
            int parent = info.ParentIndex;

            Vector3 trans = Vector3.Zero;
            Quaternion rot = Quaternion.Identity;
            Vector3 scale = Vector3.One;
            if (refSkel.FinalRefBonePose is not null && i < refSkel.FinalRefBonePose.Length)
            {
                var pose = refSkel.FinalRefBonePose[i];
                trans = UnrealTransform.PositionToGltf(pose.Translation.X, pose.Translation.Y, pose.Translation.Z);
                rot = UnrealTransform.QuatToGltf(new Quaternion(pose.Rotation.X, pose.Rotation.Y, pose.Rotation.Z, pose.Rotation.W));
                scale = UnrealTransform.ScaleToGltf(pose.Scale3D.X, pose.Scale3D.Y, pose.Scale3D.Z);
            }

            bones[i] = new SkeletonBoneData(name, parent, trans, rot, scale);
        }
        return bones;
    }

    public static SkeletalMeshDocument? ExtractCookedSkeletalMesh(USkeletalMesh sm, string assetName)
    {
        if (sm.LODModels is null || sm.LODModels.Length == 0)
            return null;

        try
        {
            sm.PopulateMorphTargetVerticesData();
        }
        catch
        {
            // Some cooked meshes lack morph buffers; keep base skeletal mesh conversion alive
        }

        var lod = sm.LODModels[0];
        if (lod is null || lod.Sections is null || lod.Sections.Length == 0)
            return null;

        var bones = ExtractCookedSkeleton(sm.ReferenceSkeleton);
        if (bones.Length == 0)
            bones = [new SkeletonBoneData("root", -1, Vector3.Zero, Quaternion.Identity, Vector3.One)];

        // Extract vertices from VertexBufferGPUSkin or legacy SoftVertices
        var verts = ExtractLodVertices(lod);
        if (verts is null || verts.Length == 0)
            return null;

        int vCount = verts.Length;
        var positions = new Vector3[vCount];
        var normals = new Vector3[vCount];
        var tangents = new Vector4[vCount];
        var uvs = new Vector2[vCount];
        var skinWeights = new SkinWeight4[vCount];

        // Build per-vertex BoneMap lookup from sections
        var sectionForVert = new FSkelMeshSection?[vCount];
        foreach (var sec in lod.Sections)
        {
            int start = (int)sec.BaseVertexIndex;
            int end = System.Math.Min(vCount, start + sec.NumVertices);
            for (int v = System.Math.Max(0, start); v < end; v++)
                sectionForVert[v] = sec;
        }

        for (int i = 0; i < vCount; i++)
        {
            var v = verts[i];
            positions[i] = UnrealTransform.PositionToGltf(v.Pos.X, v.Pos.Y, v.Pos.Z);

            // Normal[0] = TangentX, Normal[2] = TangentZ (surface normal)
            if (v.Normal is { Length: >= 3 })
            {
                var n = (FVector4)v.Normal[2];
                normals[i] = UnrealTransform.NormalToGltf(n.X, n.Y, n.Z);
                var t = (FVector4)v.Normal[0];
                tangents[i] = UnrealTransform.TangentToGltf(t.X, t.Y, t.Z, n.W < 0f ? -1f : 1f);
            }
            else
            {
                normals[i] = Vector3.UnitY;
                tangents[i] = new Vector4(1f, 0f, 0f, 1f);
            }

            if (v.UVs is { Length: > 0 })
                uvs[i] = new Vector2(v.UVs[0].U, v.UVs[0].V);

            skinWeights[i] = ResolveSkinWeight(v.Infs, sectionForVert[i]?.BoneMap, bones.Length);
        }

        // Material slot names
        var matNames = new List<string>();
        if (sm.SkeletalMaterials is not null)
        {
            foreach (var smMat in sm.SkeletalMaterials)
            {
                string mName = smMat.MaterialSlotName?.Text ?? smMat.ImportedMaterialSlotName?.Text ?? "";
                if (string.IsNullOrWhiteSpace(mName) && smMat.MaterialInterface is not null && !smMat.MaterialInterface.IsNull)
                    mName = smMat.MaterialInterface.Name;
                matNames.Add(string.IsNullOrWhiteSpace(mName) ? $"Slot_{matNames.Count}" : mName);
            }
        }

        // Sections + indices (reverse triangle winding for Unreal LH -> glTF RH)
        var sections = new List<MeshSectionData>();
        if (lod.Indices is not null && lod.Indices.Length >= 3)
        {
            foreach (var sec in lod.Sections)
            {
                if (sec.bDisabled || sec.NumTriangles <= 0)
                    continue;
                var idxList = new List<int>(sec.NumTriangles * 3);
                for (int t = 0; t < sec.NumTriangles; t++)
                {
                    int b = sec.BaseIndex + t * 3;
                    if (b + 2 >= lod.Indices.Length) break;
                    int i0 = (int)lod.Indices[b];
                    int i1 = (int)lod.Indices[b + 1];
                    int i2 = (int)lod.Indices[b + 2];
                    idxList.Add(i0);
                    idxList.Add(i1);
                    idxList.Add(i2);
                }
                if (idxList.Count >= 3)
                {
                    string matName = sec.MaterialIndex >= 0 && sec.MaterialIndex < matNames.Count
                        ? matNames[sec.MaterialIndex]
                        : $"Slot_{sec.MaterialIndex}";
                    sections.Add(new MeshSectionData(matName, idxList.ToArray()));
                }
            }
        }

        if (sections.Count == 0)
            return null;

        // Extract MorphTargets (LOD 0)
        var morphTargets = new List<MorphTargetData>();
        if (sm.MorphTargets is not null)
        {
            foreach (var mtIdx in sm.MorphTargets)
            {
                if (mtIdx is null || mtIdx.IsNull) continue;
                try
                {
                    if (mtIdx.Load() is UMorphTarget mt && mt.MorphLODModels is { Length: > 0 })
                    {
                        var mtLod = mt.MorphLODModels[0];
                        if (mtLod?.Vertices is { Length: > 0 })
                        {
                            var deltas = new List<MorphTargetDeltaData>(mtLod.Vertices.Length);
                            foreach (var d in mtLod.Vertices)
                            {
                                if (d.SourceIdx < (uint)vCount)
                                {
                                    deltas.Add(new MorphTargetDeltaData(
                                        (int)d.SourceIdx,
                                        UnrealTransform.DeltaToGltf(d.PositionDelta.X, d.PositionDelta.Y, d.PositionDelta.Z),
                                        UnrealTransform.NormalToGltf(d.TangentZDelta.X, d.TangentZDelta.Y, d.TangentZDelta.Z) * 0f));
                                }
                            }
                            if (deltas.Count > 0)
                                morphTargets.Add(new MorphTargetData(mt.Name, deltas.ToArray()));
                        }
                    }
                }
                catch
                {
                    // Skip broken external morph target reference
                }
            }
        }

        var part = new SkeletalPartGeometry(
            assetName,
            positions,
            normals,
            uvs,
            skinWeights,
            sections.ToArray(),
            morphTargets.Count > 0 ? morphTargets.ToArray() : null,
            tangents);

        return new SkeletalMeshDocument(assetName, bones, [part]);
    }

    private static FSkelMeshVertexBase[]? ExtractLodVertices(FStaticLODModel lod)
    {
        var vb = lod.VertexBufferGPUSkin;
        if (vb is not null)
        {
            if (vb.VertsFloat is { Length: > 0 }) return vb.VertsFloat;
            if (vb.VertsHalf is { Length: > 0 }) return vb.VertsHalf;
            if (vb.VertsFloatPacked is { Length: > 0 }) return vb.VertsFloatPacked;
            if (vb.VertsHalfPacked is { Length: > 0 }) return vb.VertsHalfPacked;
        }

        // Legacy fallback: concatenate section SoftVertices
        var list = new List<FSkelMeshVertexBase>();
        if (lod.Sections is not null)
        {
            foreach (var sec in lod.Sections)
                if (sec.SoftVertices is { Length: > 0 })
                    list.AddRange(sec.SoftVertices);
        }
        return list.Count > 0 ? list.ToArray() : null;
    }

    private static SkinWeight4 ResolveSkinWeight(FSkinWeightInfo? infs, ushort[]? boneMap, int totalBones)
    {
        if (infs?.BoneIndex is null || infs.BoneWeight is null || infs.BoneIndex.Length == 0)
            return SkinWeight4.Rigid(0);

        float denom = infs.bUse16BitBoneWeight ? 65535.0f : 255.0f;
        int n = System.Math.Min(infs.BoneIndex.Length, infs.BoneWeight.Length);
        var pairs = new List<(int Bone, float Weight)>(n);
        for (int i = 0; i < n; i++)
        {
            float w = infs.BoneWeight[i] / denom;
            if (w <= 1e-6f) continue;
            int localBone = infs.BoneIndex[i];
            int globalBone = (boneMap is not null && localBone < boneMap.Length) ? boneMap[localBone] : localBone;
            if (globalBone >= 0 && globalBone < totalBones)
                pairs.Add((globalBone, w));
        }

        if (pairs.Count == 0)
            return SkinWeight4.Rigid(0);

        pairs.Sort((a, b) => b.Weight.CompareTo(a.Weight));
        int j0 = pairs.Count > 0 ? pairs[0].Bone : 0;
        int j1 = pairs.Count > 1 ? pairs[1].Bone : 0;
        int j2 = pairs.Count > 2 ? pairs[2].Bone : 0;
        int j3 = pairs.Count > 3 ? pairs[3].Bone : 0;
        float w0 = pairs.Count > 0 ? pairs[0].Weight : 1f;
        float w1 = pairs.Count > 1 ? pairs[1].Weight : 0f;
        float w2 = pairs.Count > 2 ? pairs[2].Weight : 0f;
        float w3 = pairs.Count > 3 ? pairs[3].Weight : 0f;
        return new SkinWeight4(j0, j1, j2, j3, w0, w1, w2, w3);
    }

    public static (LuciaAnimClipDocument? Clip, LuciaFaceClipDocument? FaceClip) ExtractCookedAnimSequence(
        UAnimSequence anim,
        SkeletonBoneData[]? skeleton,
        string assetName)
    {
        float duration = anim.SequenceLength > 0f ? anim.SequenceLength : 0f;
        int numFrames = System.Math.Max(1, anim.NumFrames);
        float fps = duration > 1e-5f && numFrames > 1 ? (numFrames - 1) / duration : 30f;

        var channels = new List<LuciaAnimChannel>();
        var trackMap = anim.GetTrackMap();

        string ResolveBoneName(int boneIndex)
        {
            if (skeleton is not null && boneIndex >= 0 && boneIndex < skeleton.Length)
                return skeleton[boneIndex].Name;
            return $"Bone_{boneIndex}";
        }

        // 1. RawAnimationData (uncompressed tracks)
        if (anim.RawAnimationData is { Length: > 0 })
        {
            for (int t = 0; t < anim.RawAnimationData.Length; t++)
            {
                var track = anim.RawAnimationData[t];
                int boneIdx = (trackMap is not null && t < trackMap.Length) ? trackMap[t].BoneTreeIndex : t;
                string boneName = ResolveBoneName(boneIdx);
                AddRawTrackChannels(channels, (uint)System.Math.Max(0, boneIdx), boneName, track, duration, numFrames);
            }
        }
        // 2. UE Compressed Animation Data (FUECompressedAnimData)
        else if (anim.CompressedDataStructure is FUECompressedAnimData ueComp &&
                 ueComp.CompressedByteStream is { Length: > 0 } &&
                 ueComp.CompressedTrackOffsets is { Length: >= 2 })
        {
            int frames = System.Math.Max(1, ueComp.CompressedNumberOfFrames > 0 ? ueComp.CompressedNumberOfFrames : numFrames);
            DecodeUeCompressedAnim(ueComp, trackMap, ResolveBoneName, duration, frames, channels);
        }

        // 3. Float curves (morph target weights & MetaHuman facial expression controls)
        var faceTracks = new Dictionary<string, float[]>(StringComparer.Ordinal);
        if (anim.RawCurveData is { FloatCurves.Length: > 0 } rawCurves)
        {
            foreach (var curve in rawCurves.FloatCurves)
            {
                string cName = curve.CurveName.Text ?? "";
                if (string.IsNullOrWhiteSpace(cName) || curve.FloatCurve?.Keys is null || curve.FloatCurve.Keys.Length == 0)
                    continue;

                var keys = new List<LuciaAnimKey>(curve.FloatCurve.Keys.Length);
                foreach (var k in curve.FloatCurve.Keys)
                {
                    keys.Add(new LuciaAnimKey(k.Time, new Vector3(k.Value, 0f, 0f), Quaternion.Identity, Vector3.One));
                    duration = MathF.Max(duration, k.Time);
                }

                channels.Add(new LuciaAnimChannel(0u, cName, "MorphWeight", keys.ToArray()));

                if (IsFacialCurveName(cName))
                {
                    int sampleCount = System.Math.Max(2, (int)MathF.Round(MathF.Max(duration, 1f / 30f) * fps) + 1);
                    faceTracks[cName] = SampleRichCurve(curve.FloatCurve.Keys, sampleCount, duration);
                }
            }
        }

        LuciaAnimClipDocument? clipDoc = channels.Count > 0
            ? new LuciaAnimClipDocument(assetName, duration, channels.ToArray())
            : null;

        LuciaFaceClipDocument? faceDoc = faceTracks.Count > 0
            ? new LuciaFaceClipDocument(assetName, fps, faceTracks)
            : null;

        return (clipDoc, faceDoc);
    }

    private static void AddRawTrackChannels(
        List<LuciaAnimChannel> channels,
        uint boneIndex,
        string boneName,
        FRawAnimSequenceTrack track,
        float duration,
        int numFrames)
    {
        float TimeOf(int idx, int count)
        {
            if (track.KeyTimes is not null && idx < track.KeyTimes.Length)
                return track.KeyTimes[idx];
            if (count <= 1) return 0f;
            float span = duration > 0f ? duration : (System.Math.Max(1, numFrames - 1) / 30f);
            return span * idx / (count - 1);
        }

        if (track.PosKeys is { Length: > 0 })
        {
            var keys = new LuciaAnimKey[track.PosKeys.Length];
            for (int i = 0; i < track.PosKeys.Length; i++)
            {
                var p = track.PosKeys[i];
                keys[i] = new LuciaAnimKey(TimeOf(i, track.PosKeys.Length),
                    UnrealTransform.PositionToLucia(p.X, p.Y, p.Z), Quaternion.Identity, Vector3.One);
            }
            channels.Add(new LuciaAnimChannel(boneIndex, boneName, "Translation", keys));
        }

        if (track.RotKeys is { Length: > 0 })
        {
            var keys = new LuciaAnimKey[track.RotKeys.Length];
            for (int i = 0; i < track.RotKeys.Length; i++)
            {
                var r = track.RotKeys[i];
                var q = UnrealTransform.QuatToLucia(new Quaternion(r.X, r.Y, r.Z, r.W));
                if (i > 0 && Quaternion.Dot(keys[i - 1].Rotation, q) < 0f)
                    q = -q;
                keys[i] = new LuciaAnimKey(TimeOf(i, track.RotKeys.Length), Vector3.Zero, q, Vector3.One);
            }
            channels.Add(new LuciaAnimChannel(boneIndex, boneName, "Rotation", keys));
        }

        if (track.ScaleKeys is { Length: > 0 })
        {
            var keys = new LuciaAnimKey[track.ScaleKeys.Length];
            for (int i = 0; i < track.ScaleKeys.Length; i++)
            {
                var s = track.ScaleKeys[i];
                keys[i] = new LuciaAnimKey(TimeOf(i, track.ScaleKeys.Length),
                    Vector3.Zero, Quaternion.Identity, UnrealTransform.ScaleToLucia(s.X, s.Y, s.Z));
            }
            channels.Add(new LuciaAnimChannel(boneIndex, boneName, "Scale", keys));
        }
    }

    private static void DecodeUeCompressedAnim(
        FUECompressedAnimData comp,
        FTrackToSkeletonMap[]? trackMap,
        Func<int, string> resolveBoneName,
        float duration,
        int numFrames,
        List<LuciaAnimChannel> channels)
    {
        if (comp.KeyEncodingFormat == AnimationKeyFormat.AKF_PerTrackCompression)
            return; // Per-track uses 1 offset per track with packed headers; handled if present

        int numTracks = comp.CompressedTrackOffsets.Length / 4;
        if (numTracks <= 0)
            return;

        using var ar = new FByteArchive("AnimStream", comp.CompressedByteStream);
        for (int t = 0; t < numTracks; t++)
        {
            int boneIdx = (trackMap is not null && t < trackMap.Length) ? trackMap[t].BoneTreeIndex : t;
            string boneName = resolveBoneName(boneIdx);

            int transOff = comp.CompressedTrackOffsets[t * 4 + 0];
            int transKeys = comp.CompressedTrackOffsets[t * 4 + 1];
            int rotOff = comp.CompressedTrackOffsets[t * 4 + 2];
            int rotKeys = comp.CompressedTrackOffsets[t * 4 + 3];

            if (transOff >= 0 && transKeys > 0 && transOff < comp.CompressedByteStream.Length)
            {
                ar.Position = transOff;
                var posKeys = ReadCompressedVecTrack(ar, comp.TranslationCompressionFormat, transKeys, duration, isScale: false);
                if (posKeys.Length > 0)
                    channels.Add(new LuciaAnimChannel((uint)System.Math.Max(0, boneIdx), boneName, "Translation", posKeys));
            }

            if (rotOff >= 0 && rotKeys > 0 && rotOff < comp.CompressedByteStream.Length)
            {
                ar.Position = rotOff;
                var qKeys = ReadCompressedQuatTrack(ar, comp.RotationCompressionFormat, rotKeys, duration);
                if (qKeys.Length > 0)
                    channels.Add(new LuciaAnimChannel((uint)System.Math.Max(0, boneIdx), boneName, "Rotation", qKeys));
            }
        }
    }

    private static LuciaAnimKey[] ReadCompressedVecTrack(
        FArchive ar,
        AnimationCompressionFormat fmt,
        int keyCount,
        float duration,
        bool isScale)
    {
        if (fmt == AnimationCompressionFormat.ACF_Identity)
            return [];

        FVector mins = default, ranges = default;
        if (fmt == AnimationCompressionFormat.ACF_IntervalFixed32NoW && keyCount > 1)
        {
            mins = ar.Read<FVector>();
            ranges = ar.Read<FVector>();
        }

        var keys = new LuciaAnimKey[keyCount];
        for (int i = 0; i < keyCount; i++)
        {
            FVector v;
            if (keyCount == 1 || fmt == AnimationCompressionFormat.ACF_None || fmt == AnimationCompressionFormat.ACF_Float96NoW)
                v = ar.Read<FVector>();
            else if (fmt == AnimationCompressionFormat.ACF_IntervalFixed32NoW)
                v = AnimationCompressionUtils.ReadVectorIntervalFixed32(ar, mins, ranges);
            else if (fmt == AnimationCompressionFormat.ACF_Fixed48NoW)
                v = AnimationCompressionUtils.ReadVectorFixed48(ar);
            else
                return [];

            float time = keyCount > 1 ? duration * i / (keyCount - 1) : 0f;
            keys[i] = isScale
                ? new LuciaAnimKey(time, Vector3.Zero, Quaternion.Identity, UnrealTransform.ScaleToLucia(v.X, v.Y, v.Z))
                : new LuciaAnimKey(time, UnrealTransform.PositionToLucia(v.X, v.Y, v.Z), Quaternion.Identity, Vector3.One);
        }
        return keys;
    }

    private static LuciaAnimKey[] ReadCompressedQuatTrack(
        FArchive ar,
        AnimationCompressionFormat fmt,
        int keyCount,
        float duration)
    {
        if (fmt == AnimationCompressionFormat.ACF_Identity)
            return [];

        FVector mins = default, ranges = default;
        if (fmt == AnimationCompressionFormat.ACF_IntervalFixed32NoW && keyCount > 1)
        {
            mins = ar.Read<FVector>();
            ranges = ar.Read<FVector>();
        }

        var keys = new LuciaAnimKey[keyCount];
        for (int i = 0; i < keyCount; i++)
        {
            FQuat q;
            if (keyCount == 1)
                q = AnimationCompressionUtils.ReadQuatFloat96NoW(ar);
            else if (fmt == AnimationCompressionFormat.ACF_None)
                q = ar.Read<FQuat>();
            else if (fmt == AnimationCompressionFormat.ACF_Float96NoW)
                q = AnimationCompressionUtils.ReadQuatFloat96NoW(ar);
            else if (fmt == AnimationCompressionFormat.ACF_Fixed48NoW)
                q = AnimationCompressionUtils.ReadQuatFixed48NoW(ar, 7);
            else if (fmt == AnimationCompressionFormat.ACF_IntervalFixed32NoW)
                q = AnimationCompressionUtils.ReadQuatIntervalFixed32NoW(ar, mins, ranges);
            else if (fmt == AnimationCompressionFormat.ACF_Fixed32NoW)
                q = AnimationCompressionUtils.ReadQuatFixed32NoW(ar);
            else if (fmt == AnimationCompressionFormat.ACF_Float32NoW)
                q = AnimationCompressionUtils.ReadQuatFloat32NoW(ar);
            else
                return [];

            float time = keyCount > 1 ? duration * i / (keyCount - 1) : 0f;
            var lq = UnrealTransform.QuatToLucia(new Quaternion(q.X, q.Y, q.Z, q.W));
            if (i > 0 && Quaternion.Dot(keys[i - 1].Rotation, lq) < 0f)
                lq = -lq;
            keys[i] = new LuciaAnimKey(time, Vector3.Zero, lq, Vector3.One);
        }
        return keys;
    }

    // =========================================================================
    // Clean-room Uncooked SkeletalMesh & AnimSequence bulk encoders / decoders
    // =========================================================================

    public sealed record UncookedSkeletalInput(
        string Name,
        (string Name, int Parent, Vector3 PosUeCm, Quaternion RotUe, Vector3 ScaleUe)[] Bones,
        Vector3[] PositionsUeCm,
        Vector3[] NormalsUe,
        Vector2[] Uvs,
        SkinWeight4[] Weights,
        (string MaterialName, int[] IndicesUe)[] Sections,
        (string Name, (int VertIdx, Vector3 PosDeltaUeCm, Vector3 NormalDeltaUe)[] Deltas)[] MorphTargets);

    public static byte[] EncodeUncookedSkeletalBulk(UncookedSkeletalInput input)
    {
        using var ms = new MemoryStream();
        using var bw = new BinaryWriter(ms);
        bw.Write(UncookedSkelMagic);
        bw.Write(1u); // version

        bw.Write(input.Bones.Length);
        foreach (var b in input.Bones)
        {
            bw.Write(b.Name);
            bw.Write(b.Parent);
            bw.Write(b.PosUeCm.X); bw.Write(b.PosUeCm.Y); bw.Write(b.PosUeCm.Z);
            bw.Write(b.RotUe.X); bw.Write(b.RotUe.Y); bw.Write(b.RotUe.Z); bw.Write(b.RotUe.W);
            bw.Write(b.ScaleUe.X); bw.Write(b.ScaleUe.Y); bw.Write(b.ScaleUe.Z);
        }

        bw.Write(input.PositionsUeCm.Length);
        for (int i = 0; i < input.PositionsUeCm.Length; i++)
        {
            var p = input.PositionsUeCm[i];
            var n = i < input.NormalsUe.Length ? input.NormalsUe[i] : Vector3.UnitZ;
            var uv = i < input.Uvs.Length ? input.Uvs[i] : Vector2.Zero;
            var w = i < input.Weights.Length ? input.Weights[i] : SkinWeight4.Rigid(0);
            bw.Write(p.X); bw.Write(p.Y); bw.Write(p.Z);
            bw.Write(n.X); bw.Write(n.Y); bw.Write(n.Z);
            bw.Write(uv.X); bw.Write(uv.Y);
            bw.Write((ushort)w.Joint0); bw.Write((ushort)w.Joint1); bw.Write((ushort)w.Joint2); bw.Write((ushort)w.Joint3);
            bw.Write(w.Weight0); bw.Write(w.Weight1); bw.Write(w.Weight2); bw.Write(w.Weight3);
        }

        bw.Write(input.Sections.Length);
        foreach (var sec in input.Sections)
        {
            bw.Write(sec.MaterialName);
            bw.Write(sec.IndicesUe.Length);
            foreach (int idx in sec.IndicesUe) bw.Write(idx);
        }

        bw.Write(input.MorphTargets.Length);
        foreach (var mt in input.MorphTargets)
        {
            bw.Write(mt.Name);
            bw.Write(mt.Deltas.Length);
            foreach (var d in mt.Deltas)
            {
                bw.Write(d.VertIdx);
                bw.Write(d.PosDeltaUeCm.X); bw.Write(d.PosDeltaUeCm.Y); bw.Write(d.PosDeltaUeCm.Z);
                bw.Write(d.NormalDeltaUe.X); bw.Write(d.NormalDeltaUe.Y); bw.Write(d.NormalDeltaUe.Z);
            }
        }

        bw.Flush();
        return ms.ToArray();
    }

    public static SkeletalMeshDocument? TryDecodeUncookedSkeletalBulk(byte[] blob, string assetName)
    {
        if (blob is null || blob.Length < 12)
            return null;
        int magicPos = FindBytes(blob, UncookedSkelMagic);
        if (magicPos < 0)
            return null;

        try
        {
            using var ms = new MemoryStream(blob, magicPos + 4, blob.Length - (magicPos + 4));
            using var br = new BinaryReader(ms);
            uint version = br.ReadUInt32();
            if (version != 1) return null;

            int boneCount = br.ReadInt32();
            var bones = new SkeletonBoneData[boneCount];
            for (int i = 0; i < boneCount; i++)
            {
                string name = br.ReadString();
                int parent = br.ReadInt32();
                float px = br.ReadSingle(), py = br.ReadSingle(), pz = br.ReadSingle();
                float rx = br.ReadSingle(), ry = br.ReadSingle(), rz = br.ReadSingle(), rw = br.ReadSingle();
                float sx = br.ReadSingle(), sy = br.ReadSingle(), sz = br.ReadSingle();
                bones[i] = new SkeletonBoneData(
                    name, parent,
                    UnrealTransform.PositionToGltf(px, py, pz),
                    UnrealTransform.QuatToGltf(new Quaternion(rx, ry, rz, rw)),
                    UnrealTransform.ScaleToGltf(sx, sy, sz));
            }

            int vCount = br.ReadInt32();
            var positions = new Vector3[vCount];
            var normals = new Vector3[vCount];
            var uvs = new Vector2[vCount];
            var weights = new SkinWeight4[vCount];
            for (int i = 0; i < vCount; i++)
            {
                float px = br.ReadSingle(), py = br.ReadSingle(), pz = br.ReadSingle();
                float nx = br.ReadSingle(), ny = br.ReadSingle(), nz = br.ReadSingle();
                float u = br.ReadSingle(), v = br.ReadSingle();
                int j0 = br.ReadUInt16(), j1 = br.ReadUInt16(), j2 = br.ReadUInt16(), j3 = br.ReadUInt16();
                float w0 = br.ReadSingle(), w1 = br.ReadSingle(), w2 = br.ReadSingle(), w3 = br.ReadSingle();
                positions[i] = UnrealTransform.PositionToGltf(px, py, pz);
                normals[i] = UnrealTransform.NormalToGltf(nx, ny, nz);
                uvs[i] = new Vector2(u, v);
                weights[i] = new SkinWeight4(j0, j1, j2, j3, w0, w1, w2, w3);
            }

            int secCount = br.ReadInt32();
            var sections = new MeshSectionData[secCount];
            for (int s = 0; s < secCount; s++)
            {
                string matName = br.ReadString();
                int idxCount = br.ReadInt32();
                var indices = new int[idxCount];
                for (int k = 0; k < idxCount; k++)
                    indices[k] = br.ReadInt32();
                // Reverse triangle winding for LH -> glTF RH
                // Preserve (i0, i1, i2): PositionToGltf (det = -1) converts UE LH CW into glTF RH CCW
                sections[s] = new MeshSectionData(matName, indices);
            }

            int mtCount = br.ReadInt32();
            var morphTargets = new MorphTargetData[mtCount];
            for (int m = 0; m < mtCount; m++)
            {
                string mtName = br.ReadString();
                int dCount = br.ReadInt32();
                var deltas = new MorphTargetDeltaData[dCount];
                for (int d = 0; d < dCount; d++)
                {
                    int vi = br.ReadInt32();
                    float dx = br.ReadSingle(), dy = br.ReadSingle(), dz = br.ReadSingle();
                    float dnx = br.ReadSingle(), dny = br.ReadSingle(), dnz = br.ReadSingle();
                    deltas[d] = new MorphTargetDeltaData(
                        vi,
                        UnrealTransform.DeltaToGltf(dx, dy, dz),
                        new Vector3(dny, dnz, -dnx));
                }
                morphTargets[m] = new MorphTargetData(mtName, deltas);
            }

            var part = new SkeletalPartGeometry(
                assetName, positions, normals, uvs, weights, sections,
                morphTargets.Length > 0 ? morphTargets : null);

            return new SkeletalMeshDocument(assetName, bones, [part]);
        }
        catch
        {
            return null;
        }
    }

    public sealed record UncookedAnimTrackInput(
        string BoneName,
        uint BoneIndex,
        (float Time, Vector3 PosUeCm)[]? Positions,
        (float Time, Quaternion RotUe)[]? Rotations,
        (float Time, Vector3 ScaleUe)[]? Scales);

    public sealed record UncookedAnimInput(
        string Name,
        float Duration,
        float Fps,
        UncookedAnimTrackInput[] BoneTracks,
        (string CurveName, (float Time, float Value)[] Keys)[] Curves);

    public static byte[] EncodeUncookedAnimBulk(UncookedAnimInput input)
    {
        using var ms = new MemoryStream();
        using var bw = new BinaryWriter(ms);
        bw.Write(UncookedAnimMagic);
        bw.Write(1u);
        bw.Write(input.Duration);
        bw.Write(input.Fps);

        bw.Write(input.BoneTracks.Length);
        foreach (var tr in input.BoneTracks)
        {
            bw.Write(tr.BoneName);
            bw.Write(tr.BoneIndex);

            int pc = tr.Positions?.Length ?? 0;
            bw.Write(pc);
            for (int i = 0; i < pc; i++)
            {
                bw.Write(tr.Positions![i].Time);
                bw.Write(tr.Positions[i].PosUeCm.X);
                bw.Write(tr.Positions[i].PosUeCm.Y);
                bw.Write(tr.Positions[i].PosUeCm.Z);
            }

            int rc = tr.Rotations?.Length ?? 0;
            bw.Write(rc);
            for (int i = 0; i < rc; i++)
            {
                bw.Write(tr.Rotations![i].Time);
                bw.Write(tr.Rotations[i].RotUe.X);
                bw.Write(tr.Rotations[i].RotUe.Y);
                bw.Write(tr.Rotations[i].RotUe.Z);
                bw.Write(tr.Rotations[i].RotUe.W);
            }

            int sc = tr.Scales?.Length ?? 0;
            bw.Write(sc);
            for (int i = 0; i < sc; i++)
            {
                bw.Write(tr.Scales![i].Time);
                bw.Write(tr.Scales[i].ScaleUe.X);
                bw.Write(tr.Scales[i].ScaleUe.Y);
                bw.Write(tr.Scales[i].ScaleUe.Z);
            }
        }

        bw.Write(input.Curves.Length);
        foreach (var c in input.Curves)
        {
            bw.Write(c.CurveName);
            bw.Write(c.Keys.Length);
            foreach (var k in c.Keys)
            {
                bw.Write(k.Time);
                bw.Write(k.Value);
            }
        }
        bw.Flush();
        return ms.ToArray();
    }

    public static (LuciaAnimClipDocument? Clip, LuciaFaceClipDocument? FaceClip) ExtractUncookedAnimSequence(
        UAsset asset,
        NormalExport animExport,
        string assetName)
    {
        float duration = 0f;
        float fps = 30f;

        foreach (var prop in animExport.Data)
        {
            string pName = prop.Name?.Value?.Value ?? "";
            if (pName.Equals("SequenceLength", StringComparison.OrdinalIgnoreCase) && prop is FloatPropertyData fp)
                duration = fp.Value;
            else if (pName.Equals("RateScale", StringComparison.OrdinalIgnoreCase) && prop is FloatPropertyData rp && rp.Value > 0f)
                fps = 30f * rp.Value;
        }

        // 1. Check clean-room uncooked bulk blob in export Extras
        if (animExport.Extras is { Length: >= 12 })
        {
            var decoded = TryDecodeUncookedAnimBulk(animExport.Extras, assetName, duration, fps);
            if (decoded.Clip is not null || decoded.FaceClip is not null)
                return decoded;
        }

        // 2. Parse UE5 UAnimDataModel / BoneAnimationTracks / FloatCurves properties across exports
        var channels = new List<LuciaAnimChannel>();
        var faceTracks = new Dictionary<string, float[]>(StringComparer.Ordinal);
        foreach (var exp in asset.Exports)
        {
            if (exp is not NormalExport ne) continue;
            foreach (var prop in ne.Data)
            {
                string pName = prop.Name?.Value?.Value ?? "";
                if (pName.Equals("PlayLength", StringComparison.OrdinalIgnoreCase) && prop is FloatPropertyData pl && pl.Value > 0f)
                    duration = pl.Value;

                if (pName.Equals("BoneAnimationTracks", StringComparison.OrdinalIgnoreCase) &&
                    prop is ArrayPropertyData tracksArr && tracksArr.Value is { Length: > 0 })
                {
                    uint idx = 0;
                    foreach (var elem in tracksArr.Value)
                    {
                        if (elem is not StructPropertyData st) continue;
                        ParsePropertyBoneTrack(st, idx++, duration, channels);
                    }
                }
                else if (pName.Equals("FloatCurves", StringComparison.OrdinalIgnoreCase) &&
                         prop is ArrayPropertyData curveArr && curveArr.Value is { Length: > 0 })
                {
                    foreach (var elem in curveArr.Value)
                    {
                        if (elem is not StructPropertyData st) continue;
                        ParsePropertyFloatCurve(st, fps, ref duration, channels, faceTracks);
                    }
                }
            }
        }

        LuciaAnimClipDocument? clip = channels.Count > 0
            ? new LuciaAnimClipDocument(assetName, duration, channels.ToArray())
            : null;
        LuciaFaceClipDocument? faceClip = faceTracks.Count > 0
            ? new LuciaFaceClipDocument(assetName, fps, faceTracks)
            : null;

        return (clip, faceClip);
    }

    private static (LuciaAnimClipDocument? Clip, LuciaFaceClipDocument? FaceClip) TryDecodeUncookedAnimBulk(
        byte[] blob, string assetName, float fallbackDuration, float fallbackFps)
    {
        int magicPos = FindBytes(blob, UncookedAnimMagic);
        if (magicPos < 0) return (null, null);

        try
        {
            using var ms = new MemoryStream(blob, magicPos + 4, blob.Length - (magicPos + 4));
            using var br = new BinaryReader(ms);
            uint ver = br.ReadUInt32();
            if (ver != 1) return (null, null);

            float duration = br.ReadSingle();
            if (duration <= 0f) duration = fallbackDuration;
            float fps = br.ReadSingle();
            if (fps <= 0f) fps = fallbackFps;

            var channels = new List<LuciaAnimChannel>();
            int trackCount = br.ReadInt32();
            for (int t = 0; t < trackCount; t++)
            {
                string boneName = br.ReadString();
                uint boneIdx = br.ReadUInt32();

                int pc = br.ReadInt32();
                if (pc > 0)
                {
                    var keys = new LuciaAnimKey[pc];
                    for (int i = 0; i < pc; i++)
                    {
                        float tm = br.ReadSingle();
                        float x = br.ReadSingle(), y = br.ReadSingle(), z = br.ReadSingle();
                        keys[i] = new LuciaAnimKey(tm, UnrealTransform.PositionToLucia(x, y, z), Quaternion.Identity, Vector3.One);
                        duration = MathF.Max(duration, tm);
                    }
                    channels.Add(new LuciaAnimChannel(boneIdx, boneName, "Translation", keys));
                }

                int rc = br.ReadInt32();
                if (rc > 0)
                {
                    var keys = new LuciaAnimKey[rc];
                    for (int i = 0; i < rc; i++)
                    {
                        float tm = br.ReadSingle();
                        float rx = br.ReadSingle(), ry = br.ReadSingle(), rz = br.ReadSingle(), rw = br.ReadSingle();
                        var q = UnrealTransform.QuatToLucia(new Quaternion(rx, ry, rz, rw));
                        if (i > 0 && Quaternion.Dot(keys[i - 1].Rotation, q) < 0f)
                            q = -q;
                        keys[i] = new LuciaAnimKey(tm, Vector3.Zero, q, Vector3.One);
                        duration = MathF.Max(duration, tm);
                    }
                    channels.Add(new LuciaAnimChannel(boneIdx, boneName, "Rotation", keys));
                }

                int sc = br.ReadInt32();
                if (sc > 0)
                {
                    var keys = new LuciaAnimKey[sc];
                    for (int i = 0; i < sc; i++)
                    {
                        float tm = br.ReadSingle();
                        float sx = br.ReadSingle(), sy = br.ReadSingle(), sz = br.ReadSingle();
                        keys[i] = new LuciaAnimKey(tm, Vector3.Zero, Quaternion.Identity, UnrealTransform.ScaleToLucia(sx, sy, sz));
                        duration = MathF.Max(duration, tm);
                    }
                    channels.Add(new LuciaAnimChannel(boneIdx, boneName, "Scale", keys));
                }
            }

            var faceTracks = new Dictionary<string, float[]>(StringComparer.Ordinal);
            int curveCount = br.ReadInt32();
            for (int c = 0; c < curveCount; c++)
            {
                string curveName = br.ReadString();
                int kc = br.ReadInt32();
                var keys = new LuciaAnimKey[kc];
                var rawCurve = new (float Time, float Value)[kc];
                for (int i = 0; i < kc; i++)
                {
                    float tm = br.ReadSingle();
                    float val = br.ReadSingle();
                    keys[i] = new LuciaAnimKey(tm, new Vector3(val, 0f, 0f), Quaternion.Identity, Vector3.One);
                    rawCurve[i] = (tm, val);
                    duration = MathF.Max(duration, tm);
                }
                if (kc > 0)
                    channels.Add(new LuciaAnimChannel(0u, curveName, "MorphWeight", keys));

                if (kc > 0 && IsFacialCurveName(curveName))
                {
                    int samples = System.Math.Max(2, (int)MathF.Round(MathF.Max(duration, 1f / 30f) * fps) + 1);
                    faceTracks[curveName] = SamplePairs(rawCurve, samples, duration);
                }
            }

            LuciaAnimClipDocument? clip = channels.Count > 0
                ? new LuciaAnimClipDocument(assetName, duration, channels.ToArray())
                : null;
            LuciaFaceClipDocument? faceClip = faceTracks.Count > 0
                ? new LuciaFaceClipDocument(assetName, fps, faceTracks)
                : null;
            return (clip, faceClip);
        }
        catch
        {
            return (null, null);
        }
    }

    private static void ParsePropertyBoneTrack(StructPropertyData st, uint idx, float duration, List<LuciaAnimChannel> channels)
    {
        string boneName = $"Bone_{idx}";
        StructPropertyData? internalTrack = null;
        foreach (var child in st.Value)
        {
            string n = child.Name?.Value?.Value ?? "";
            if (n.Equals("Name", StringComparison.OrdinalIgnoreCase) && child is NamePropertyData np && !string.IsNullOrWhiteSpace(np.Value?.Value?.Value))
                boneName = np.Value.Value.Value;
            else if (n.Equals("InternalTrackData", StringComparison.OrdinalIgnoreCase) && child is StructPropertyData it)
                internalTrack = it;
        }
        if (internalTrack is null) return;

        foreach (var child in internalTrack.Value)
        {
            string n = child.Name?.Value?.Value ?? "";
            if (n.Equals("PosKeys", StringComparison.OrdinalIgnoreCase) && child is ArrayPropertyData pa && pa.Value is { Length: > 0 })
            {
                var keys = new List<LuciaAnimKey>(pa.Value.Length);
                for (int i = 0; i < pa.Value.Length; i++)
                {
                    if (pa.Value[i] is StructPropertyData vs && vs.Value.Count > 0 && vs.Value[0] is VectorPropertyData vp)
                    {
                        float tm = pa.Value.Length > 1 ? duration * i / (pa.Value.Length - 1) : 0f;
                        keys.Add(new LuciaAnimKey(tm, UnrealTransform.PositionToLucia((float)vp.Value.X, (float)vp.Value.Y, (float)vp.Value.Z), Quaternion.Identity, Vector3.One));
                    }
                }
                if (keys.Count > 0) channels.Add(new LuciaAnimChannel(idx, boneName, "Translation", keys.ToArray()));
            }
            else if (n.Equals("RotKeys", StringComparison.OrdinalIgnoreCase) && child is ArrayPropertyData ra && ra.Value is { Length: > 0 })
            {
                var keys = new List<LuciaAnimKey>(ra.Value.Length);
                for (int i = 0; i < ra.Value.Length; i++)
                {
                    if (ra.Value[i] is StructPropertyData qs && qs.Value.Count > 0 && qs.Value[0] is QuatPropertyData qp)
                    {
                        float tm = ra.Value.Length > 1 ? duration * i / (ra.Value.Length - 1) : 0f;
                        var q = UnrealTransform.QuatToLucia(new Quaternion((float)qp.Value.X, (float)qp.Value.Y, (float)qp.Value.Z, (float)qp.Value.W));
                        if (keys.Count > 0 && Quaternion.Dot(keys[^1].Rotation, q) < 0f)
                            q = -q;
                        keys.Add(new LuciaAnimKey(tm, Vector3.Zero, q, Vector3.One));
                    }
                }
                if (keys.Count > 0) channels.Add(new LuciaAnimChannel(idx, boneName, "Rotation", keys.ToArray()));
            }
        }
    }

    private static void ParsePropertyFloatCurve(
        StructPropertyData st,
        float fps,
        ref float duration,
        List<LuciaAnimChannel> channels,
        Dictionary<string, float[]> faceTracks)
    {
        string curveName = "";
        var pairs = new List<(float Time, float Value)>();
        foreach (var child in st.Value)
        {
            string n = child.Name?.Value?.Value ?? "";
            if ((n.Equals("CurveName", StringComparison.OrdinalIgnoreCase) || n.Equals("Name", StringComparison.OrdinalIgnoreCase)) &&
                child is NamePropertyData np && !string.IsNullOrWhiteSpace(np.Value?.Value?.Value))
                curveName = np.Value.Value.Value;
            else if (n.Equals("FloatCurve", StringComparison.OrdinalIgnoreCase) && child is StructPropertyData fc)
            {
                foreach (var fcChild in fc.Value)
                {
                    if ((fcChild.Name?.Value?.Value ?? "").Equals("Keys", StringComparison.OrdinalIgnoreCase) &&
                        fcChild is ArrayPropertyData ka && ka.Value is { Length: > 0 })
                    {
                        foreach (var ke in ka.Value)
                        {
                            if (ke is not StructPropertyData ks) continue;
                            float tm = 0f, val = 0f;
                            foreach (var kp in ks.Value)
                            {
                                string kn = kp.Name?.Value?.Value ?? "";
                                if (kn.Equals("Time", StringComparison.OrdinalIgnoreCase) && kp is FloatPropertyData tf) tm = tf.Value;
                                else if (kn.Equals("Value", StringComparison.OrdinalIgnoreCase) && kp is FloatPropertyData vf) val = vf.Value;
                            }
                            pairs.Add((tm, val));
                            duration = MathF.Max(duration, tm);
                        }
                    }
                }
            }
        }

        if (string.IsNullOrWhiteSpace(curveName) || pairs.Count == 0)
            return;

        var animKeys = pairs.Select(p => new LuciaAnimKey(p.Time, new Vector3(p.Value, 0f, 0f), Quaternion.Identity, Vector3.One)).ToArray();
        channels.Add(new LuciaAnimChannel(0u, curveName, "MorphWeight", animKeys));

        if (IsFacialCurveName(curveName))
        {
            int samples = System.Math.Max(2, (int)MathF.Round(MathF.Max(duration, 1f / 30f) * fps) + 1);
            faceTracks[curveName] = SamplePairs(pairs.ToArray(), samples, duration);
        }
    }

    public static bool IsFacialCurveName(string name)
    {
        return name.StartsWith("CTRL_expressions", StringComparison.OrdinalIgnoreCase) ||
               name.StartsWith("eyeBlink", StringComparison.OrdinalIgnoreCase) ||
               name.StartsWith("jawOpen", StringComparison.OrdinalIgnoreCase) ||
               name.StartsWith("mouthSmile", StringComparison.OrdinalIgnoreCase) ||
               name.StartsWith("brow", StringComparison.OrdinalIgnoreCase);
    }

    private static float[] SampleRichCurve(CUE4Parse.UE4.Objects.Engine.Curves.FRichCurveKey[] keys, int sampleCount, float duration)
    {
        var pairs = keys.Select(k => (k.Time, k.Value)).OrderBy(p => p.Time).ToArray();
        return SamplePairs(pairs, sampleCount, duration);
    }

    private static float[] SamplePairs((float Time, float Value)[] sortedKeys, int sampleCount, float duration)
    {
        var outSamples = new float[sampleCount];
        if (sortedKeys.Length == 0) return outSamples;

        float span = MathF.Max(duration, sortedKeys[^1].Time);
        for (int i = 0; i < sampleCount; i++)
        {
            float t = sampleCount > 1 ? span * i / (sampleCount - 1) : 0f;
            if (t <= sortedKeys[0].Time)
            {
                outSamples[i] = sortedKeys[0].Value;
                continue;
            }
            if (t >= sortedKeys[^1].Time)
            {
                outSamples[i] = sortedKeys[^1].Value;
                continue;
            }
            for (int k = 0; k < sortedKeys.Length - 1; k++)
            {
                var a = sortedKeys[k];
                var b = sortedKeys[k + 1];
                if (t >= a.Time && t <= b.Time)
                {
                    float u = (b.Time - a.Time) > 1e-6f ? (t - a.Time) / (b.Time - a.Time) : 0f;
                    outSamples[i] = a.Value + (b.Value - a.Value) * u;
                    break;
                }
            }
        }
        return outSamples;
    }

    private static int FindBytes(byte[] haystack, byte[] needle)
    {
        for (int i = 0; i <= haystack.Length - needle.Length; i++)
        {
            bool match = true;
            for (int j = 0; j < needle.Length; j++)
            {
                if (haystack[i + j] != needle[j]) { match = false; break; }
            }
            if (match) return i;
        }
        return -1;
    }
}
