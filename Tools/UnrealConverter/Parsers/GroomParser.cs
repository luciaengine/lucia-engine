using System.Buffers.Binary;
using System.Numerics;
using CUE4Parse.UE4.Assets.Exports.HairStrands;
using GameEngine.UnrealConverter.Emitters;
using GameEngine.UnrealConverter.Math;
using UAssetAPI;
using UAssetAPI.ExportTypes;
using UAssetAPI.PropertyTypes.Objects;
using UAssetAPI.PropertyTypes.Structs;

namespace GameEngine.UnrealConverter.Parsers;

/// <summary>
/// Clean-room decoder for Unreal Engine UGroomAsset hair strands from both:
///   1. Cooked CUE4Parse UGroomAsset (FHairStrandsBulkData: raw float positions &amp; UE5 quantized transcoded positions)
///   2. Uncooked UAssetAPI GroomAsset exports (property-encoded curve point arrays and clean-room bulk strand blobs)
/// Converts strands into Lucia Humanoid Editor Y-up centimeter coordinates for StrandGroom.
/// </summary>
public static class GroomParser
{
    /// <summary>
    /// Clean-room magic header used in uncooked/synthetic groom bulk payloads:
    /// "LGRM" (4 bytes) + uint32 version (1) + uint32 strandCount +
    /// repeated { uint16 pointCount, float32[3] ueCm * pointCount }.
    /// </summary>
    public static readonly byte[] UncookedBulkMagic = [(byte)'L', (byte)'G', (byte)'R', (byte)'M'];

    public static List<GroomStrandGroup> ExtractCookedGroom(UGroomAsset groom, string assetName)
    {
        var results = new List<GroomStrandGroup>();
        if (groom.HairGroupsPlatformData is null || groom.HairGroupsPlatformData.Length == 0)
            return results;

        for (int g = 0; g < groom.HairGroupsPlatformData.Length; g++)
        {
            var group = groom.HairGroupsPlatformData[g];
            string groupName = groom.HairGroupsPlatformData.Length == 1 ? assetName : $"{assetName}_Group{g}";
            float hairWidth = 0.01f;
            if (groom.HairGroupsRendering is not null && g < groom.HairGroupsRendering.Length)
            {
                var ren = groom.HairGroupsRendering[g];
                if (ren.GeometrySettings is not null && ren.GeometrySettings.HairWidth > 1e-5f)
                    hairWidth = ren.GeometrySettings.HairWidth;
                string slotName = ren.MaterialSlotName.Text ?? "";
                if (!string.IsNullOrWhiteSpace(slotName))
                    groupName = $"{assetName}_{slotName}";
            }

            var strands = DecodeBulkData(group.Strands?.BulkData);
            if (strands.Count == 0)
                strands = DecodeBulkData(group.Guides?.BulkData);

            if (strands.Count > 0)
            {
                results.Add(new GroomStrandGroup(
                    groupName,
                    LuciaGroomEmitter.ClassifyRole(groupName),
                    strands.ToArray(),
                    hairWidth));
            }
        }
        return results;
    }

    private static List<Vector3[]> DecodeBulkData(FHairStrandsBulkData? bulk)
    {
        var strands = new List<Vector3[]>();
        if (bulk is null || bulk.Header is null || bulk.Data is null)
            return strands;

        uint curveCount = bulk.Header.CurveCount;
        uint pointCount = bulk.Header.PointCount;
        if (curveCount == 0 || pointCount < 2)
            return strands;

        // 1. Decode point positions (raw float3/float4 or quantized uint16x4 transcoded)
        Vector3[]? points = null;
        byte[]? rawPos = bulk.Data?.Positions?.Data;
        if (rawPos is { Length: > 0 })
        {
            points = DecodeRawPositions(rawPos, (int)pointCount);
        }

        if (points is null)
        {
            byte[]? transcoded = bulk.Data?.TranscodedPositions?.Data;
            if (transcoded is { Length: > 0 })
            {
                var min = bulk.Header.BoundingBox.Min;
                var max = bulk.Header.BoundingBox.Max;
                points = DecodeTranscodedPositions(
                    transcoded,
                    (int)pointCount,
                    new Vector3(min.X, min.Y, min.Z),
                    new Vector3(max.X, max.Y, max.Z));
            }
        }

        if (points is null || points.Length < 2)
            return strands;

        // 2. Partition points into individual strands using Curves buffer or CurveToPointCount
        byte[]? curvesBuf = bulk.Data?.Curves?.Data;
        if (curvesBuf is { Length: >= 8 } && curvesBuf.Length >= curveCount * 8)
        {
            // UE5 FHairStrandsCurveFormat: pairs of (uint32 PointOffset, uint32 PointCount)
            for (uint c = 0; c < curveCount; c++)
            {
                int off = (int)(c * 8);
                uint pOff = BinaryPrimitives.ReadUInt32LittleEndian(curvesBuf.AsSpan(off, 4));
                uint pCnt = BinaryPrimitives.ReadUInt32LittleEndian(curvesBuf.AsSpan(off + 4, 4));
                if (pCnt >= 2 && pOff + pCnt <= (uint)points.Length)
                {
                    var s = new Vector3[pCnt];
                    Array.Copy(points, (int)pOff, s, 0, (int)pCnt);
                    strands.Add(s);
                }
            }
        }
        else if (bulk.Header.CurveToPointCount is { Length: > 0 } counts)
        {
            int cursor = 0;
            for (int c = 0; c < counts.Length && cursor < points.Length; c++)
            {
                int pCnt = (int)counts[c];
                if (pCnt >= 2 && cursor + pCnt <= points.Length)
                {
                    var s = new Vector3[pCnt];
                    Array.Copy(points, cursor, s, 0, pCnt);
                    strands.Add(s);
                }
                cursor += System.Math.Max(0, pCnt);
            }
        }
        else
        {
            // Uniform fallback using AvgPointPerCurve
            int perCurve = (int)System.Math.Max(2u, bulk.Header.AvgPointPerCurve > 0 ? bulk.Header.AvgPointPerCurve : (pointCount / curveCount));
            for (int cursor = 0; cursor + perCurve <= points.Length; cursor += perCurve)
            {
                var s = new Vector3[perCurve];
                Array.Copy(points, cursor, s, 0, perCurve);
                strands.Add(s);
            }
        }

        return strands;
    }

    private static Vector3[]? DecodeRawPositions(byte[] bytes, int pointCount)
    {
        int stride = bytes.Length >= pointCount * 16 ? 16 : (bytes.Length >= pointCount * 12 ? 12 : 0);
        if (stride == 0)
            return null;

        var pts = new Vector3[pointCount];
        for (int i = 0; i < pointCount; i++)
        {
            int off = i * stride;
            float x = BinaryPrimitives.ReadSingleLittleEndian(bytes.AsSpan(off, 4));
            float y = BinaryPrimitives.ReadSingleLittleEndian(bytes.AsSpan(off + 4, 4));
            float z = BinaryPrimitives.ReadSingleLittleEndian(bytes.AsSpan(off + 8, 4));
            pts[i] = UnrealTransform.PositionToHumanoidCm(x, y, z);
        }
        return pts;
    }

    /// <summary>
    /// Decodes UE5 FHairStrandsPositionFormat quantized 16-bit normalized positions
    /// (4 x uint16 per point = 8 bytes, xyz normalized to [0..65535] within BoundingBox).
    /// </summary>
    private static Vector3[]? DecodeTranscodedPositions(byte[] bytes, int pointCount, Vector3 bbMin, Vector3 bbMax)
    {
        if (bytes.Length < pointCount * 8)
            return null;

        Vector3 extent = bbMax - bbMin;
        if (extent.LengthSquared() < 1e-6f)
            extent = Vector3.One;

        var pts = new Vector3[pointCount];
        const float inv65535 = 1.0f / 65535.0f;
        for (int i = 0; i < pointCount; i++)
        {
            int off = i * 8;
            float qx = BinaryPrimitives.ReadUInt16LittleEndian(bytes.AsSpan(off, 2)) * inv65535;
            float qy = BinaryPrimitives.ReadUInt16LittleEndian(bytes.AsSpan(off + 2, 2)) * inv65535;
            float qz = BinaryPrimitives.ReadUInt16LittleEndian(bytes.AsSpan(off + 4, 2)) * inv65535;
            Vector3 ueCm = bbMin + new Vector3(qx * extent.X, qy * extent.Y, qz * extent.Z);
            pts[i] = UnrealTransform.PositionToHumanoidCm(ueCm.X, ueCm.Y, ueCm.Z);
        }
        return pts;
    }

    /// <summary>
    /// Clean-room encoder for uncooked/synthetic groom bulk blobs (paired with TryDecodeUncookedBulk).
    /// Input points are in Unreal LH centimeters.
    /// </summary>
    public static byte[] EncodeUncookedBulk(IReadOnlyList<Vector3[]> strandsUeCm)
    {
        using var ms = new MemoryStream();
        using var bw = new BinaryWriter(ms);
        bw.Write(UncookedBulkMagic);
        bw.Write(1u); // version
        bw.Write((uint)strandsUeCm.Count);
        foreach (var s in strandsUeCm)
        {
            bw.Write((ushort)s.Length);
            foreach (var p in s)
            {
                bw.Write(p.X);
                bw.Write(p.Y);
                bw.Write(p.Z);
            }
        }
        bw.Flush();
        return ms.ToArray();
    }

    public static bool TryDecodeUncookedBulk(byte[] blob, out List<Vector3[]> strandsHumanoidCm)
    {
        strandsHumanoidCm = [];
        if (blob is null || blob.Length < 12)
            return false;

        int magicPos = FindBytes(blob, UncookedBulkMagic);
        if (magicPos < 0 || magicPos + 12 > blob.Length)
            return false;

        int off = magicPos + 4;
        uint version = BinaryPrimitives.ReadUInt32LittleEndian(blob.AsSpan(off, 4));
        off += 4;
        if (version != 1)
            return false;
        uint strandCount = BinaryPrimitives.ReadUInt32LittleEndian(blob.AsSpan(off, 4));
        off += 4;

        for (uint s = 0; s < strandCount && off + 2 <= blob.Length; s++)
        {
            ushort ptCount = BinaryPrimitives.ReadUInt16LittleEndian(blob.AsSpan(off, 2));
            off += 2;
            if (ptCount < 2 || off + ptCount * 12 > blob.Length)
                break;
            var pts = new Vector3[ptCount];
            for (int p = 0; p < ptCount; p++)
            {
                float x = BinaryPrimitives.ReadSingleLittleEndian(blob.AsSpan(off, 4));
                float y = BinaryPrimitives.ReadSingleLittleEndian(blob.AsSpan(off + 4, 4));
                float z = BinaryPrimitives.ReadSingleLittleEndian(blob.AsSpan(off + 8, 4));
                off += 12;
                pts[p] = UnrealTransform.PositionToHumanoidCm(x, y, z);
            }
            strandsHumanoidCm.Add(pts);
        }
        return strandsHumanoidCm.Count > 0;
    }

    /// <summary>
    /// Extracts strand groups from an uncooked UAssetAPI GroomAsset export (reads property-encoded
    /// strand point arrays, HairGroupsInfo/HairGroupsRendering metadata, and clean-room bulk payloads).
    /// </summary>
    public static List<GroomStrandGroup> ExtractUncookedGroom(UAsset asset, NormalExport groomExport, string assetName)
    {
        var results = new List<GroomStrandGroup>();
        float hairWidth = 0.01f;
        string groupName = assetName;

        // Inspect optional HairGroupsRendering / HairGroupsInfo properties
        foreach (var prop in groomExport.Data)
        {
            string pName = prop.Name?.Value?.Value ?? "";
            if (pName.Equals("HairWidth", StringComparison.OrdinalIgnoreCase) && prop is FloatPropertyData fp && fp.Value > 0f)
                hairWidth = fp.Value;
            else if (pName.Equals("GroupName", StringComparison.OrdinalIgnoreCase) && prop is StrPropertyData sp && !string.IsNullOrWhiteSpace(sp.Value?.Value))
                groupName = sp.Value.Value;
            else if (pName.Equals("GroupName", StringComparison.OrdinalIgnoreCase) && prop is NamePropertyData np && !string.IsNullOrWhiteSpace(np.Value?.Value?.Value))
                groupName = np.Value.Value.Value;
        }

        // 1. Try clean-room bulk payload in export Extras
        if (groomExport.Extras is { Length: >= 12 } &&
            TryDecodeUncookedBulk(groomExport.Extras, out var bulkStrands))
        {
            results.Add(new GroomStrandGroup(
                groupName,
                LuciaGroomEmitter.ClassifyRole(groupName),
                bulkStrands.ToArray(),
                hairWidth));
            return results;
        }

        // 2. Try property-encoded strands: ArrayProperty "Strands" or "HairGroups" containing Vector arrays
        var propStrands = new List<Vector3[]>();
        foreach (var prop in groomExport.Data)
        {
            string pName = prop.Name?.Value?.Value ?? "";
            if (prop is ArrayPropertyData arr && arr.Value is { Length: > 0 } &&
                (pName.Contains("Strand", StringComparison.OrdinalIgnoreCase) ||
                 pName.Contains("Curve", StringComparison.OrdinalIgnoreCase) ||
                 pName.Contains("Point", StringComparison.OrdinalIgnoreCase)))
            {
                // Flat list of VectorPropertyData for a single curve, or StructPropertyData per strand
                var singleCurve = new List<Vector3>();
                foreach (var elem in arr.Value)
                {
                    if (elem is StructPropertyData st)
                    {
                        if (TryReadVectorStruct(st, out var v))
                        {
                            singleCurve.Add(UnrealTransform.PositionToHumanoidCm(v.X, v.Y, v.Z));
                        }
                        else
                        {
                            // Nested strand struct containing a Points ArrayPropertyData
                            foreach (var child in st.Value)
                            {
                                if (child is ArrayPropertyData ptArr && ptArr.Value is { Length: >= 2 })
                                {
                                    var pts = new List<Vector3>(ptArr.Value.Length);
                                    foreach (var pe in ptArr.Value)
                                    {
                                        if (pe is StructPropertyData pst && TryReadVectorStruct(pst, out var pv))
                                            pts.Add(UnrealTransform.PositionToHumanoidCm(pv.X, pv.Y, pv.Z));
                                    }
                                    if (pts.Count >= 2)
                                        propStrands.Add(pts.ToArray());
                                }
                            }
                        }
                    }
                }
                if (singleCurve.Count >= 2)
                    propStrands.Add(singleCurve.ToArray());
            }
        }

        if (propStrands.Count > 0)
        {
            results.Add(new GroomStrandGroup(
                groupName,
                LuciaGroomEmitter.ClassifyRole(groupName),
                propStrands.ToArray(),
                hairWidth));
        }

        return results;
    }

    private static bool TryReadVectorStruct(StructPropertyData st, out Vector3 v)
    {
        v = Vector3.Zero;
        if (st.Value is null || st.Value.Count == 0)
            return false;
        if (st.Value[0] is VectorPropertyData vp)
        {
            v = new Vector3((float)vp.Value.X, (float)vp.Value.Y, (float)vp.Value.Z);
            return true;
        }
        return false;
    }

    private static int FindBytes(byte[] haystack, byte[] needle)
    {
        for (int i = 0; i <= haystack.Length - needle.Length; i++)
        {
            bool match = true;
            for (int j = 0; j < needle.Length; j++)
            {
                if (haystack[i + j] != needle[j])
                {
                    match = false;
                    break;
                }
            }
            if (match) return i;
        }
        return -1;
    }
}
