using System.Buffers.Binary;
using System.Numerics;
using GameEngine.UnrealConverter.Emitters;
using GameEngine.UnrealConverter.Math;
using UAssetAPI;
using UAssetAPI.ExportTypes;
using UAssetAPI.PropertyTypes.Objects;
using UAssetAPI.PropertyTypes.Structs;

namespace GameEngine.UnrealConverter.Parsers;

public sealed record VertexAnimFrameData(
    float TimeSeconds,
    Vector3[] PositionsGltf,
    Vector3[]? NormalsGltf = null);

public sealed record VertexAnimGeometryData(
    string Name,
    Vector3[] BasePositionsGltf,
    Vector3[] BaseNormalsGltf,
    Vector2[] Uvs,
    MeshSectionData[] Sections,
    float Fps,
    VertexAnimFrameData[] Frames,
    bool Looping = false);

public sealed record VatMaterialMetadata(
    string MaterialName,
    string? PositionTextureName,
    string? PositionTexturePath,
    string? NormalTextureName,
    string? NormalTexturePath,
    int FrameCount,
    float Fps,
    Vector3? BoundsMinUeCm,
    Vector3? BoundsMaxUeCm,
    bool Looping);

public sealed record VertexAnimConversionResult(
    MorphTargetData[] MorphTargets,
    LuciaAnimClipDocument AnimClip);

/// <summary>
/// Clean-room parser and converter for Unreal Engine vertex animation sources:
///   1. Uncompressed UGeometryCache / UGeometryCacheTrack assets ("LVAT" raw bulk or property samples)
///   2. Vertex Animation Texture (VAT) pairs referenced by UMaterial / MaterialInstanceConstant
/// Emits native Lucia morph-target / blendshape deltas (capped to MorphTargetWeights::kMaxWeights = 64)
/// plus linear crossfade .anim MorphWeight channels, and emits explicit diagnostics for unsupported
/// compressed codecs (such as GeometryCacheCodecV1) or out-of-bounds/incomplete VAT data.
/// </summary>
public static class VertexAnimParser
{
    public const int MaxMorphTargets = 64; // Matches Components::MorphTargetWeights::kMaxWeights
    public const int MaxVertexCount = 250_000;
    public const int MaxVatVertexCount = 65_536;
    public const int MaxFrameCount = 256;
    public const int MaxSectionCount = 256;
    public const int MaxTextureDim = 4096;

    /// <summary>
    /// Clean-room magic header for uncooked/synthetic vertex-animation bulk payloads:
    /// "LVAT" (4B) + uint32 version (1) + float fps + byte looping +
    /// int32 vertCount + vec2[] uvs +
    /// int32 secCount + { string matName, int32 idxCount, int32[] indicesUe }[] +
    /// int32 frameCount + { float timeSec, vec3[] posUeCm, byte hasNormals, [vec3[] nrmUe] }[].
    /// </summary>
    public static readonly byte[] UncookedBulkMagic = [(byte)'L', (byte)'V', (byte)'A', (byte)'T'];

    public sealed record UncookedVertexAnimFrameInput(
        float TimeSeconds,
        Vector3[] PositionsUeCm,
        Vector3[]? NormalsUe = null);

    public sealed record UncookedVertexAnimInput(
        string Name,
        float Fps,
        bool Looping,
        Vector2[] Uvs,
        (string MaterialName, int[] IndicesUe)[] Sections,
        UncookedVertexAnimFrameInput[] Frames);

    public static byte[] EncodeUncookedVertexAnimBulk(UncookedVertexAnimInput input)
    {
        if (input.Frames.Length == 0)
            throw new ArgumentException("Vertex animation input must contain at least one frame.", nameof(input));
        int vertCount = input.Frames[0].PositionsUeCm.Length;

        using var ms = new MemoryStream();
        using var bw = new BinaryWriter(ms);
        bw.Write(UncookedBulkMagic);
        bw.Write(1u); // version
        bw.Write(input.Fps > 0f ? input.Fps : 30f);
        bw.Write((byte)(input.Looping ? 1 : 0));

        bw.Write(vertCount);
        for (int v = 0; v < vertCount; v++)
        {
            var uv = v < input.Uvs.Length ? input.Uvs[v] : Vector2.Zero;
            bw.Write(uv.X);
            bw.Write(uv.Y);
        }

        bw.Write(input.Sections.Length);
        foreach (var sec in input.Sections)
        {
            bw.Write(sec.MaterialName ?? "Default");
            bw.Write(sec.IndicesUe.Length);
            foreach (int idx in sec.IndicesUe)
                bw.Write(idx);
        }

        bw.Write(input.Frames.Length);
        foreach (var frame in input.Frames)
        {
            bw.Write(frame.TimeSeconds);
            for (int v = 0; v < vertCount; v++)
            {
                var p = frame.PositionsUeCm[v];
                bw.Write(p.X);
                bw.Write(p.Y);
                bw.Write(p.Z);
            }
            bool hasNrm = frame.NormalsUe is { Length: > 0 } && frame.NormalsUe.Length == vertCount;
            bw.Write((byte)(hasNrm ? 1 : 0));
            if (hasNrm)
            {
                for (int v = 0; v < vertCount; v++)
                {
                    var n = frame.NormalsUe![v];
                    bw.Write(n.X);
                    bw.Write(n.Y);
                    bw.Write(n.Z);
                }
            }
        }

        bw.Flush();
        return ms.ToArray();
    }

    public static VertexAnimGeometryData? TryDecodeUncookedVertexAnimBulk(
        byte[] blob,
        string assetName,
        List<(string Asset, string Kind, string Detail)>? diagnostics = null)
    {
        if (blob is null || blob.Length < 16)
            return null;
        int magicPos = FindBytes(blob, UncookedBulkMagic);
        if (magicPos < 0)
            return null;

        try
        {
            using var ms = new MemoryStream(blob, magicPos + 4, blob.Length - (magicPos + 4));
            using var br = new BinaryReader(ms);
            uint version = br.ReadUInt32();
            if (version != 1)
            {
                diagnostics?.Add((assetName, "unsupported_vertex_anim_codec",
                    $"Unsupported uncooked vertex animation bulk version {version}."));
                return null;
            }

            float fps = br.ReadSingle();
            if (!float.IsFinite(fps) || fps <= 0f) fps = 30f;
            bool looping = br.ReadByte() != 0;

            int vertCount = br.ReadInt32();
            if (vertCount <= 0 || vertCount > MaxVertexCount)
            {
                diagnostics?.Add((assetName, "vertex_anim_bounds_exceeded",
                    $"Vertex count {vertCount} is outside supported range (1..{MaxVertexCount})."));
                return null;
            }

            var uvs = new Vector2[vertCount];
            for (int v = 0; v < vertCount; v++)
                uvs[v] = new Vector2(br.ReadSingle(), br.ReadSingle());

            int secCount = br.ReadInt32();
            if (secCount <= 0 || secCount > MaxSectionCount)
                return null;

            var sections = new MeshSectionData[secCount];
            for (int s = 0; s < secCount; s++)
            {
                string matName = br.ReadString();
                int idxCount = br.ReadInt32();
                if (idxCount < 3 || idxCount > MaxVertexCount * 6)
                    return null;
                var indices = new int[idxCount];
                for (int k = 0; k < idxCount; k++)
                    indices[k] = br.ReadInt32();
                sections[s] = new MeshSectionData(matName, indices);
            }

            int frameCount = br.ReadInt32();
            if (frameCount <= 0 || frameCount > MaxFrameCount)
            {
                diagnostics?.Add((assetName, "vertex_anim_bounds_exceeded",
                    $"Frame count {frameCount} is outside supported range (1..{MaxFrameCount})."));
                return null;
            }

            var frames = new VertexAnimFrameData[frameCount];
            for (int f = 0; f < frameCount; f++)
            {
                float time = br.ReadSingle();
                var pos = new Vector3[vertCount];
                for (int v = 0; v < vertCount; v++)
                {
                    float px = br.ReadSingle(), py = br.ReadSingle(), pz = br.ReadSingle();
                    pos[v] = UnrealTransform.PositionToGltf(px, py, pz);
                }

                bool hasNrm = br.ReadByte() != 0;
                Vector3[]? nrm = null;
                if (hasNrm)
                {
                    nrm = new Vector3[vertCount];
                    for (int v = 0; v < vertCount; v++)
                    {
                        float nx = br.ReadSingle(), ny = br.ReadSingle(), nz = br.ReadSingle();
                        nrm[v] = UnrealTransform.NormalToGltf(nx, ny, nz);
                    }
                }

                frames[f] = new VertexAnimFrameData(time, pos, nrm);
            }

            var baseNrm = frames[0].NormalsGltf ?? ComputeFlatNormals(frames[0].PositionsGltf, sections);
            return new VertexAnimGeometryData(
                assetName,
                frames[0].PositionsGltf,
                baseNrm,
                uvs,
                sections,
                fps,
                frames,
                looping);
        }
        catch (Exception ex)
        {
            diagnostics?.Add((assetName, "vertex_anim_decode_failed",
                $"Failed to decode uncooked vertex animation bulk payload: {ex.Message}"));
            return null;
        }
    }

    public static VertexAnimGeometryData? ExtractUncookedGeometryCache(
        UAsset asset,
        NormalExport rootExport,
        string assetName,
        List<(string Asset, string Kind, string Detail)> diagnostics)
    {
        bool sawUnsupportedCodec = false;

        // 1. Inspect export classes & codec properties for unsupported compressed codecs (e.g. GeometryCacheCodecV1)
        foreach (var exp in asset.Exports)
        {
            string cls = GetExportClassName(asset, exp);
            string expName = exp.ObjectName?.Value?.Value ?? assetName;
            if (IsUnsupportedCodecName(cls))
            {
                diagnostics.Add((assetName, "unsupported_vertex_anim_codec",
                    $"GeometryCache export '{expName}' uses unsupported compressed codec '{cls}'; only uncompressed raw vertex frames are decodable."));
                sawUnsupportedCodec = true;
            }

            if (exp is not NormalExport ne)
                continue;

            foreach (var prop in ne.Data)
            {
                string pName = prop.Name?.Value?.Value ?? "";
                if (!pName.Contains("Codec", StringComparison.OrdinalIgnoreCase) &&
                    !pName.Equals("CompressionType", StringComparison.OrdinalIgnoreCase))
                    continue;

                string? codecName = prop switch
                {
                    ObjectPropertyData op => ResolvePackageIndexName(asset, op.Value.Index),
                    NamePropertyData np => np.Value?.Value?.Value,
                    StrPropertyData sp => sp.Value?.Value,
                    EnumPropertyData ep => ep.Value?.Value?.Value,
                    BytePropertyData bp => bp.EnumValue?.Value?.Value,
                    _ => null
                };

                if (!string.IsNullOrWhiteSpace(codecName) && IsUnsupportedCodecName(codecName))
                {
                    diagnostics.Add((assetName, "unsupported_vertex_anim_codec",
                        $"Track '{expName}' uses unsupported compressed codec '{codecName}'; only uncompressed raw vertex frames are decodable."));
                    sawUnsupportedCodec = true;
                }
            }
        }

        // Also check imports referencing GeometryCacheCodecV1
        foreach (var imp in asset.Imports)
        {
            string objName = imp.ObjectName?.Value?.Value ?? "";
            if (IsUnsupportedCodecName(objName) && !sawUnsupportedCodec)
            {
                diagnostics.Add((assetName, "unsupported_vertex_anim_codec",
                    $"GeometryCache '{assetName}' imports unsupported compressed codec '{objName}'; only uncompressed raw vertex frames are decodable."));
                sawUnsupportedCodec = true;
            }
        }

        // 2. Try clean-room "LVAT" raw bulk blob on root or track exports
        foreach (var exp in asset.Exports)
        {
            if (exp.Extras is { Length: >= 16 })
            {
                var bulk = TryDecodeUncookedVertexAnimBulk(exp.Extras, assetName, diagnostics);
                if (bulk is not null)
                    return bulk;
            }
        }

        // 3. Try property-encoded raw uncompressed mesh samples (skip if codec is compressed)
        if (!sawUnsupportedCodec)
        {
            var fromProps = TryExtractPropertyFrames(asset, rootExport, assetName);
            if (fromProps is not null)
                return fromProps;

            diagnostics.Add((assetName, "geometry_cache_empty_or_unsupported",
                $"GeometryCache '{assetName}' contains no decodable raw uncompressed vertex frames."));
        }

        return null;
    }

    private static VertexAnimGeometryData? TryExtractPropertyFrames(
        UAsset asset,
        NormalExport rootExport,
        string assetName)
    {
        float fps = 30f;
        bool looping = false;
        foreach (var prop in rootExport.Data)
        {
            string pName = prop.Name?.Value?.Value ?? "";
            if ((pName.Equals("FPS", StringComparison.OrdinalIgnoreCase) ||
                 pName.Equals("SampleRate", StringComparison.OrdinalIgnoreCase)) &&
                prop is FloatPropertyData fp && fp.Value > 0f)
                fps = fp.Value;
            else if (pName.Equals("bLooping", StringComparison.OrdinalIgnoreCase) &&
                     prop is BoolPropertyData bp)
                looping = bp.Value;
        }

        foreach (var exp in asset.Exports.OfType<NormalExport>())
        {
            ArrayPropertyData? samplesArr = null;
            foreach (var prop in exp.Data)
            {
                string pName = prop.Name?.Value?.Value ?? "";
                if (pName is "MeshSamples" or "Frames" or "Samples" && prop is ArrayPropertyData arr && arr.Value is { Length: > 0 })
                {
                    samplesArr = arr;
                    break;
                }
            }
            if (samplesArr is null)
                continue;

            var frames = new List<VertexAnimFrameData>();
            int[]? sharedIndices = null;
            Vector2[]? sharedUvs = null;
            int expectedVerts = 0;

            for (int f = 0; f < samplesArr.Value.Length && f < MaxFrameCount; f++)
            {
                if (samplesArr.Value[f] is not StructPropertyData st)
                    continue;
                var positions = ReadVectorArray(st.Value, "Positions") ?? ReadVectorArray(st.Value, "Vertices");
                if (positions is null || positions.Length == 0 || positions.Length > MaxVertexCount)
                    continue;
                if (expectedVerts == 0)
                    expectedVerts = positions.Length;
                else if (positions.Length != expectedVerts)
                    continue;

                var gltfPos = new Vector3[positions.Length];
                for (int v = 0; v < positions.Length; v++)
                    gltfPos[v] = UnrealTransform.PositionToGltf(positions[v].X, positions[v].Y, positions[v].Z);

                var rawNrm = ReadVectorArray(st.Value, "Normals");
                Vector3[]? gltfNrm = null;
                if (rawNrm is not null && rawNrm.Length == positions.Length)
                {
                    gltfNrm = new Vector3[rawNrm.Length];
                    for (int v = 0; v < rawNrm.Length; v++)
                        gltfNrm[v] = UnrealTransform.NormalToGltf(rawNrm[v].X, rawNrm[v].Y, rawNrm[v].Z);
                }

                sharedIndices ??= ReadIntArray(st.Value, "Indices") ?? ReadIntArray(st.Value, "Triangles");
                sharedUvs ??= ReadVec2Array(st.Value, "UVs") ?? ReadVec2Array(st.Value, "TextureCoordinates");

                float time = ReadFloatFromProps(st.Value, "Time", f / fps);
                frames.Add(new VertexAnimFrameData(time, gltfPos, gltfNrm));
            }

            if (frames.Count >= 2 && sharedIndices is { Length: >= 3 })
            {
                var uvs = sharedUvs is not null && sharedUvs.Length == expectedVerts
                    ? sharedUvs
                    : new Vector2[expectedVerts];
                var sections = new[] { new MeshSectionData(assetName, sharedIndices) };
                var baseNrm = frames[0].NormalsGltf ?? ComputeFlatNormals(frames[0].PositionsGltf, sections);
                return new VertexAnimGeometryData(
                    assetName, frames[0].PositionsGltf, baseNrm, uvs, sections, fps, frames.ToArray(), looping);
            }
        }
        return null;
    }

    public static bool IsUnsupportedCodecName(string name)
    {
        if (string.IsNullOrWhiteSpace(name))
            return false;
        string lower = name.ToLowerInvariant();
        if (lower.Contains("raw") || lower.Contains("uncompressed"))
            return false;
        return lower.Contains("codecv1") ||
               lower.Contains("geometrycachecodec") ||
               lower.Contains("huffman") ||
               lower.Contains("compressed");
    }

    public static bool LooksLikeVatTextureName(string texName)
    {
        if (string.IsNullOrWhiteSpace(texName))
            return false;
        string lower = texName.ToLowerInvariant();
        return lower.Contains("vat_") ||
               lower.Contains("_vat") ||
               lower.Contains("vertexanim") ||
               lower.Contains("vertex_anim") ||
               lower.Contains("posmap") ||
               lower.Contains("postex");
    }

    /// <summary>
    /// Inspects a UMaterial or MaterialInstanceConstant for Vertex Animation Texture (VAT)
    /// position/normal texture references and frame/bounds metadata parameters.
    /// </summary>
    public static VatMaterialMetadata? TryExtractVatMetadata(
        UAsset asset,
        NormalExport matExport,
        string matName,
        IReadOnlyDictionary<string, string> emittedAssetMap,
        List<(string Asset, string Kind, string Detail)> diagnostics)
    {
        string? posTexName = null;
        string? nrmTexName = null;
        int frameCount = 0;
        float fps = 30f;
        Vector3? boundsMin = null;
        Vector3? boundsMax = null;
        bool looping = true;
        bool sawVatHint = false;

        // 1. Inspect MaterialInstanceConstant parameter arrays
        if (FindProp<ArrayPropertyData>(matExport, "TextureParameterValues")?.Value is { } texParams)
        {
            foreach (var entry in texParams.OfType<StructPropertyData>())
            {
                string pName = ReadParamInfoName(entry);
                string? texRef = ReadObjectRefNameFromProps(asset, entry.Value, "ParameterValue");
                if (string.IsNullOrWhiteSpace(texRef))
                    continue;
                ClassifyVatTextureParam(pName, texRef, ref posTexName, ref nrmTexName, ref sawVatHint);
            }
        }

        if (FindProp<ArrayPropertyData>(matExport, "ScalarParameterValues")?.Value is { } scalarParams)
        {
            foreach (var entry in scalarParams.OfType<StructPropertyData>())
            {
                string pName = ReadParamInfoName(entry);
                float val = ReadFloatFromProps(entry.Value, "ParameterValue", 0f);
                ClassifyVatScalarParam(pName, val, ref frameCount, ref fps, ref boundsMin, ref boundsMax, ref looping, ref sawVatHint);
            }
        }

        if (FindProp<ArrayPropertyData>(matExport, "VectorParameterValues")?.Value is { } vectorParams)
        {
            foreach (var entry in vectorParams.OfType<StructPropertyData>())
            {
                string pName = ReadParamInfoName(entry);
                if (TryReadLinearColorFromProps(entry.Value, "ParameterValue", out var v))
                    ClassifyVatVectorParam(pName, v, ref boundsMin, ref boundsMax, ref sawVatHint);
            }
        }

        // 2. Inspect Material expression graph nodes (TextureSampleParameter2D, Scalar/VectorParameter, MaterialFunctionCall)
        foreach (var exp in asset.Exports.OfType<NormalExport>())
        {
            string cls = GetExportClassName(asset, exp);
            if (cls is "MaterialExpressionTextureSample" or "MaterialExpressionTextureSampleParameter2D")
            {
                string pName = ReadNameOrStringFromProps(exp.Data, "ParameterName", "");
                string? texRef = ReadObjectRefNameFromProps(asset, exp.Data, "Texture");
                if (!string.IsNullOrWhiteSpace(texRef))
                    ClassifyVatTextureParam(pName, texRef, ref posTexName, ref nrmTexName, ref sawVatHint);
            }
            else if (cls == "MaterialExpressionScalarParameter")
            {
                string pName = ReadNameOrStringFromProps(exp.Data, "ParameterName", "");
                float val = ReadFloatFromProps(exp.Data, "DefaultValue", 0f);
                ClassifyVatScalarParam(pName, val, ref frameCount, ref fps, ref boundsMin, ref boundsMax, ref looping, ref sawVatHint);
            }
            else if (cls == "MaterialExpressionVectorParameter")
            {
                string pName = ReadNameOrStringFromProps(exp.Data, "ParameterName", "");
                if (TryReadLinearColorFromProps(exp.Data, "DefaultValue", out var v))
                    ClassifyVatVectorParam(pName, v, ref boundsMin, ref boundsMax, ref sawVatHint);
            }
            else if (cls == "MaterialExpressionMaterialFunctionCall")
            {
                string? fnName = ReadObjectRefNameFromProps(asset, exp.Data, "MaterialFunction");
                if (!string.IsNullOrWhiteSpace(fnName) &&
                    (fnName.Contains("VertexAnimation", StringComparison.OrdinalIgnoreCase) ||
                     fnName.Contains("VAT", StringComparison.OrdinalIgnoreCase)))
                {
                    sawVatHint = true;
                }
            }
        }

        if (posTexName is null)
        {
            if (sawVatHint)
            {
                diagnostics.Add((matName, "vat_texture_missing",
                    $"Material '{matName}' declares vertex-animation metadata/function references without a recognizable VAT position texture parameter."));
            }
            return null;
        }

        string? posPath = ResolveTexturePath(posTexName, emittedAssetMap);
        string? nrmPath = nrmTexName is not null ? ResolveTexturePath(nrmTexName, emittedAssetMap) : null;

        return new VatMaterialMetadata(
            matName,
            posTexName,
            posPath,
            nrmTexName,
            nrmPath,
            frameCount,
            fps > 0f ? fps : 30f,
            boundsMin,
            boundsMax,
            looping);
    }

    public static VertexAnimGeometryData? TrySampleVatIntoGeometry(
        StaticMeshGeometry baseGeo,
        VatMaterialMetadata vat,
        string stageAssetsDir,
        IReadOnlyDictionary<string, (int Width, int Height, float[] RgbaFloat)>? signedFloatCache,
        List<(string Asset, string Kind, string Detail)> diagnostics)
    {
        int vertCount = baseGeo.PositionsGltf.Length;
        if (vertCount == 0 || vertCount > MaxVatVertexCount)
        {
            diagnostics.Add((baseGeo.Name, "vat_sampling_skipped",
                $"Vertex count {vertCount} exceeds safe VAT sampling limit ({MaxVatVertexCount})."));
            return null;
        }

        if (string.IsNullOrWhiteSpace(vat.PositionTextureName))
            return null;

        bool loadedPos = TryLoadVatImage(
            vat.PositionTextureName,
            vat.PositionTexturePath,
            stageAssetsDir,
            signedFloatCache,
            out int posW,
            out int posH,
            out float[]? posFloats,
            out byte[]? posRgba8);

        if (!loadedPos)
        {
            diagnostics.Add((baseGeo.Name, "vat_texture_missing",
                $"Could not load VAT position texture '{vat.PositionTextureName}' referenced by material '{vat.MaterialName}'."));
            return null;
        }

        if (posW <= 0 || posH <= 0 || posW > MaxTextureDim || posH > MaxTextureDim)
        {
            diagnostics.Add((baseGeo.Name, "vat_sampling_skipped",
                $"VAT position texture '{vat.PositionTextureName}' dimensions ({posW}x{posH}) exceed safe limit ({MaxTextureDim}x{MaxTextureDim})."));
            return null;
        }

        // Normalized 8-bit VAT PNGs require BoundsMin / BoundsMax to reconstruct signed vertex deltas.
        if (posFloats is null && (vat.BoundsMinUeCm is null || vat.BoundsMaxUeCm is null))
        {
            diagnostics.Add((baseGeo.Name, "vat_bounds_missing",
                $"VAT position texture '{vat.PositionTextureName}' is 8-bit normalized without BoundsMin/BoundsMax parameters on material '{vat.MaterialName}'."));
            return null;
        }

        bool useUv1 = baseGeo.Uvs1 is { Length: > 0 } uv1Arr &&
                      uv1Arr.Length == vertCount &&
                      uv1Arr.Any(uv => uv.X > 1e-5f);
        int rowsPerFrame = useUv1 ? 1 : (vertCount + posW - 1) / posW;
        int maxPossibleFrames = rowsPerFrame > 0 ? posH / rowsPerFrame : 0;
        int frameCount = vat.FrameCount > 0 ? System.Math.Min(vat.FrameCount, maxPossibleFrames) : maxPossibleFrames;
        if (frameCount < 2 || frameCount > MaxFrameCount)
        {
            if (vat.FrameCount > MaxFrameCount)
            {
                diagnostics.Add((baseGeo.Name, "vat_sampling_skipped",
                    $"VAT frame count {vat.FrameCount} exceeds safe limit ({MaxFrameCount})."));
            }
            else
            {
                diagnostics.Add((baseGeo.Name, "vat_sampling_skipped",
                    $"VAT texture '{vat.PositionTextureName}' ({posW}x{posH}) does not fit at least 2 packed frames for {vertCount} vertices."));
            }
            return null;
        }

        // Optional VAT normal texture
        float[]? nrmFloats = null;
        byte[]? nrmRgba8 = null;
        int nrmW = 0, nrmH = 0;
        if (!string.IsNullOrWhiteSpace(vat.NormalTextureName))
        {
            TryLoadVatImage(
                vat.NormalTextureName,
                vat.NormalTexturePath,
                stageAssetsDir,
                signedFloatCache,
                out nrmW,
                out nrmH,
                out nrmFloats,
                out nrmRgba8);
        }

        Vector3 bMin = vat.BoundsMinUeCm ?? Vector3.Zero;
        Vector3 bMax = vat.BoundsMaxUeCm ?? Vector3.One;
        Vector3 bSpan = bMax - bMin;
        Vector3 zeroSnap = bSpan * (0.55f / 255f); // Snap 8-bit quantization zero back to exact 0
        float fps = vat.Fps > 0f ? vat.Fps : 30f;

        var frames = new VertexAnimFrameData[frameCount];
        for (int f = 0; f < frameCount; f++)
        {
            var framePos = new Vector3[vertCount];
            Vector3[]? frameNrm = (nrmFloats is not null || nrmRgba8 is not null) && nrmW == posW && nrmH == posH
                ? new Vector3[vertCount]
                : null;

            for (int v = 0; v < vertCount; v++)
            {
                int px, py;
                if (useUv1)
                {
                    px = System.Math.Clamp((int)MathF.Floor(baseGeo.Uvs1![v].X * posW), 0, posW - 1);
                    py = System.Math.Clamp(f, 0, posH - 1);
                }
                else
                {
                    px = v % posW;
                    py = f * rowsPerFrame + (v / posW);
                }
                int pixIdx = (py * posW + px) * 4;

                Vector3 deltaUeCm;
                if (posFloats is not null)
                {
                    deltaUeCm = new Vector3(posFloats[pixIdx], posFloats[pixIdx + 1], posFloats[pixIdx + 2]);
                }
                else
                {
                    float rx = posRgba8![pixIdx] / 255f;
                    float ry = posRgba8[pixIdx + 1] / 255f;
                    float rz = posRgba8[pixIdx + 2] / 255f;
                    float dx = bMin.X + rx * bSpan.X;
                    float dy = bMin.Y + ry * bSpan.Y;
                    float dz = bMin.Z + rz * bSpan.Z;
                    if (MathF.Abs(dx) <= MathF.Abs(zeroSnap.X)) dx = 0f;
                    if (MathF.Abs(dy) <= MathF.Abs(zeroSnap.Y)) dy = 0f;
                    if (MathF.Abs(dz) <= MathF.Abs(zeroSnap.Z)) dz = 0f;
                    deltaUeCm = new Vector3(dx, dy, dz);
                }

                framePos[v] = baseGeo.PositionsGltf[v] + UnrealTransform.DeltaToGltf(deltaUeCm.X, deltaUeCm.Y, deltaUeCm.Z);

                if (frameNrm is not null)
                {
                    Vector3 nUe;
                    if (nrmFloats is not null)
                    {
                        nUe = new Vector3(nrmFloats[pixIdx], nrmFloats[pixIdx + 1], nrmFloats[pixIdx + 2]);
                    }
                    else
                    {
                        nUe = new Vector3(
                            nrmRgba8![pixIdx] / 255f * 2f - 1f,
                            nrmRgba8[pixIdx + 1] / 255f * 2f - 1f,
                            nrmRgba8[pixIdx + 2] / 255f * 2f - 1f);
                    }
                    frameNrm[v] = UnrealTransform.NormalToGltf(nUe.X, nUe.Y, nUe.Z);
                }
            }

            frames[f] = new VertexAnimFrameData(f / fps, framePos, frameNrm);
        }

        return new VertexAnimGeometryData(
            baseGeo.Name,
            baseGeo.PositionsGltf,
            baseGeo.NormalsGltf,
            baseGeo.Uvs,
            baseGeo.Sections,
            fps,
            frames,
            vat.Looping);
    }

    /// <summary>
    /// Converts per-frame vertex animation positions/normals into sparse glTF morph targets
    /// (bounded to <paramref name="maxTargets"/> = 64 for Lucia's MorphTargetWeights component)
    /// and a native Lucia .anim clip with linear crossfade MorphWeight channels.
    /// </summary>
    public static VertexAnimConversionResult? BuildMorphTargetsAndAnimClip(
        VertexAnimGeometryData data,
        string sourceModelRelPath,
        List<(string Asset, string Kind, string Detail)> diagnostics,
        int maxTargets = MaxMorphTargets)
    {
        if (data.Frames.Length == 0 || data.BasePositionsGltf.Length == 0)
            return null;

        int cap = System.Math.Clamp(maxTargets, 1, MaxMorphTargets);
        int[] sampledIndices = SelectSampledFrameIndices(data.Frames.Length, cap);
        if (sampledIndices.Length < data.Frames.Length)
        {
            diagnostics.Add((data.Name, "vertex_anim_frames_subsampled",
                $"Vertex animation '{data.Name}' had {data.Frames.Length} frames; uniformly subsampled to {sampledIndices.Length} frames to fit MorphTargetWeights::kMaxWeights ({MaxMorphTargets})."));
        }

        int vertCount = data.BasePositionsGltf.Length;
        var morphTargets = new List<MorphTargetData>();
        var targetSampleSlots = new List<int>(); // index into sampledIndices where this target peaks at 1.0

        // Reserve at most `cap` morph targets; if frame 0 matches base rest pose, we keep it as all-zero weights.
        for (int s = 0; s < sampledIndices.Length; s++)
        {
            var frame = data.Frames[sampledIndices[s]];
            var deltas = new List<MorphTargetDeltaData>();
            int checkVerts = System.Math.Min(vertCount, frame.PositionsGltf.Length);
            for (int v = 0; v < checkVerts; v++)
            {
                Vector3 pd = frame.PositionsGltf[v] - data.BasePositionsGltf[v];
                Vector3 nd = Vector3.Zero;
                if (frame.NormalsGltf is not null &&
                    v < frame.NormalsGltf.Length &&
                    v < data.BaseNormalsGltf.Length)
                {
                    nd = frame.NormalsGltf[v] - data.BaseNormalsGltf[v];
                }

                if (pd.LengthSquared() >= 1e-10f || nd.LengthSquared() >= 1e-8f)
                    deltas.Add(new MorphTargetDeltaData(v, pd, nd));
            }

            if (deltas.Count == 0)
                continue;

            // Enforce hard cap of `cap` morph targets
            if (morphTargets.Count >= cap)
            {
                diagnostics.Add((data.Name, "vertex_anim_frames_subsampled",
                    $"Vertex animation '{data.Name}' capped emitted morph targets at {cap}."));
                break;
            }

            string targetName = $"Frame_{sampledIndices[s]:D3}";
            morphTargets.Add(new MorphTargetData(targetName, deltas.ToArray(), 0f));
            targetSampleSlots.Add(s);
        }

        if (morphTargets.Count == 0)
        {
            diagnostics.Add((data.Name, "vertex_anim_static",
                $"Vertex animation '{data.Name}' has zero vertex displacement relative to its base pose."));
            return null;
        }

        // Build exact linear crossfade MorphWeight channels:
        // At sampled frame time t[s], target peaking at slot s has weight 1.0 and all others 0.0.
        // Between consecutive frames, linear interpolation yields exact (1-u)*frame[s-1] + u*frame[s].
        var frameTimes = sampledIndices.Select(idx => data.Frames[idx].TimeSeconds).ToArray();
        float duration = frameTimes[^1];
        if (duration <= 0f && frameTimes.Length > 1)
        {
            float fps = data.Fps > 0f ? data.Fps : 30f;
            for (int s = 0; s < frameTimes.Length; s++)
                frameTimes[s] = sampledIndices[s] / fps;
            duration = frameTimes[^1];
        }

        var channels = new LuciaAnimChannel[morphTargets.Count];
        for (int t = 0; t < morphTargets.Count; t++)
        {
            int peakSlot = targetSampleSlots[t];
            var keys = new LuciaAnimKey[frameTimes.Length];
            for (int s = 0; s < frameTimes.Length; s++)
            {
                float w = (s == peakSlot) ? 1.0f : 0.0f;
                // Per AnimationClip.cpp:248-249, AnimPath::MorphWeight reads translation[0].
                keys[s] = new LuciaAnimKey(frameTimes[s], new Vector3(w, 0f, 0f), Quaternion.Identity, Vector3.One);
            }
            channels[t] = new LuciaAnimChannel(0u, morphTargets[t].Name, "MorphWeight", keys, "Linear");
        }

        var clip = new LuciaAnimClipDocument(
            $"{data.Name}_VertexAnim",
            duration,
            channels,
            sourceModelRelPath,
            0);

        return new VertexAnimConversionResult(morphTargets.ToArray(), clip);
    }

    private static int[] SelectSampledFrameIndices(int totalFrames, int maxCount)
    {
        if (totalFrames <= maxCount)
            return Enumerable.Range(0, totalFrames).ToArray();
        if (maxCount <= 1)
            return [0];

        var result = new int[maxCount];
        for (int i = 0; i < maxCount; i++)
            result[i] = (int)MathF.Round((float)i * (totalFrames - 1) / (maxCount - 1));
        return result;
    }

    private static bool TryLoadVatImage(
        string texName,
        string? texRelPath,
        string stageAssetsDir,
        IReadOnlyDictionary<string, (int Width, int Height, float[] RgbaFloat)>? signedFloatCache,
        out int width,
        out int height,
        out float[]? rgbaFloat,
        out byte[]? rgba8)
    {
        width = 0;
        height = 0;
        rgbaFloat = null;
        rgba8 = null;

        if (signedFloatCache is not null && signedFloatCache.TryGetValue(texName, out var cached))
        {
            width = cached.Width;
            height = cached.Height;
            rgbaFloat = cached.RgbaFloat;
            return true;
        }

        if (string.IsNullOrWhiteSpace(texRelPath))
            return false;

        string absPath = Path.Combine(stageAssetsDir, texRelPath);
        if (!File.Exists(absPath))
            return false;

        string ext = Path.GetExtension(absPath).ToLowerInvariant();
        if (ext == ".hdr")
        {
            if (HdrWriter.TryReadRgbFloat(absPath, out width, out height, out float[] floats))
            {
                rgbaFloat = floats;
                return true;
            }
            return false;
        }

        byte[] bytes = File.ReadAllBytes(absPath);
        if (PngWriter.TryDecodePngToRgba8(bytes, out width, out height, out byte[] decoded))
        {
            rgba8 = decoded;
            return true;
        }
        return false;
    }

    private static void ClassifyVatTextureParam(
        string paramName,
        string texRef,
        ref string? posTexName,
        ref string? nrmTexName,
        ref bool sawVatHint)
    {
        string lower = paramName.ToLowerInvariant();
        if (lower.Contains("vat") || lower.Contains("vertexanim") || lower.Contains("vertex_anim"))
            sawVatHint = true;

        bool isPosParam =
            (lower.Contains("vat") && (lower.Contains("pos") || lower.Contains("offset") || lower.Contains("disp"))) ||
            lower.Contains("positiontexture") ||
            lower.Contains("vertexanimpos") ||
            lower is "postex" or "posmap" or "vat_position";

        bool isNrmParam =
            (lower.Contains("vat") && (lower.Contains("nrm") || lower.Contains("norm"))) ||
            lower.Contains("vertexanimnormal") ||
            lower is "nrmtex" or "vat_normal";

        if (isPosParam && posTexName is null)
        {
            posTexName = texRef;
            sawVatHint = true;
        }
        else if (isNrmParam && nrmTexName is null)
        {
            nrmTexName = texRef;
            sawVatHint = true;
        }
    }

    private static void ClassifyVatScalarParam(
        string paramName,
        float val,
        ref int frameCount,
        ref float fps,
        ref Vector3? boundsMin,
        ref Vector3? boundsMax,
        ref bool looping,
        ref bool sawVatHint)
    {
        string lower = paramName.ToLowerInvariant();
        if (lower.Contains("vat") || lower.Contains("vertexanim"))
            sawVatHint = true;

        if (lower is "numframes" or "framecount" or "vat_frames" or "vat_framecount" or "numberofframes")
        {
            if (val >= 1f) frameCount = (int)MathF.Round(val);
            sawVatHint = true;
        }
        else if (lower is "vat_fps" or "animfps" or "playbackfps" || (sawVatHint && lower == "fps"))
        {
            if (val > 0f) fps = val;
        }
        else if (lower is "bmin" or "boundsmin" or "positionmin" or "vat_boundsmin")
        {
            boundsMin = new Vector3(val, val, val);
            sawVatHint = true;
        }
        else if (lower is "bmax" or "boundsmax" or "positionmax" or "vat_boundsmax")
        {
            boundsMax = new Vector3(val, val, val);
            sawVatHint = true;
        }
        else if (lower is "vat_loop" or "vat_looping")
        {
            looping = val >= 0.5f;
        }
    }

    private static void ClassifyVatVectorParam(
        string paramName,
        Vector3 v,
        ref Vector3? boundsMin,
        ref Vector3? boundsMax,
        ref bool sawVatHint)
    {
        string lower = paramName.ToLowerInvariant();
        if (lower is "boundsmin" or "bboxmin" or "positionmin" or "vat_boundsmin" or "vat_bboxmin" or "minbounds")
        {
            boundsMin = v;
            sawVatHint = true;
        }
        else if (lower is "boundsmax" or "bboxmax" or "positionmax" or "vat_boundsmax" or "vat_bboxmax" or "maxbounds")
        {
            boundsMax = v;
            sawVatHint = true;
        }
    }

    private static string? ResolveTexturePath(string texName, IReadOnlyDictionary<string, string> emittedAssetMap)
    {
        if (emittedAssetMap.TryGetValue(texName, out var exact))
            return exact;
        return null;
    }

    private static Vector3[] ComputeFlatNormals(Vector3[] pos, MeshSectionData[] sections)
    {
        var nrm = new Vector3[pos.Length];
        foreach (var sec in sections)
        {
            for (int t = 0; t + 2 < sec.Indices.Length; t += 3)
            {
                int i0 = sec.Indices[t], i1 = sec.Indices[t + 1], i2 = sec.Indices[t + 2];
                if ((uint)i0 >= (uint)pos.Length || (uint)i1 >= (uint)pos.Length || (uint)i2 >= (uint)pos.Length)
                    continue;
                var fn = Vector3.Cross(pos[i1] - pos[i0], pos[i2] - pos[i0]);
                nrm[i0] += fn;
                nrm[i1] += fn;
                nrm[i2] += fn;
            }
        }
        for (int i = 0; i < nrm.Length; i++)
            nrm[i] = nrm[i].LengthSquared() > 1e-10f ? Vector3.Normalize(nrm[i]) : Vector3.UnitY;
        return nrm;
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

    private static string GetExportClassName(UAsset asset, Export exp)
    {
        int clsIdx = exp.ClassIndex.Index;
        if (clsIdx < 0)
        {
            int imp = -clsIdx - 1;
            if (imp >= 0 && imp < asset.Imports.Count)
                return asset.Imports[imp].ObjectName.Value.Value;
        }
        else if (clsIdx > 0 && clsIdx <= asset.Exports.Count)
        {
            return asset.Exports[clsIdx - 1].ObjectName.Value.Value;
        }
        return "";
    }

    private static string? ResolvePackageIndexName(UAsset asset, int idx)
    {
        if (idx < 0)
        {
            int imp = -idx - 1;
            if (imp >= 0 && imp < asset.Imports.Count)
                return asset.Imports[imp].ObjectName.Value.Value;
        }
        else if (idx > 0 && idx <= asset.Exports.Count)
        {
            return asset.Exports[idx - 1].ObjectName.Value.Value;
        }
        return null;
    }

    private static T? FindProp<T>(NormalExport exp, string name) where T : PropertyData =>
        exp.Data.OfType<T>().FirstOrDefault(p => p.Name?.Value?.Value?.Equals(name, StringComparison.OrdinalIgnoreCase) == true);

    private static string ReadParamInfoName(StructPropertyData entry)
    {
        var pi = entry.Value.OfType<StructPropertyData>()
            .FirstOrDefault(p => p.Name?.Value?.Value == "ParameterInfo");
        if (pi is not null)
        {
            var np = pi.Value.OfType<NamePropertyData>()
                .FirstOrDefault(p => p.Name?.Value?.Value == "Name");
            if (np?.Value?.Value?.Value is string s)
                return s;
        }
        var direct = entry.Value.OfType<NamePropertyData>()
            .FirstOrDefault(p => p.Name?.Value?.Value == "ParameterName");
        return direct?.Value?.Value?.Value ?? "";
    }

    private static string? ReadObjectRefNameFromProps(UAsset asset, IEnumerable<PropertyData> props, string name)
    {
        var op = props.OfType<ObjectPropertyData>()
            .FirstOrDefault(p => p.Name?.Value?.Value?.Equals(name, StringComparison.OrdinalIgnoreCase) == true);
        return op is null ? null : ResolvePackageIndexName(asset, op.Value.Index);
    }

    private static string ReadNameOrStringFromProps(IEnumerable<PropertyData> props, string name, string fallback)
    {
        foreach (var p in props)
        {
            if (p.Name?.Value?.Value?.Equals(name, StringComparison.OrdinalIgnoreCase) != true)
                continue;
            if (p is NamePropertyData np && np.Value?.Value?.Value is string ns) return ns;
            if (p is StrPropertyData sp && sp.Value?.Value is string ss) return ss;
        }
        return fallback;
    }

    private static float ReadFloatFromProps(IEnumerable<PropertyData> props, string name, float fallback)
    {
        foreach (var p in props)
        {
            if (p.Name?.Value?.Value?.Equals(name, StringComparison.OrdinalIgnoreCase) != true)
                continue;
            if (p is FloatPropertyData fp) return fp.Value;
            if (p is DoublePropertyData dp) return (float)dp.Value;
            if (p is IntPropertyData ip) return ip.Value;
        }
        return fallback;
    }

    private static bool TryReadLinearColorFromProps(IEnumerable<PropertyData> props, string name, out Vector3 value)
    {
        value = Vector3.Zero;
        foreach (var p in props)
        {
            if (p.Name?.Value?.Value?.Equals(name, StringComparison.OrdinalIgnoreCase) != true)
                continue;
            if (p is LinearColorPropertyData directLc)
            {
                value = new Vector3(directLc.Value.R, directLc.Value.G, directLc.Value.B);
                return true;
            }
            if (p is VectorPropertyData directVp)
            {
                value = new Vector3((float)directVp.Value.X, (float)directVp.Value.Y, (float)directVp.Value.Z);
                return true;
            }
            if (p is StructPropertyData st)
            {
                bool sawAny = false;
                float x = 0f, y = 0f, z = 0f;
                foreach (var child in st.Value)
                {
                    if (child is LinearColorPropertyData lc)
                    {
                        value = new Vector3(lc.Value.R, lc.Value.G, lc.Value.B);
                        return true;
                    }
                    if (child is VectorPropertyData vp)
                    {
                        value = new Vector3((float)vp.Value.X, (float)vp.Value.Y, (float)vp.Value.Z);
                        return true;
                    }
                    if (child is FloatPropertyData fp)
                    {
                        string cn = fp.Name?.Value?.Value ?? "";
                        if (cn is "R" or "X") { x = fp.Value; sawAny = true; }
                        else if (cn is "G" or "Y") { y = fp.Value; sawAny = true; }
                        else if (cn is "B" or "Z") { z = fp.Value; sawAny = true; }
                    }
                }
                if (sawAny)
                {
                    value = new Vector3(x, y, z);
                    return true;
                }
            }
        }
        return false;
    }

    public static bool TryDecodeSignedFloatPixels(
        string pixelFormat,
        int width,
        int height,
        ReadOnlySpan<byte> payload,
        out float[] rgbaFloat)
    {
        rgbaFloat = [];
        if (width <= 0 || height <= 0 || width > MaxTextureDim || height > MaxTextureDim)
            return false;
        long pixels = (long)width * height;
        if (pixels > 1_048_576) // Cap per-texture float cache at 16 MB
            return false;

        string fmt = pixelFormat.Trim().ToUpperInvariant();
        if (fmt.StartsWith("EPixelFormat::", StringComparison.OrdinalIgnoreCase))
            fmt = fmt["EPixelFormat::".Length..].ToUpperInvariant();

        if (fmt is "TSF_RGBA32F" or "PF_A32B32G32R32F" or "RGBA32F")
        {
            if (payload.Length < pixels * 16)
                return false;
            rgbaFloat = new float[pixels * 4];
            for (int i = 0; i < pixels * 4; i++)
                rgbaFloat[i] = BitConverter.ToSingle(payload.Slice(i * 4, 4));
            return true;
        }
        if (fmt is "TSF_RGBA16F" or "PF_FLOATRGBA" or "RGBA16F")
        {
            if (payload.Length < pixels * 8)
                return false;
            rgbaFloat = new float[pixels * 4];
            for (int i = 0; i < pixels * 4; i++)
            {
                ushort bits = BinaryPrimitives.ReadUInt16LittleEndian(payload.Slice(i * 2, 2));
                rgbaFloat[i] = (float)BitConverter.UInt16BitsToHalf(bits);
            }
            return true;
        }
        return false;
    }

    private static Vector3[]? ReadVectorArray(IEnumerable<PropertyData> props, string name)
    {
        var arr = props.OfType<ArrayPropertyData>()
            .FirstOrDefault(p => p.Name?.Value?.Value?.Equals(name, StringComparison.OrdinalIgnoreCase) == true);
        if (arr?.Value is not { Length: > 0 })
            return null;

        var result = new Vector3[arr.Value.Length];
        for (int i = 0; i < arr.Value.Length; i++)
        {
            if (arr.Value[i] is VectorPropertyData vp)
                result[i] = new Vector3((float)vp.Value.X, (float)vp.Value.Y, (float)vp.Value.Z);
            else if (arr.Value[i] is StructPropertyData st && st.Value.Count > 0 && st.Value[0] is VectorPropertyData svp)
                result[i] = new Vector3((float)svp.Value.X, (float)svp.Value.Y, (float)svp.Value.Z);
            else
                return null;
        }
        return result;
    }

    private static Vector2[]? ReadVec2Array(IEnumerable<PropertyData> props, string name)
    {
        var arr = props.OfType<ArrayPropertyData>()
            .FirstOrDefault(p => p.Name?.Value?.Value?.Equals(name, StringComparison.OrdinalIgnoreCase) == true);
        if (arr?.Value is not { Length: > 0 })
            return null;

        var result = new Vector2[arr.Value.Length];
        for (int i = 0; i < arr.Value.Length; i++)
        {
            if (arr.Value[i] is Vector2DPropertyData v2)
                result[i] = new Vector2((float)v2.Value.X, (float)v2.Value.Y);
            else
                return null;
        }
        return result;
    }

    private static int[]? ReadIntArray(IEnumerable<PropertyData> props, string name)
    {
        var arr = props.OfType<ArrayPropertyData>()
            .FirstOrDefault(p => p.Name?.Value?.Value?.Equals(name, StringComparison.OrdinalIgnoreCase) == true);
        if (arr?.Value is not { Length: > 0 })
            return null;

        var result = new int[arr.Value.Length];
        for (int i = 0; i < arr.Value.Length; i++)
        {
            if (arr.Value[i] is IntPropertyData ip)
                result[i] = ip.Value;
            else if (arr.Value[i] is UInt32PropertyData up)
                result[i] = unchecked((int)up.Value);
            else
                return null;
        }
        return result;
    }
}
