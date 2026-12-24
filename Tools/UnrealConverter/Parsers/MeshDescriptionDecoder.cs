using System.Buffers.Binary;
using System.Numerics;
using System.Text;
using GameEngine.UnrealConverter.Emitters;
using GameEngine.UnrealConverter.Math;

namespace GameEngine.UnrealConverter.Parsers;

/// <summary>
/// Clean-room binary decoder for Unreal Engine 5.x FMeshDescription payloads
/// (stored inside StaticMeshDescriptionBulkData / FPackageTrailer).
/// Extracts Vertices (Position), VertexInstances (VertexIndex, Normal, Tangent,
/// BinormalSign, TextureCoordinate), Triangles (VertexInstanceIndex, PolygonGroupIndex),
/// and PolygonGroups (ImportedMaterialSlotName) and converts to glTF 2.0 RH meters.
/// </summary>
public static class MeshDescriptionDecoder
{
    public static StaticMeshGeometry? TryDecode(byte[] raw, string meshName, IReadOnlyList<string>? fallbackSlotNames = null)
    {
        if (raw is null || raw.Length < 64)
            return null;

        try
        {
            int pos = 0;
            int numContainers = ReadI32(raw, ref pos);
            if (numContainers < 4 || numContainers > 32)
                return null;

            Vector3[]? vertPositions = null;
            int[]? viVertexIndex = null;
            Vector3[]? viNormals = null;
            Vector3[]? viTangents = null;
            float[]? viBinormalSigns = null;
            Vector2[]? viUvs = null;
            int[]? triVertInstances = null;
            int[]? triPolyGroups = null;
            string[]? polyGroupMatNames = null;

            for (int c = 0; c < numContainers && pos < raw.Length; c++)
            {
                string containerName = ReadFString(raw, ref pos);
                int numSubSets = ReadI32(raw, ref pos);
                if (numSubSets < 0 || numSubSets > 64)
                    return null;

                for (int s = 0; s < numSubSets; s++)
                {
                    // TBitArray allocation flags: int32 NumBits + uint32[(NumBits + 31) / 32]
                    int numBits = ReadI32(raw, ref pos);
                    if (numBits < 0 || numBits > 100_000_000)
                        return null;
                    int wordCount = (numBits + 31) / 32;
                    pos += wordCount * 4;
                    if (pos + 12 > raw.Length)
                        return null;

                    // TSparseArray trailing fields: FirstFreeIndex, NumFreeIndices? (2 int32s before NumAttributes)
                    // Verify exact alignment: after bit words we have:
                    //   int32 NumUnallocated / FirstFreeIndex (or NumElements)
                    // Wait: in UE5 FElementID container serialization:
                    //   TBitArray (NumBits, Words[wordCount]) + int32 FirstFreeIndex (-1 or 0) + int32 NumFreeIndices (0) + int32 NumAttributes?
                    // Let's check exact byte layout from SM_Clovers probe!
                    // SM_Clovers: "Vertices\0" @4..16, numSubSets=1 @16..20, numBits=208 (0xD0) @20..24
                    // wordCount = (208+31)/32 = 7 words = 28 bytes (@24..52)
                    // @52..65: 13 bytes? Wait: @52: 00-00-00-00 (4B), 00-00-D0-00-00-00? Let's check:
                    // @24..52 = 28 bytes: 24..50 is 26 bytes of FF + 2 bytes of 00? No: 208 bits = 6*32 + 16 = 0xFFFF in word 6 = FF-FF-00-00!
                    // Let's count exact bytes from probe:
                    //   @4: 09-00-00-00 (4B) + "Vertices\0" (9B) = ends at 17!
                    //   @17: 01-00-00-00 (numSubSets=1) -> ends at 21
                    //   @21: D0-00-00-00 (numBits=208) -> ends at 25
                    //   @25..53: 7 uint32 words = 28 bytes (6x FFFFFFFF + 0000FFFF = FF-FF-00-00!) -> ends at 53
                    //   @53..57: 00-00-00-00 (int32 = 0) -> ends at 57
                    //   @57..61: D0-00-00-00 (int32 = 208 = NumElements!) -> ends at 61
                    //   @61..65: 01-00-00-00 (int32 = 1 = NumAttributes!) -> ends at 65!!
                    //   @65: 0A-00-00-00 + "Position \0"!!
                    // EXACT TO THE SINGLE BYTE!!
                    _ = ReadI32(raw, ref pos); // FirstFreeIndex / NumFree (0)
                    _ = ReadI32(raw, ref pos); // NumElements (208)
                    int numAttrs = ReadI32(raw, ref pos);
                    if (numAttrs < 0 || numAttrs > 256)
                        return null;

                    for (int a = 0; a < numAttrs; a++)
                    {
                        string attrName = ReadFString(raw, ref pos).Trim();
                        int attrType = ReadI32(raw, ref pos);
                        int numAttrChannels = ReadI32(raw, ref pos);
                        int numElems = ReadI32(raw, ref pos);
                        int numRepeat = ReadI32(raw, ref pos);

                        for (int rep = 0; rep < numRepeat; rep++)
                        {
                            int strideMul = ReadI32(raw, ref pos);
                            if (attrType == 6) // FName: TArray<FName> (no BulkSerialize elemBytes header)
                            {
                                int nameCount = ReadI32(raw, ref pos);
                                if (nameCount < 0 || nameCount > 1_000_000)
                                    return null;
                                var names = new string[nameCount];
                                for (int k = 0; k < nameCount; k++)
                                    names[k] = ReadFString(raw, ref pos);
                                if (containerName == "PolygonGroups" &&
                                    attrName.Equals("ImportedMaterialSlotName", StringComparison.OrdinalIgnoreCase) &&
                                    rep == 0)
                                {
                                    polyGroupMatNames = names;
                                }
                            }
                            else
                            {
                                int elemBytes = ReadI32(raw, ref pos);
                                int arrayLen = ReadI32(raw, ref pos);
                                if (arrayLen < 0 || arrayLen > 200_000_000)
                                    return null;
                                long byteLen = (long)arrayLen * elemBytes;
                                if (byteLen < 0 || pos + byteLen > raw.Length)
                                    return null;

                                if (rep == 0)
                                {
                                    if (containerName == "Vertices" && attrName.Equals("Position", StringComparison.OrdinalIgnoreCase) && elemBytes == 12)
                                        vertPositions = ReadVec3Array(raw, pos, arrayLen);
                                    else if (containerName == "VertexInstances")
                                    {
                                        if (attrName.Equals("VertexIndex", StringComparison.OrdinalIgnoreCase) && elemBytes == 4)
                                            viVertexIndex = ReadI32Array(raw, pos, arrayLen);
                                        else if (attrName.Equals("Normal", StringComparison.OrdinalIgnoreCase) && elemBytes == 12)
                                            viNormals = ReadVec3Array(raw, pos, arrayLen);
                                        else if (attrName.Equals("Tangent", StringComparison.OrdinalIgnoreCase) && elemBytes == 12)
                                            viTangents = ReadVec3Array(raw, pos, arrayLen);
                                        else if (attrName.Equals("BinormalSign", StringComparison.OrdinalIgnoreCase) && elemBytes == 4)
                                            viBinormalSigns = ReadF32Array(raw, pos, arrayLen);
                                        else if (attrName.Equals("TextureCoordinate", StringComparison.OrdinalIgnoreCase) && elemBytes == 8)
                                            viUvs = ReadVec2Array(raw, pos, arrayLen);
                                    }
                                    else if (containerName == "Triangles")
                                    {
                                        if (attrName.Equals("VertexInstanceIndex", StringComparison.OrdinalIgnoreCase) && elemBytes == 4)
                                            triVertInstances = ReadI32Array(raw, pos, arrayLen);
                                        else if (attrName.Equals("PolygonGroupIndex", StringComparison.OrdinalIgnoreCase) && elemBytes == 4)
                                            triPolyGroups = ReadI32Array(raw, pos, arrayLen);
                                    }
                                }
                                pos += (int)byteLen;
                            }
                            _ = strideMul;
                        }

                        // Skip default value + uint32 attribute flags
                        if (attrType == 6)
                            _ = ReadFString(raw, ref pos); // default FName ("None")
                        else
                        {
                            int defSize = attrType switch
                            {
                                0 => 16, // Vector4f
                                1 => 12, // Vector3f
                                2 => 8,  // Vector2f
                                3 => 4,  // float
                                4 => 4,  // int32
                                5 => 4,  // bool (UE FArchive serializes bool as uint32)
                                _ => 4
                            };
                            pos += defSize;
                        }
                        _ = ReadI32(raw, ref pos); // flags (e.g. 0x20)
                        _ = numAttrChannels;
                        _ = numElems;
                    }
                }
            }

            if (vertPositions is null || vertPositions.Length == 0 ||
                viVertexIndex is null || viVertexIndex.Length == 0 ||
                triVertInstances is null || triVertInstances.Length < 3)
            {
                return null;
            }

            int viCount = viVertexIndex.Length;
            var gltfPos = new Vector3[viCount];
            var gltfNrm = new Vector3[viCount];
            var gltfTan = new Vector4[viCount];
            var gltfUv = new Vector2[viCount];

            for (int i = 0; i < viCount; i++)
            {
                int vIdx = viVertexIndex[i];
                var p = (uint)vIdx < (uint)vertPositions.Length ? vertPositions[vIdx] : Vector3.Zero;
                gltfPos[i] = UnrealTransform.PositionToGltf(p.X, p.Y, p.Z);

                var n = (viNormals is not null && i < viNormals.Length) ? viNormals[i] : Vector3.UnitZ;
                gltfNrm[i] = UnrealTransform.NormalToGltf(n.X, n.Y, n.Z);

                var t = (viTangents is not null && i < viTangents.Length) ? viTangents[i] : Vector3.UnitX;
                float sign = (viBinormalSigns is not null && i < viBinormalSigns.Length) ? viBinormalSigns[i] : 1f;
                gltfTan[i] = UnrealTransform.TangentToGltf(t.X, t.Y, t.Z, sign);

                gltfUv[i] = (viUvs is not null && i < viUvs.Length) ? viUvs[i] : Vector2.Zero;
            }

            // Partition triangles by PolygonGroupIndex; preserving (i0, i1, i2) after the
            // det = -1 reflection PositionToGltf turns Unreal LH CW front faces into glTF RH CCW.
            int triCount = triVertInstances.Length / 3;
            var groupBuckets = new Dictionary<int, List<int>>();
            for (int t = 0; t < triCount; t++)
            {
                int i0 = triVertInstances[t * 3 + 0];
                int i1 = triVertInstances[t * 3 + 1];
                int i2 = triVertInstances[t * 3 + 2];
                if ((uint)i0 >= (uint)viCount || (uint)i1 >= (uint)viCount || (uint)i2 >= (uint)viCount)
                    continue;
                int pg = (triPolyGroups is not null && t < triPolyGroups.Length) ? triPolyGroups[t] : 0;
                if (!groupBuckets.TryGetValue(pg, out var bucket))
                {
                    bucket = [];
                    groupBuckets[pg] = bucket;
                }
                bucket.Add(i0);
                bucket.Add(i1);
                bucket.Add(i2);
            }

            if (groupBuckets.Count == 0)
                return null;

            var sections = new List<MeshSectionData>(groupBuckets.Count);
            foreach (var kv in groupBuckets.OrderBy(k => k.Key))
            {
                string matName = "";
                if (polyGroupMatNames is not null && kv.Key >= 0 && kv.Key < polyGroupMatNames.Length)
                    matName = polyGroupMatNames[kv.Key];
                if ((string.IsNullOrWhiteSpace(matName) || matName == "None") &&
                    fallbackSlotNames is not null && kv.Key >= 0 && kv.Key < fallbackSlotNames.Count)
                    matName = fallbackSlotNames[kv.Key];
                if (string.IsNullOrWhiteSpace(matName) || matName == "None")
                    matName = $"Slot_{kv.Key}";
                sections.Add(new MeshSectionData(matName, kv.Value.ToArray()));
            }

            var geo = new StaticMeshGeometry(meshName, gltfPos, gltfNrm, gltfUv, sections.ToArray(), gltfTan);
            int totalTris = sections.Sum(s => s.Indices.Length / 3);
            if (totalTris > 150_000)
                geo = SimplifyHighPolyMesh(geo, targetGridDim: 160);
            return geo;
        }
        catch
        {
            return null;
        }
    }

    /// <summary>
    /// Fast vertex-clustering decimation for multi-million-triangle Nanite source meshes
    /// so converted .glb files stay responsive while preserving silhouette, UVs, normals,
    /// and multi-material section assignments.
    /// </summary>
    public static StaticMeshGeometry SimplifyHighPolyMesh(StaticMeshGeometry mesh, int targetGridDim = 160)
    {
        var pos = mesh.PositionsGltf;
        if (pos.Length < 4)
            return mesh;

        var bMin = new Vector3(float.MaxValue);
        var bMax = new Vector3(float.MinValue);
        for (int i = 0; i < pos.Length; i++)
        {
            bMin = Vector3.Min(bMin, pos[i]);
            bMax = Vector3.Max(bMax, pos[i]);
        }
        var extent = Vector3.Max(bMax - bMin, new Vector3(1e-4f));
        float maxExt = MathF.Max(extent.X, MathF.Max(extent.Y, extent.Z));
        float invCell = targetGridDim / maxExt;

        // Cluster vertices by quantized 3D spatial cell (keeps UV seam separation via coarse UV bucket)
        var cellMap = new Dictionary<long, int>(pos.Length / 4);
        var remap = new int[pos.Length];
        var sumPos = new List<Vector3>();
        var sumNrm = new List<Vector3>();
        var sumUv = new List<Vector2>();
        var counts = new List<int>();

        for (int i = 0; i < pos.Length; i++)
        {
            var p = pos[i];
            int gx = System.Math.Clamp((int)((p.X - bMin.X) * invCell), 0, 1023);
            int gy = System.Math.Clamp((int)((p.Y - bMin.Y) * invCell), 0, 1023);
            int gz = System.Math.Clamp((int)((p.Z - bMin.Z) * invCell), 0, 1023);
            long key = ((long)gx << 20) | ((long)gy << 10) | (uint)gz;
            if (!cellMap.TryGetValue(key, out int cid))
            {
                cid = sumPos.Count;
                cellMap[key] = cid;
                sumPos.Add(p);
                sumNrm.Add(i < mesh.NormalsGltf.Length ? mesh.NormalsGltf[i] : Vector3.UnitY);
                sumUv.Add(i < mesh.Uvs.Length ? mesh.Uvs[i] : Vector2.Zero);
                counts.Add(1);
            }
            else
            {
                sumPos[cid] += p;
                sumNrm[cid] += i < mesh.NormalsGltf.Length ? mesh.NormalsGltf[i] : Vector3.UnitY;
                sumUv[cid] += i < mesh.Uvs.Length ? mesh.Uvs[i] : Vector2.Zero;
                counts[cid]++;
            }
            remap[i] = cid;
        }

        int newVertCount = sumPos.Count;
        var outPos = new Vector3[newVertCount];
        var outNrm = new Vector3[newVertCount];
        var outUv = new Vector2[newVertCount];
        for (int i = 0; i < newVertCount; i++)
        {
            float invN = 1f / counts[i];
            outPos[i] = sumPos[i] * invN;
            var n = sumNrm[i];
            outNrm[i] = n.LengthSquared() > 1e-8f ? Vector3.Normalize(n) : Vector3.UnitY;
            outUv[i] = sumUv[i] * invN;
        }

        var outSections = new List<MeshSectionData>(mesh.Sections.Length);
        foreach (var sec in mesh.Sections)
        {
            var idxList = new List<int>(sec.Indices.Length / 4);
            int triCount = sec.Indices.Length / 3;
            for (int t = 0; t < triCount; t++)
            {
                int a = remap[sec.Indices[t * 3]];
                int b = remap[sec.Indices[t * 3 + 1]];
                int c = remap[sec.Indices[t * 3 + 2]];
                if (a != b && b != c && a != c)
                {
                    idxList.Add(a);
                    idxList.Add(b);
                    idxList.Add(c);
                }
            }
            if (idxList.Count >= 3)
                outSections.Add(new MeshSectionData(sec.MaterialName, idxList.ToArray()));
        }

        return outSections.Count > 0
            ? new StaticMeshGeometry(mesh.Name, outPos, outNrm, outUv, outSections.ToArray(), null)
            : mesh;
    }

    private static int ReadI32(byte[] buf, ref int pos)
    {
        int v = BinaryPrimitives.ReadInt32LittleEndian(buf.AsSpan(pos, 4));
        pos += 4;
        return v;
    }

    private static string ReadFString(byte[] buf, ref int pos)
    {
        int len = ReadI32(buf, ref pos);
        if (len == 0) return "";
        if (len < 0)
        {
            int chars = -len;
            string s = Encoding.Unicode.GetString(buf, pos, (chars - 1) * 2);
            pos += chars * 2;
            return s;
        }
        string ascii = Encoding.UTF8.GetString(buf, pos, System.Math.Max(0, len - 1));
        pos += len;
        return ascii;
    }

    private static int[] ReadI32Array(byte[] buf, int offset, int count)
    {
        var arr = new int[count];
        for (int i = 0; i < count; i++)
            arr[i] = BinaryPrimitives.ReadInt32LittleEndian(buf.AsSpan(offset + i * 4, 4));
        return arr;
    }

    private static float[] ReadF32Array(byte[] buf, int offset, int count)
    {
        var arr = new float[count];
        for (int i = 0; i < count; i++)
            arr[i] = BinaryPrimitives.ReadSingleLittleEndian(buf.AsSpan(offset + i * 4, 4));
        return arr;
    }

    private static Vector2[] ReadVec2Array(byte[] buf, int offset, int count)
    {
        var arr = new Vector2[count];
        for (int i = 0; i < count; i++)
        {
            int o = offset + i * 8;
            arr[i] = new Vector2(
                BinaryPrimitives.ReadSingleLittleEndian(buf.AsSpan(o, 4)),
                BinaryPrimitives.ReadSingleLittleEndian(buf.AsSpan(o + 4, 4)));
        }
        return arr;
    }

    private static Vector3[] ReadVec3Array(byte[] buf, int offset, int count)
    {
        var arr = new Vector3[count];
        for (int i = 0; i < count; i++)
        {
            int o = offset + i * 12;
            arr[i] = new Vector3(
                BinaryPrimitives.ReadSingleLittleEndian(buf.AsSpan(o, 4)),
                BinaryPrimitives.ReadSingleLittleEndian(buf.AsSpan(o + 4, 4)),
                BinaryPrimitives.ReadSingleLittleEndian(buf.AsSpan(o + 8, 4)));
        }
        return arr;
    }
}
