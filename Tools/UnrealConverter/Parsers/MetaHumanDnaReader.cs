using System.Buffers.Binary;
using System.Numerics;
using System.Text;
using CUE4Parse.UE4.Assets.Exports.Rig;

namespace GameEngine.UnrealConverter.Parsers;

public sealed record DnaMeshData(
    string Name,
    Vector3[] Positions,
    Vector3[] Normals,
    Vector2[] Uvs,
    int[] TriangleIndices,
    (int[] JointIndices, float[] Weights)[] SkinWeights,
    (string ChannelName, (int VertexIndex, Vector3 Delta)[] Deltas)[] BlendShapeTargets);

public sealed record MetaHumanDnaData(
    string Name,
    ushort Generation,
    ushort Version,
    string Archetype,
    string Gender,
    ushort Age,
    bool ZUp,
    bool Meters,
    string[] JointNames,
    int[] JointParents,
    Vector3[] NeutralJointTranslations,
    Vector3[] NeutralJointRotationsDeg,
    string[] GuiControlNames,
    string[] RawControlNames,
    string[] BlendShapeChannelNames,
    DnaMeshData[] Meshes,
    byte[]? RawDnaBytes = null);

/// <summary>
/// Clean-room RigLogic DNA binary reader/writer (DNA v2.x big-endian section format)
/// plus Apache-2.0 CUE4Parse UDNAAsset adapter. Zero GPL or proprietary dependencies.
/// </summary>
public static class MetaHumanDnaReader
{
    public static bool IsDnaSignature(ReadOnlySpan<byte> bytes) =>
        bytes.Length >= 3 && bytes[0] == (byte)'D' && bytes[1] == (byte)'N' && bytes[2] == (byte)'A';

    public static MetaHumanDnaData? FromCue4ParseDnaAsset(UDNAAsset dnaAsset, string fallbackName)
    {
        byte[]? rawBytes = null;
        try
        {
            rawBytes = dnaAsset.DNAData?.Value;
        }
        catch { }

        if (dnaAsset.Sections is null || dnaAsset.Sections.Count == 0)
        {
            if (rawBytes is { Length: > 32 } && IsDnaSignature(rawBytes))
                return ReadBinary(rawBytes, fallbackName);
            return null;
        }

        dnaAsset.Sections.TryGetValue("descriptor", out var descObj);
        dnaAsset.Sections.TryGetValue("definition", out var defObj);
        dnaAsset.Sections.TryGetValue("geometry", out var geomObj);

        var desc = descObj as RawDescriptor;
        var def = defObj as RawDefinition;
        var geom = geomObj as RawGeometry;

        if (def is null || geom is null || geom.Meshes is null || geom.Meshes.Length == 0)
        {
            if (rawBytes is { Length: > 32 } && IsDnaSignature(rawBytes))
                return ReadBinary(rawBytes, fallbackName);
            return null;
        }

        string name = !string.IsNullOrWhiteSpace(desc?.Name) ? desc.Name : fallbackName;
        bool zUp = desc is not null && desc.CoordinateSystem.ZAxis is 0 or 1 or 4 or 5 && desc.CoordinateSystem.YAxis is 4 or 5;
        bool meters = desc is not null && (byte)desc.TranslationUnit == 1;

        int jointCount = def.JointNames?.Length ?? 0;
        var jointNames = def.JointNames ?? [];
        var jointParents = new int[jointCount];
        for (int i = 0; i < jointCount; i++)
        {
            int p = (def.JointHierarchy is not null && i < def.JointHierarchy.Length) ? def.JointHierarchy[i] : i;
            jointParents[i] = p == i ? -1 : p;
        }

        var jointTrans = ToVectors(def.NeutralJointTranslations, jointCount);
        var jointRots = ToVectors(def.NeutralJointRotations, jointCount);
        var bsChannelNames = def.BlendShapeChannelNames ?? [];

        var meshes = new List<DnaMeshData>(geom.Meshes.Length);
        for (int m = 0; m < geom.Meshes.Length; m++)
        {
            var rm = geom.Meshes[m];
            string meshName = (def.MeshNames is not null && m < def.MeshNames.Length && !string.IsNullOrWhiteSpace(def.MeshNames[m]))
                ? def.MeshNames[m]
                : $"Mesh_{m}";
            var converted = ConvertCue4ParseRawMesh(rm, meshName, bsChannelNames);
            if (converted is not null)
                meshes.Add(converted);
        }

        if (meshes.Count == 0)
            return null;

        return new MetaHumanDnaData(
            name,
            dnaAsset.Version.Generation,
            dnaAsset.Version.Version,
            desc?.Archetype.ToString() ?? "Other",
            desc?.Gender.ToString() ?? "Other",
            desc?.Age ?? 25,
            zUp,
            meters,
            jointNames,
            jointParents,
            jointTrans,
            jointRots,
            def.GuiControlNames ?? [],
            def.RawControlNames ?? [],
            bsChannelNames,
            meshes.ToArray(),
            rawBytes);
    }

    private static DnaMeshData? ConvertCue4ParseRawMesh(RawMesh rm, string meshName, string[] bsChannelNames)
    {
        var rawPos = ToVectors(rm.Positions, rm.Positions?.XS?.Length ?? 0);
        if (rawPos.Length == 0 || rm.Faces is null || rm.Faces.Length == 0)
            return null;

        var rawNrm = ToVectors(rm.Normals, rm.Normals?.XS?.Length ?? 0);
        int uvCount = rm.TextureCoordinates?.Us?.Length ?? 0;
        var rawUvs = new Vector2[uvCount];
        for (int i = 0; i < uvCount; i++)
            rawUvs[i] = new Vector2(rm.TextureCoordinates!.Us[i], 1f - rm.TextureCoordinates.Vs[i]);

        // Build unified vertex list indexed by layout entry (or directly by position index if layouts absent)
        int layoutCount = rm.Layouts?.Positions?.Length ?? 0;
        bool useLayouts = layoutCount > 0;
        int outVertCount = useLayouts ? layoutCount : rawPos.Length;

        var outPos = new Vector3[outVertCount];
        var outNrm = new Vector3[outVertCount];
        var outUv = new Vector2[outVertCount];
        var posToOutVerts = new Dictionary<int, List<int>>();
        var outSkin = new (int[], float[])[outVertCount];

        for (int i = 0; i < outVertCount; i++)
        {
            int pi = useLayouts ? (int)rm.Layouts!.Positions[i] : i;
            int ni = (useLayouts && rm.Layouts!.Normals is not null && i < rm.Layouts.Normals.Length) ? (int)rm.Layouts.Normals[i] : pi;
            int ti = (useLayouts && rm.Layouts!.TextureCoordinates is not null && i < rm.Layouts.TextureCoordinates.Length) ? (int)rm.Layouts.TextureCoordinates[i] : pi;

            outPos[i] = pi < rawPos.Length ? rawPos[pi] : Vector3.Zero;
            outNrm[i] = ni < rawNrm.Length ? rawNrm[ni] : Vector3.UnitY;
            outUv[i] = ti < rawUvs.Length ? rawUvs[ti] : Vector2.Zero;

            if (!posToOutVerts.TryGetValue(pi, out var bucket))
            {
                bucket = [];
                posToOutVerts[pi] = bucket;
            }
            bucket.Add(i);

            if (rm.SkinWeights is not null && pi < rm.SkinWeights.Length)
            {
                var sw = rm.SkinWeights[pi];
                var jArr = sw.JointIndices is not null ? sw.JointIndices.Select(x => (int)x).ToArray() : [0];
                var wArr = sw.Weights is not null ? sw.Weights.ToArray() : [1f];
                outSkin[i] = (jArr, wArr);
            }
            else
            {
                outSkin[i] = ([0], [1f]);
            }
        }

        // Fan-triangulate faces (triangles and quads/n-gons)
        var tris = new List<int>(rm.Faces.Length * 3);
        foreach (var f in rm.Faces)
        {
            if (f.LayoutIndices is null || f.LayoutIndices.Length < 3) continue;
            int i0 = (int)f.LayoutIndices[0];
            for (int k = 1; k + 1 < f.LayoutIndices.Length; k++)
            {
                tris.Add(i0);
                tris.Add((int)f.LayoutIndices[k]);
                tris.Add((int)f.LayoutIndices[k + 1]);
            }
        }

        // Expand blendshape deltas from position indices to layout vertices
        var targets = new List<(string, (int, Vector3)[])>();
        if (rm.BlendShapeTargets is not null)
        {
            foreach (var bst in rm.BlendShapeTargets)
            {
                string chName = bst.BlendShapeChannelIndex < bsChannelNames.Length
                    ? bsChannelNames[bst.BlendShapeChannelIndex]
                    : $"BlendShape_{bst.BlendShapeChannelIndex}";
                var dVecs = ToVectors(bst.Deltas, bst.Deltas?.XS?.Length ?? 0);
                var vIdx = bst.VertexIndices ?? [];
                int n = System.Math.Min(dVecs.Length, vIdx.Length);
                var expanded = new List<(int, Vector3)>(n);
                for (int k = 0; k < n; k++)
                {
                    if (posToOutVerts.TryGetValue((int)vIdx[k], out var verts))
                    {
                        foreach (int ov in verts)
                            expanded.Add((ov, dVecs[k]));
                    }
                }
                if (expanded.Count > 0)
                    targets.Add((chName, expanded.ToArray()));
            }
        }

        return new DnaMeshData(meshName, outPos, outNrm, outUv, tris.ToArray(), outSkin, targets.ToArray());
    }

    private static Vector3[] ToVectors(RawVector3Vector? vec, int count)
    {
        if (vec?.XS is null || vec.YS is null || vec.ZS is null || count <= 0)
            return [];
        int n = System.Math.Min(count, System.Math.Min(vec.XS.Length, System.Math.Min(vec.YS.Length, vec.ZS.Length)));
        var arr = new Vector3[n];
        for (int i = 0; i < n; i++)
            arr[i] = new Vector3(vec.XS[i], vec.YS[i], vec.ZS[i]);
        return arr;
    }

    // =========================================================================
    // Clean-room Standalone Binary RigLogic DNA (.dna) Reader & Writer
    // =========================================================================

    /// <summary>
    /// Reads a standalone binary RigLogic DNA v2.x file ("DNA" signature, big-endian sections).
    /// Supports Descriptor, Definition, and Geometry sections cleanly without external codecs.
    /// </summary>
    public static MetaHumanDnaData? ReadBinary(byte[] bytes, string fallbackName = "MetaHuman")
    {
        if (bytes is null || bytes.Length < 40 || !IsDnaSignature(bytes))
            return null;

        try
        {
            int pos = 3;
            ushort generation = ReadU16BE(bytes, ref pos);
            ushort version = ReadU16BE(bytes, ref pos);

            // Section lookup table (8 x uint32 big-endian offsets)
            uint offDescriptor = ReadU32BE(bytes, ref pos);
            uint offDefinition = ReadU32BE(bytes, ref pos);
            _ = ReadU32BE(bytes, ref pos); // behavior
            _ = ReadU32BE(bytes, ref pos); // controls
            _ = ReadU32BE(bytes, ref pos); // joints
            _ = ReadU32BE(bytes, ref pos); // blendShapeChannels
            _ = ReadU32BE(bytes, ref pos); // animatedMaps
            uint offGeometry = ReadU32BE(bytes, ref pos);

            // 1. Descriptor
            string name = fallbackName;
            string archetype = "Other";
            string gender = "Other";
            ushort age = 25;
            bool zUp = false;
            bool meters = false;

            if (offDescriptor > 0 && offDescriptor < bytes.Length)
            {
                int dp = (int)offDescriptor;
                string dn = ReadStringBE(bytes, ref dp);
                if (!string.IsNullOrWhiteSpace(dn)) name = dn;
                ushort archId = ReadU16BE(bytes, ref dp);
                ushort genId = ReadU16BE(bytes, ref dp);
                age = ReadU16BE(bytes, ref dp);
                archetype = archId switch { 0 => "Asian", 1 => "Black", 2 => "Caucasian", 3 => "Hispanic", 4 => "Alien", _ => "Other" };
                gender = genId switch { 0 => "Male", 1 => "Female", _ => "Other" };

                uint metaCount = ReadU32BE(bytes, ref dp);
                for (uint i = 0; i < metaCount && dp < bytes.Length; i++)
                {
                    _ = ReadStringBE(bytes, ref dp);
                    _ = ReadStringBE(bytes, ref dp);
                }

                ushort transUnit = ReadU16BE(bytes, ref dp);
                _ = ReadU16BE(bytes, ref dp); // rotUnit
                ushort xAxis = ReadU16BE(bytes, ref dp);
                ushort yAxis = ReadU16BE(bytes, ref dp);
                ushort zAxis = ReadU16BE(bytes, ref dp);
                meters = transUnit == 1;
                zUp = (zAxis == 2 || zAxis == 3) || (yAxis == 4 || yAxis == 5);
                _ = xAxis;
            }

            // 2. Definition
            string[] guiControls = [];
            string[] rawControls = [];
            string[] jointNames = [];
            string[] bsChannelNames = [];
            string[] meshNames = [];
            int[] jointParents = [];
            Vector3[] jointTrans = [];
            Vector3[] jointRots = [];

            if (offDefinition > 0 && offDefinition < bytes.Length)
            {
                int dfp = (int)offDefinition;
                // Skip 4 LODMapping blocks (joints, blendshapes, animatedMaps, meshes)
                SkipLodMappingBE(bytes, ref dfp);
                SkipLodMappingBE(bytes, ref dfp);
                SkipLodMappingBE(bytes, ref dfp);
                SkipLodMappingBE(bytes, ref dfp);

                guiControls = ReadStringArrayBE(bytes, ref dfp);
                rawControls = ReadStringArrayBE(bytes, ref dfp);
                jointNames = ReadStringArrayBE(bytes, ref dfp);
                bsChannelNames = ReadStringArrayBE(bytes, ref dfp);
                _ = ReadStringArrayBE(bytes, ref dfp); // animatedMapNames
                meshNames = ReadStringArrayBE(bytes, ref dfp);

                // SurjectiveMapping (from[], to[])
                _ = ReadU16ArrayBE(bytes, ref dfp);
                _ = ReadU16ArrayBE(bytes, ref dfp);

                ushort[] hierarchy = ReadU16ArrayBE(bytes, ref dfp);
                jointParents = new int[jointNames.Length];
                for (int i = 0; i < jointNames.Length; i++)
                {
                    int p = i < hierarchy.Length ? hierarchy[i] : i;
                    jointParents[i] = p == i ? -1 : p;
                }

                jointTrans = ReadVector3SoABE(bytes, ref dfp);
                jointRots = ReadVector3SoABE(bytes, ref dfp);
            }

            // 3. Geometry
            var meshes = new List<DnaMeshData>();
            if (offGeometry > 0 && offGeometry < bytes.Length)
            {
                int gp = (int)offGeometry;
                uint meshCount = ReadU32BE(bytes, ref gp);
                for (uint m = 0; m < meshCount && gp < bytes.Length; m++)
                {
                    var rawPos = ReadVector3SoABE(bytes, ref gp);
                    var rawUv = ReadUvSoABE(bytes, ref gp);
                    var rawNrm = ReadVector3SoABE(bytes, ref gp);

                    uint[] layPos = ReadU32ArrayBE(bytes, ref gp);
                    uint[] layUv = ReadU32ArrayBE(bytes, ref gp);
                    uint[] layNrm = ReadU32ArrayBE(bytes, ref gp);

                    uint faceCount = ReadU32BE(bytes, ref gp);
                    var faces = new uint[faceCount][];
                    for (uint f = 0; f < faceCount; f++)
                        faces[f] = ReadU32ArrayBE(bytes, ref gp);

                    _ = ReadU16BE(bytes, ref gp); // maxInfluencePerVertex
                    uint swCount = ReadU32BE(bytes, ref gp);
                    var swList = new (int[] Joints, float[] Weights)[swCount];
                    for (uint s = 0; s < swCount; s++)
                    {
                        float[] w = ReadF32ArrayBE(bytes, ref gp);
                        ushort[] j = ReadU16ArrayBE(bytes, ref gp);
                        swList[s] = (j.Select(x => (int)x).ToArray(), w);
                    }

                    uint bsCount = ReadU32BE(bytes, ref gp);
                    var bsRaw = new (ushort ChannelIdx, Vector3[] Deltas, uint[] VertIndices)[bsCount];
                    for (uint b = 0; b < bsCount; b++)
                    {
                        var d = ReadVector3SoABE(bytes, ref gp);
                        uint[] vi = ReadU32ArrayBE(bytes, ref gp);
                        ushort chIdx = ReadU16BE(bytes, ref gp);
                        bsRaw[b] = (chIdx, d, vi);
                    }

                    bool useLayouts = layPos.Length > 0;
                    int outCount = useLayouts ? layPos.Length : rawPos.Length;
                    var outPos = new Vector3[outCount];
                    var outNrm = new Vector3[outCount];
                    var outUv = new Vector2[outCount];
                    var outSkin = new (int[], float[])[outCount];
                    var posToOut = new Dictionary<int, List<int>>();

                    for (int i = 0; i < outCount; i++)
                    {
                        int pi = useLayouts ? (int)layPos[i] : i;
                        int ni = useLayouts && i < layNrm.Length ? (int)layNrm[i] : pi;
                        int ti = useLayouts && i < layUv.Length ? (int)layUv[i] : pi;
                        outPos[i] = pi < rawPos.Length ? rawPos[pi] : Vector3.Zero;
                        outNrm[i] = ni < rawNrm.Length ? rawNrm[ni] : Vector3.UnitY;
                        outUv[i] = ti < rawUv.Length ? new Vector2(rawUv[ti].X, 1f - rawUv[ti].Y) : Vector2.Zero;
                        outSkin[i] = pi < swList.Length ? swList[pi] : ([0], [1f]);
                        if (!posToOut.TryGetValue(pi, out var bucket)) { bucket = []; posToOut[pi] = bucket; }
                        bucket.Add(i);
                    }

                    var tris = new List<int>((int)faceCount * 3);
                    foreach (var f in faces)
                    {
                        if (f.Length < 3) continue;
                        int i0 = (int)f[0];
                        for (int k = 1; k + 1 < f.Length; k++)
                        {
                            tris.Add(i0);
                            tris.Add((int)f[k]);
                            tris.Add((int)f[k + 1]);
                        }
                    }

                    var targets = new List<(string, (int, Vector3)[])>();
                    foreach (var bs in bsRaw)
                    {
                        string chName = bs.ChannelIdx < bsChannelNames.Length
                            ? bsChannelNames[bs.ChannelIdx]
                            : $"BlendShape_{bs.ChannelIdx}";
                        int n = System.Math.Min(bs.Deltas.Length, bs.VertIndices.Length);
                        var expanded = new List<(int, Vector3)>(n);
                        for (int k = 0; k < n; k++)
                        {
                            if (posToOut.TryGetValue((int)bs.VertIndices[k], out var bucket))
                                foreach (int ov in bucket)
                                    expanded.Add((ov, bs.Deltas[k]));
                        }
                        if (expanded.Count > 0)
                            targets.Add((chName, expanded.ToArray()));
                    }

                    string meshName = m < meshNames.Length && !string.IsNullOrWhiteSpace(meshNames[m])
                        ? meshNames[m]
                        : $"Mesh_{m}";
                    meshes.Add(new DnaMeshData(meshName, outPos, outNrm, outUv, tris.ToArray(), outSkin, targets.ToArray()));
                }
            }

            if (meshes.Count == 0)
                return null;

            return new MetaHumanDnaData(
                name, generation, version, archetype, gender, age, zUp, meters,
                jointNames, jointParents, jointTrans, jointRots,
                guiControls, rawControls, bsChannelNames,
                meshes.ToArray(), bytes);
        }
        catch
        {
            return null;
        }
    }

    /// <summary>
    /// Clean-room binary RigLogic DNA v2.1 writer (for synthetic unit test fixtures and round-trip checks).
    /// </summary>
    public static byte[] WriteBinary(MetaHumanDnaData data)
    {
        var buf = new List<byte>(4096);
        // Header: "DNA" + gen + ver + 8 section offsets (patched below)
        buf.Add((byte)'D'); buf.Add((byte)'N'); buf.Add((byte)'A');
        WriteU16BE(buf, data.Generation == 0 ? (ushort)2 : data.Generation);
        WriteU16BE(buf, data.Version == 0 ? (ushort)1 : data.Version);
        int tablePos = buf.Count;
        for (int i = 0; i < 8; i++) WriteU32BE(buf, 0);

        // Descriptor
        uint offDesc = (uint)buf.Count;
        WriteStringBE(buf, data.Name);
        WriteU16BE(buf, 2); // archetype
        WriteU16BE(buf, data.Gender.Equals("Female", StringComparison.OrdinalIgnoreCase) ? (ushort)1 : (ushort)0);
        WriteU16BE(buf, data.Age);
        WriteU32BE(buf, 0); // metadata count
        WriteU16BE(buf, data.Meters ? (ushort)1 : (ushort)0);
        WriteU16BE(buf, 0); // degrees
        WriteU16BE(buf, 0); // +X
        WriteU16BE(buf, data.ZUp ? (ushort)4 : (ushort)2); // YAxis
        WriteU16BE(buf, data.ZUp ? (ushort)2 : (ushort)4); // ZAxis
        WriteU16BE(buf, 1); // LODCount
        WriteU16BE(buf, 0); // MaxLOD
        WriteStringBE(buf, "Standard");
        WriteStringBE(buf, "LuciaSynthetic");

        // Definition
        uint offDef = (uint)buf.Count;
        for (int i = 0; i < 4; i++) WriteEmptyLodMappingBE(buf);
        WriteStringArrayBE(buf, data.GuiControlNames);
        WriteStringArrayBE(buf, data.RawControlNames);
        WriteStringArrayBE(buf, data.JointNames);
        WriteStringArrayBE(buf, data.BlendShapeChannelNames);
        WriteStringArrayBE(buf, []);
        WriteStringArrayBE(buf, data.Meshes.Select(m => m.Name).ToArray());
        WriteU16ArrayBE(buf, []);
        WriteU16ArrayBE(buf, []);
        var hier = new ushort[data.JointNames.Length];
        for (int i = 0; i < hier.Length; i++)
            hier[i] = (i < data.JointParents.Length && data.JointParents[i] >= 0) ? (ushort)data.JointParents[i] : (ushort)i;
        WriteU16ArrayBE(buf, hier);
        WriteVector3SoABE(buf, data.NeutralJointTranslations);
        WriteVector3SoABE(buf, data.NeutralJointRotationsDeg);

        // Geometry
        uint offGeom = (uint)buf.Count;
        WriteU32BE(buf, (uint)data.Meshes.Length);
        foreach (var mesh in data.Meshes)
        {
            WriteVector3SoABE(buf, mesh.Positions);
            WriteUvSoABE(buf, mesh.Uvs.Select(u => new Vector2(u.X, 1f - u.Y)).ToArray());
            WriteVector3SoABE(buf, mesh.Normals);
            uint[] seq = Enumerable.Range(0, mesh.Positions.Length).Select(x => (uint)x).ToArray();
            WriteU32ArrayBE(buf, seq);
            WriteU32ArrayBE(buf, seq);
            WriteU32ArrayBE(buf, seq);

            int triCount = mesh.TriangleIndices.Length / 3;
            WriteU32BE(buf, (uint)triCount);
            for (int t = 0; t < triCount; t++)
            {
                WriteU32ArrayBE(buf, [
                    (uint)mesh.TriangleIndices[t * 3 + 0],
                    (uint)mesh.TriangleIndices[t * 3 + 1],
                    (uint)mesh.TriangleIndices[t * 3 + 2]
                ]);
            }

            WriteU16BE(buf, 4);
            WriteU32BE(buf, (uint)mesh.SkinWeights.Length);
            foreach (var sw in mesh.SkinWeights)
            {
                WriteF32ArrayBE(buf, sw.Weights);
                WriteU16ArrayBE(buf, sw.JointIndices.Select(x => (ushort)x).ToArray());
            }

            WriteU32BE(buf, (uint)mesh.BlendShapeTargets.Length);
            foreach (var bs in mesh.BlendShapeTargets)
            {
                int chIdx = Array.FindIndex(data.BlendShapeChannelNames, x => x.Equals(bs.ChannelName, StringComparison.OrdinalIgnoreCase));
                if (chIdx < 0) chIdx = 0;
                WriteVector3SoABE(buf, bs.Deltas.Select(d => d.Delta).ToArray());
                WriteU32ArrayBE(buf, bs.Deltas.Select(d => (uint)d.VertexIndex).ToArray());
                WriteU16BE(buf, (ushort)chIdx);
            }
        }

        byte[] result = buf.ToArray();
        BinaryPrimitives.WriteUInt32BigEndian(result.AsSpan(tablePos + 0, 4), offDesc);
        BinaryPrimitives.WriteUInt32BigEndian(result.AsSpan(tablePos + 4, 4), offDef);
        BinaryPrimitives.WriteUInt32BigEndian(result.AsSpan(tablePos + 28, 4), offGeom);
        return result;
    }

    // ---- Big-endian binary primitives ----
    private static ushort ReadU16BE(byte[] b, ref int p) { ushort v = BinaryPrimitives.ReadUInt16BigEndian(b.AsSpan(p, 2)); p += 2; return v; }
    private static uint ReadU32BE(byte[] b, ref int p) { uint v = BinaryPrimitives.ReadUInt32BigEndian(b.AsSpan(p, 4)); p += 4; return v; }
    private static float ReadF32BE(byte[] b, ref int p) { float v = BinaryPrimitives.ReadSingleBigEndian(b.AsSpan(p, 4)); p += 4; return v; }
    private static string ReadStringBE(byte[] b, ref int p) { uint len = ReadU32BE(b, ref p); string s = Encoding.UTF8.GetString(b, p, (int)len); p += (int)len; return s; }
    private static string[] ReadStringArrayBE(byte[] b, ref int p) { uint c = ReadU32BE(b, ref p); var a = new string[c]; for (uint i = 0; i < c; i++) a[i] = ReadStringBE(b, ref p); return a; }
    private static ushort[] ReadU16ArrayBE(byte[] b, ref int p) { uint c = ReadU32BE(b, ref p); var a = new ushort[c]; for (uint i = 0; i < c; i++) a[i] = ReadU16BE(b, ref p); return a; }
    private static uint[] ReadU32ArrayBE(byte[] b, ref int p) { uint c = ReadU32BE(b, ref p); var a = new uint[c]; for (uint i = 0; i < c; i++) a[i] = ReadU32BE(b, ref p); return a; }
    private static float[] ReadF32ArrayBE(byte[] b, ref int p) { uint c = ReadU32BE(b, ref p); var a = new float[c]; for (uint i = 0; i < c; i++) a[i] = ReadF32BE(b, ref p); return a; }

    private static Vector3[] ReadVector3SoABE(byte[] b, ref int p)
    {
        float[] xs = ReadF32ArrayBE(b, ref p);
        float[] ys = ReadF32ArrayBE(b, ref p);
        float[] zs = ReadF32ArrayBE(b, ref p);
        int n = System.Math.Min(xs.Length, System.Math.Min(ys.Length, zs.Length));
        var arr = new Vector3[n];
        for (int i = 0; i < n; i++) arr[i] = new Vector3(xs[i], ys[i], zs[i]);
        return arr;
    }

    private static Vector2[] ReadUvSoABE(byte[] b, ref int p)
    {
        float[] us = ReadF32ArrayBE(b, ref p);
        float[] vs = ReadF32ArrayBE(b, ref p);
        int n = System.Math.Min(us.Length, vs.Length);
        var arr = new Vector2[n];
        for (int i = 0; i < n; i++) arr[i] = new Vector2(us[i], vs[i]);
        return arr;
    }

    private static void SkipLodMappingBE(byte[] b, ref int p)
    {
        _ = ReadU16ArrayBE(b, ref p); // lods
        uint rowCount = ReadU32BE(b, ref p);
        for (uint i = 0; i < rowCount; i++)
            _ = ReadU16ArrayBE(b, ref p);
    }

    private static void WriteU16BE(List<byte> b, ushort v) { Span<byte> tmp = stackalloc byte[2]; BinaryPrimitives.WriteUInt16BigEndian(tmp, v); b.AddRange(tmp); }
    private static void WriteU32BE(List<byte> b, uint v) { Span<byte> tmp = stackalloc byte[4]; BinaryPrimitives.WriteUInt32BigEndian(tmp, v); b.AddRange(tmp); }
    private static void WriteF32BE(List<byte> b, float v) { Span<byte> tmp = stackalloc byte[4]; BinaryPrimitives.WriteSingleBigEndian(tmp, v); b.AddRange(tmp); }
    private static void WriteStringBE(List<byte> b, string s) { byte[] utf = Encoding.UTF8.GetBytes(s ?? ""); WriteU32BE(b, (uint)utf.Length); b.AddRange(utf); }
    private static void WriteStringArrayBE(List<byte> b, string[] a) { WriteU32BE(b, (uint)a.Length); foreach (var s in a) WriteStringBE(b, s); }
    private static void WriteU16ArrayBE(List<byte> b, ushort[] a) { WriteU32BE(b, (uint)a.Length); foreach (var v in a) WriteU16BE(b, v); }
    private static void WriteU32ArrayBE(List<byte> b, uint[] a) { WriteU32BE(b, (uint)a.Length); foreach (var v in a) WriteU32BE(b, v); }
    private static void WriteF32ArrayBE(List<byte> b, float[] a) { WriteU32BE(b, (uint)a.Length); foreach (var v in a) WriteF32BE(b, v); }

    private static void WriteVector3SoABE(List<byte> b, Vector3[] a)
    {
        WriteU32BE(b, (uint)a.Length); foreach (var v in a) WriteF32BE(b, v.X);
        WriteU32BE(b, (uint)a.Length); foreach (var v in a) WriteF32BE(b, v.Y);
        WriteU32BE(b, (uint)a.Length); foreach (var v in a) WriteF32BE(b, v.Z);
    }

    private static void WriteUvSoABE(List<byte> b, Vector2[] a)
    {
        WriteU32BE(b, (uint)a.Length); foreach (var v in a) WriteF32BE(b, v.X);
        WriteU32BE(b, (uint)a.Length); foreach (var v in a) WriteF32BE(b, v.Y);
    }

    private static void WriteEmptyLodMappingBE(List<byte> b)
    {
        WriteU16ArrayBE(b, [0]);
        WriteU32BE(b, 0);
    }
}
