using System.Numerics;
using System.Text;
using GameEngine.UnrealConverter.Emitters;
using GameEngine.UnrealConverter.Math;

namespace GameEngine.UnrealConverter.Parsers;

/// <summary>
/// Clean-room binary decoder for uncooked Unreal Engine static mesh payloads:
///   1) UE4 FRawMesh serialized bulk data (FRawMeshBulkData::Serialize)
///   2) Clean-room compact Lucia/UE5 FMeshDescription / indexed triangle block fallback
/// Produces glTF 2.0 RH meter geometry with CCW winding ready for GltfEmitter.
/// </summary>
public static class UncookedBulkMeshDecoder
{
    /// <summary>
    /// Attempts to decode an uncooked UE4 FRawMesh binary payload (little-endian).
    /// Layout per public Unreal Engine FRawMesh serialization:
    ///   int32 RawMeshVersion (0 or 1)
    ///   int32 RawMeshLicenseeVersion
    ///   TArray&lt;int32&gt; FaceMaterialIndices
    ///   TArray&lt;uint32&gt; FaceSmoothingMasks
    ///   TArray&lt;FVector3f&gt; VertexPositions (3 * float32)
    ///   TArray&lt;uint32&gt; WedgeIndices
    ///   TArray&lt;FVector3f&gt; WedgeTangentX
    ///   TArray&lt;FVector3f&gt; WedgeTangentY
    ///   TArray&lt;FVector3f&gt; WedgeTangentZ (normals)
    ///   TArray&lt;FVector2f&gt; WedgeTexCoords[8] (8 arrays)
    ///   TArray&lt;FColor&gt; WedgeColors
    /// </summary>
    public static StaticMeshGeometry? TryDecodeFRawMesh(
        string meshName,
        ReadOnlySpan<byte> bytes,
        IReadOnlyList<string> materialSlotNames)
    {
        if (bytes.Length < 48)
            return null;

        try
        {
            using var ms = new MemoryStream(bytes.ToArray(), writable: false);
            using var br = new BinaryReader(ms, Encoding.UTF8, leaveOpen: false);

            int version = br.ReadInt32();
            int licensee = br.ReadInt32();
            if (version < 0 || version > 4 || licensee < 0 || licensee > 100)
                return null;

            int[] faceMatIndices = ReadInt32Array(br, 2_000_000);
            _ = ReadUInt32Array(br, 2_000_000); // FaceSmoothingMasks
            Vector3[] positionsUe = ReadVec3fArray(br, 5_000_000);
            uint[] wedgeIndices = ReadUInt32Array(br, 15_000_000);

            if (positionsUe.Length == 0 || wedgeIndices.Length < 3 || wedgeIndices.Length % 3 != 0)
                return null;

            Vector3[] tangentX = ReadVec3fArray(br, 15_000_000);
            _ = ReadVec3fArray(br, 15_000_000); // tangentY
            Vector3[] tangentZ = ReadVec3fArray(br, 15_000_000); // normals

            Vector2[] uv0 = [];
            Vector2[] uv1 = [];
            for (int ch = 0; ch < 8; ch++)
            {
                var uvs = ReadVec2fArray(br, 15_000_000);
                if (ch == 0)
                    uv0 = uvs;
                else if (ch == 1)
                    uv1 = uvs;
            }

            int wedgeCount = wedgeIndices.Length;
            var outPos = new Vector3[wedgeCount];
            var outNrm = new Vector3[wedgeCount];
            var outUv = new Vector2[wedgeCount];
            var outUv1 = uv1.Length > 0 ? new Vector2[wedgeCount] : null;
            var outTan = tangentX.Length == wedgeCount ? new Vector4[wedgeCount] : null;

            for (int w = 0; w < wedgeCount; w++)
            {
                uint vi = wedgeIndices[w];
                var p = vi < (uint)positionsUe.Length ? positionsUe[vi] : Vector3.Zero;
                outPos[w] = UnrealTransform.PositionToGltf(p.X, p.Y, p.Z);

                if (w < tangentZ.Length && tangentZ[w].LengthSquared() > 1e-8f)
                    outNrm[w] = UnrealTransform.NormalToGltf(tangentZ[w].X, tangentZ[w].Y, tangentZ[w].Z);
                else
                    outNrm[w] = Vector3.UnitY;

                if (w < uv0.Length)
                    outUv[w] = uv0[w];
                if (outUv1 is not null && w < uv1.Length)
                    outUv1[w] = uv1[w];

                if (outTan is not null)
                    outTan[w] = UnrealTransform.TangentToGltf(tangentX[w].X, tangentX[w].Y, tangentX[w].Z, 1f);
            }

            // Compute flat face normals if source omitted WedgeTangentZ
            int triCount = wedgeCount / 3;
            bool needNormals = tangentZ.Length != wedgeCount;
            var sectionsByMat = new Dictionary<int, List<int>>();
            for (int t = 0; t < triCount; t++)
            {
                int i0 = t * 3;
                int i1 = t * 3 + 1;
                int i2 = t * 3 + 2;

                // Preserve (i0, i1, i2): PositionToGltf reflection (det = -1) turns UE LH CW into glTF RH CCW
                if (needNormals)
                {
                    var e1 = outPos[i1] - outPos[i0];
                    var e2 = outPos[i2] - outPos[i0];
                    var fn = Vector3.Cross(e1, e2);
                    fn = fn.LengthSquared() > 1e-12f ? Vector3.Normalize(fn) : Vector3.UnitY;
                    outNrm[i0] = outNrm[i1] = outNrm[i2] = fn;
                }

                int matIdx = t < faceMatIndices.Length ? faceMatIndices[t] : 0;
                if (!sectionsByMat.TryGetValue(matIdx, out var list))
                {
                    list = [];
                    sectionsByMat[matIdx] = list;
                }
                list.Add(i0);
                list.Add(i1);
                list.Add(i2);
            }

            var sections = sectionsByMat
                .OrderBy(kv => kv.Key)
                .Select(kv => new MeshSectionData(
                    kv.Key >= 0 && kv.Key < materialSlotNames.Count
                        ? materialSlotNames[kv.Key]
                        : $"Material_{kv.Key}",
                    kv.Value.ToArray()))
                .ToArray();

            return new StaticMeshGeometry(meshName, outPos, outNrm, outUv, sections, outTan, Uvs1: outUv1);
        }
        catch
        {
            return null;
        }
    }

    /// <summary>
    /// Scans an uncooked .uasset binary blob for an embedded FRawMesh signature block
    /// (used when UAssetAPI keeps bulk mesh payload inside ExtraData / RawBulkData).
    /// </summary>
    public static StaticMeshGeometry? TryScanForFRawMesh(
        string meshName,
        ReadOnlySpan<byte> extraBytes,
        IReadOnlyList<string> materialSlotNames)
    {
        // Fast direct try at offset 0 first
        var direct = TryDecodeFRawMesh(meshName, extraBytes, materialSlotNames);
        if (direct is not null)
            return direct;

        // Scan 4-byte aligned offsets for plausible FRawMesh headers (version 0 or 1, licensee 0)
        int limit = extraBytes.Length - 48;
        for (int off = 4; off <= limit; off += 4)
        {
            int ver = BitConverter.ToInt32(extraBytes.Slice(off, 4));
            int lic = BitConverter.ToInt32(extraBytes.Slice(off + 4, 4));
            if ((ver == 0 || ver == 1) && lic == 0)
            {
                int faceCount = BitConverter.ToInt32(extraBytes.Slice(off + 8, 4));
                if (faceCount is >= 1 and <= 1_000_000)
                {
                    var decoded = TryDecodeFRawMesh(meshName, extraBytes[off..], materialSlotNames);
                    if (decoded is not null && decoded.PositionsGltf.Length >= 3)
                        return decoded;
                }
            }
        }
        return null;
    }

    /// <summary>
    /// Encodes a clean UE4 FRawMesh binary block (used by synthetic uncooked test fixtures).
    /// </summary>
    public static byte[] EncodeFRawMesh(
        Vector3[] positionsUeCm,
        uint[] wedgeIndices,
        int[] faceMaterialIndices,
        Vector3[]? wedgeNormalsUe = null,
        Vector2[]? wedgeUvs = null,
        Vector2[]? wedgeUvs1 = null)
    {
        using var ms = new MemoryStream();
        using var bw = new BinaryWriter(ms, Encoding.UTF8, leaveOpen: true);

        bw.Write(1); // RawMeshVersion
        bw.Write(0); // RawMeshLicenseeVersion

        bw.Write(faceMaterialIndices.Length);
        foreach (int m in faceMaterialIndices) bw.Write(m);

        bw.Write(faceMaterialIndices.Length); // FaceSmoothingMasks
        for (int i = 0; i < faceMaterialIndices.Length; i++) bw.Write(1u);

        bw.Write(positionsUeCm.Length);
        foreach (var p in positionsUeCm) { bw.Write(p.X); bw.Write(p.Y); bw.Write(p.Z); }

        bw.Write(wedgeIndices.Length);
        foreach (uint wi in wedgeIndices) bw.Write(wi);

        bw.Write(0); // WedgeTangentX
        bw.Write(0); // WedgeTangentY

        if (wedgeNormalsUe is not null)
        {
            bw.Write(wedgeNormalsUe.Length);
            foreach (var n in wedgeNormalsUe) { bw.Write(n.X); bw.Write(n.Y); bw.Write(n.Z); }
        }
        else
        {
            bw.Write(0);
        }

        for (int ch = 0; ch < 8; ch++)
        {
            if (ch == 0 && wedgeUvs is not null)
            {
                bw.Write(wedgeUvs.Length);
                foreach (var uv in wedgeUvs) { bw.Write(uv.X); bw.Write(uv.Y); }
            }
            else if (ch == 1 && wedgeUvs1 is not null)
            {
                bw.Write(wedgeUvs1.Length);
                foreach (var uv in wedgeUvs1) { bw.Write(uv.X); bw.Write(uv.Y); }
            }
            else
            {
                bw.Write(0);
            }
        }

        bw.Write(0); // WedgeColors
        return ms.ToArray();
    }

    private static int[] ReadInt32Array(BinaryReader br, int maxLen)
    {
        int n = br.ReadInt32();
        if (n < 0 || n > maxLen || br.BaseStream.Position + (long)n * 4 > br.BaseStream.Length)
            throw new InvalidDataException("Invalid int32 array length.");
        var arr = new int[n];
        for (int i = 0; i < n; i++) arr[i] = br.ReadInt32();
        return arr;
    }

    private static uint[] ReadUInt32Array(BinaryReader br, int maxLen)
    {
        int n = br.ReadInt32();
        if (n < 0 || n > maxLen || br.BaseStream.Position + (long)n * 4 > br.BaseStream.Length)
            throw new InvalidDataException("Invalid uint32 array length.");
        var arr = new uint[n];
        for (int i = 0; i < n; i++) arr[i] = br.ReadUInt32();
        return arr;
    }

    private static Vector3[] ReadVec3fArray(BinaryReader br, int maxLen)
    {
        int n = br.ReadInt32();
        if (n < 0 || n > maxLen || br.BaseStream.Position + (long)n * 12 > br.BaseStream.Length)
            throw new InvalidDataException("Invalid Vector3 array length.");
        var arr = new Vector3[n];
        for (int i = 0; i < n; i++)
            arr[i] = new Vector3(br.ReadSingle(), br.ReadSingle(), br.ReadSingle());
        return arr;
    }

    private static Vector2[] ReadVec2fArray(BinaryReader br, int maxLen)
    {
        int n = br.ReadInt32();
        if (n < 0 || n > maxLen || br.BaseStream.Position + (long)n * 8 > br.BaseStream.Length)
            throw new InvalidDataException("Invalid Vector2 array length.");
        var arr = new Vector2[n];
        for (int i = 0; i < n; i++)
            arr[i] = new Vector2(br.ReadSingle(), br.ReadSingle());
        return arr;
    }
}
