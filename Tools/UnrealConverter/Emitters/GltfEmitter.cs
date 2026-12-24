using System.Numerics;
using System.Text.Json.Nodes;
using SharpGLTF.Geometry;
using SharpGLTF.Geometry.VertexTypes;
using SharpGLTF.Materials;
using SharpGLTF.Memory;
using SharpGLTF.Scenes;
using SharpGLTF.Schema2;

namespace GameEngine.UnrealConverter.Emitters;

public sealed record MeshSectionData(
    string MaterialName,
    int[] Indices);

public sealed record StaticMeshGeometry(
    string Name,
    Vector3[] PositionsGltf,
    Vector3[] NormalsGltf,
    Vector2[] Uvs,
    MeshSectionData[] Sections,
    Vector4[]? TangentsGltf = null,
    Vector4[]? Colors = null,
    MorphTargetData[]? MorphTargets = null,
    Vector2[]? Uvs1 = null);

public readonly record struct SkinWeight4(
    int Joint0, int Joint1, int Joint2, int Joint3,
    float Weight0, float Weight1, float Weight2, float Weight3)
{
    public static SkinWeight4 Rigid(int joint) => new(joint, 0, 0, 0, 1f, 0f, 0f, 0f);

    public (int JointIndex, float Weight)[] ToNormalizedBindings(int maxJointCount)
    {
        Span<(int J, float W)> raw =
        [
            (Joint0, Weight0),
            (Joint1, Weight1),
            (Joint2, Weight2),
            (Joint3, Weight3)
        ];

        var list = new List<(int, float)>(4);
        float sum = 0f;
        for (int i = 0; i < raw.Length; i++)
        {
            if (raw[i].W > 1e-6f && raw[i].J >= 0 && raw[i].J < maxJointCount)
            {
                list.Add((raw[i].J, raw[i].W));
                sum += raw[i].W;
            }
        }

        if (list.Count == 0 || sum <= 1e-6f)
            return [(0, 1f)];

        // Deduplicate joint indices and renormalize to sum == 1.0
        var merged = new Dictionary<int, float>();
        foreach (var (j, w) in list)
            merged[j] = merged.GetValueOrDefault(j) + (w / sum);

        return merged
            .OrderByDescending(kv => kv.Value)
            .Take(4)
            .Select(kv => (kv.Key, kv.Value))
            .ToArray();
    }
}

public sealed record SkeletonBoneData(
    string Name,
    int ParentIndex,
    Vector3 LocalTranslationGltf,
    Quaternion LocalRotationGltf,
    Vector3 LocalScaleGltf);

public sealed record MorphTargetDeltaData(
    int VertexIndex,
    Vector3 PositionDeltaGltf,
    Vector3 NormalDeltaGltf);

public sealed record MorphTargetData(
    string Name,
    MorphTargetDeltaData[] Deltas,
    float DefaultWeight = 0f);

public sealed record EmbeddedMaterialStyle(
    string Name,
    Vector4 BaseColorFactor,
    float MetallicFactor = 0f,
    float RoughnessFactor = 0.58f,
    byte[]? BaseColorPng = null,
    bool DoubleSided = false);

public sealed record SkeletalPartGeometry(
    string Name,
    Vector3[] PositionsGltf,
    Vector3[] NormalsGltf,
    Vector2[] Uvs,
    SkinWeight4[] SkinWeights,
    MeshSectionData[] Sections,
    MorphTargetData[]? MorphTargets = null,
    Vector4[]? TangentsGltf = null);

public sealed record SkeletalAnimationTrackData(
    string Name,
    float Duration,
    Dictionary<int, Dictionary<float, Vector3>>? BoneTranslationsGltf = null,
    Dictionary<int, Dictionary<float, Quaternion>>? BoneRotationsGltf = null,
    Dictionary<int, Dictionary<float, Vector3>>? BoneScalesGltf = null);

public sealed record SkeletalMeshDocument(
    string Name,
    SkeletonBoneData[] Bones,
    SkeletalPartGeometry[] Parts,
    EmbeddedMaterialStyle[]? Materials = null,
    SkeletalAnimationTrackData[]? Animations = null,
    JsonObject? AssetExtras = null);

/// <summary>
/// Emits standard glTF 2.0 binary (.glb) models (both static and skinned with morph targets,
/// embedded textures, embedded animations, and custom asset.extras) using MIT SharpGLTF.Toolkit.
/// Positions and normals must already be in glTF RH meters with CCW triangle winding.
/// </summary>
public static class GltfEmitter
{
    public static void WriteStaticMeshGlb(
        string outputPath,
        StaticMeshGeometry mesh,
        IReadOnlyDictionary<string, LuciaMaterialDescriptor>? materialLookup = null,
        string? stageAssetsDir = null)
    {
        Directory.CreateDirectory(Path.GetDirectoryName(outputPath) ?? ".");

        var meshBuilder = new MeshBuilder<VertexPositionNormalTangent, VertexTexture1, VertexEmpty>(mesh.Name);
        var materials = new Dictionary<string, MaterialBuilder>(StringComparer.OrdinalIgnoreCase);

        var geomVerts = new VertexPositionNormalTangent[mesh.PositionsGltf.Length];
        var fullVerts = new VertexBuilder<VertexPositionNormalTangent, VertexTexture1, VertexEmpty>[mesh.PositionsGltf.Length];
        for (int v = 0; v < mesh.PositionsGltf.Length; v++)
        {
            var geom = MakeGeomVertex(mesh.PositionsGltf, mesh.NormalsGltf, mesh.TangentsGltf, v);
            geomVerts[v] = geom;
            var uv = v < mesh.Uvs.Length ? mesh.Uvs[v] : Vector2.Zero;
            fullVerts[v] = new VertexBuilder<VertexPositionNormalTangent, VertexTexture1, VertexEmpty>(
                geom, new VertexTexture1(uv));
        }

        for (int s = 0; s < mesh.Sections.Length; s++)
        {
            var sec = mesh.Sections[s];
            string matName = string.IsNullOrWhiteSpace(sec.MaterialName) ? $"Slot_{s}" : sec.MaterialName;
            if (!materials.TryGetValue(matName, out var matBuilder))
            {
                matBuilder = BuildMaterialBuilder(matName, materialLookup, stageAssetsDir);
                materials[matName] = matBuilder;
            }

            var prim = meshBuilder.UsePrimitive(matBuilder);
            int triCount = sec.Indices.Length / 3;
            for (int t = 0; t < triCount; t++)
            {
                int i0 = sec.Indices[t * 3];
                int i1 = sec.Indices[t * 3 + 1];
                int i2 = sec.Indices[t * 3 + 2];
                if ((uint)i0 >= (uint)fullVerts.Length ||
                    (uint)i1 >= (uint)fullVerts.Length ||
                    (uint)i2 >= (uint)fullVerts.Length)
                    continue;

                prim.AddTriangle(fullVerts[i0], fullVerts[i1], fullVerts[i2]);
            }
        }

        var meshTargetNames = new Dictionary<string, (string[] Names, float[] Weights)>(StringComparer.Ordinal);
        if (AttachMorphTargets(meshBuilder, geomVerts, mesh.MorphTargets, out var targetInfo))
            meshTargetNames[mesh.Name] = targetInfo;

        var scene = new SceneBuilder(mesh.Name);
        scene.AddRigidMesh(meshBuilder, Matrix4x4.Identity);
        var model = scene.ToGltf2();
        StampMeshMorphTargets(model, meshTargetNames);
        model.SaveGLB(outputPath);
    }

    private static MaterialBuilder BuildMaterialBuilder(
        string matName,
        IReadOnlyDictionary<string, LuciaMaterialDescriptor>? materialLookup,
        string? stageAssetsDir)
    {
        LuciaMaterialDescriptor? desc = ResolveMaterialDescriptor(matName, materialLookup);
        if (desc is null)
        {
            return new MaterialBuilder(matName)
                .WithMetallicRoughnessShader()
                .WithBaseColor(new Vector4(0.8f, 0.8f, 0.8f, 1.0f))
                .WithMetallicRoughness(0.0f, 0.6f);
        }

        bool hasRoughMap = desc.Textures.ContainsKey("metallicRoughnessMap");
        float rough = hasRoughMap ? 1.0f : desc.Roughness;
        float metal = desc.Metallic;

        var bc = desc.BaseColor is { Length: >= 4 }
            ? new Vector4(desc.BaseColor[0], desc.BaseColor[1], desc.BaseColor[2], desc.BaseColor[3])
            : Vector4.One;

        var mb = new MaterialBuilder(matName)
            .WithMetallicRoughnessShader()
            .WithBaseColor(bc)
            .WithMetallicRoughness(metal, rough)
            .WithDoubleSide(desc.DoubleSided);

        if (desc.AlphaMode.Equals("Mask", StringComparison.OrdinalIgnoreCase))
            mb.WithAlpha(SharpGLTF.Materials.AlphaMode.MASK, desc.AlphaCutoff);
        else if (desc.AlphaMode.Equals("Blend", StringComparison.OrdinalIgnoreCase))
            mb.WithAlpha(SharpGLTF.Materials.AlphaMode.BLEND);

        if (!string.IsNullOrEmpty(stageAssetsDir))
        {
            TryAttachTexture(mb, KnownChannel.BaseColor, desc, "albedoMap", stageAssetsDir);
            TryAttachTexture(mb, KnownChannel.Normal, desc, "normalMap", stageAssetsDir);
            TryAttachTexture(mb, KnownChannel.MetallicRoughness, desc, "metallicRoughnessMap", stageAssetsDir);
            TryAttachTexture(mb, KnownChannel.Occlusion, desc, "aoMap", stageAssetsDir);
            TryAttachTexture(mb, KnownChannel.Emissive, desc, "emissiveMap", stageAssetsDir);
        }

        return mb;
    }

    private static LuciaMaterialDescriptor? ResolveMaterialDescriptor(
        string matName,
        IReadOnlyDictionary<string, LuciaMaterialDescriptor>? lookup)
    {
        if (lookup is null || lookup.Count == 0 || string.IsNullOrWhiteSpace(matName))
            return null;
        if (lookup.TryGetValue(matName, out var exact))
            return exact;

        // Strip trailing DCC numeric suffixes (e.g. MI_Hemlock_Bark_003 -> MI_Hemlock_Bark)
        string stripped = StripTrailingNumericSuffix(matName);
        if (lookup.TryGetValue(stripped, out var strippedExact))
            return strippedExact;

        if (lookup.TryGetValue("MI_" + stripped, out var miPrefixed))
            return miPrefixed;
        if (stripped.StartsWith("M_", StringComparison.OrdinalIgnoreCase) &&
            lookup.TryGetValue("MI_" + stripped[2..], out var miReplaced))
            return miReplaced;

        // Fallback: suffix/substring match when slot names drop prefixes or add _Inst/_Mat
        string norm = stripped.Replace("_Inst", "", StringComparison.OrdinalIgnoreCase)
            .Replace("_Mat", "", StringComparison.OrdinalIgnoreCase);
        foreach (var kv in lookup)
        {
            if (kv.Key.Equals(norm, StringComparison.OrdinalIgnoreCase) ||
                kv.Key.EndsWith("_" + norm, StringComparison.OrdinalIgnoreCase) ||
                norm.EndsWith("_" + kv.Key, StringComparison.OrdinalIgnoreCase))
                return kv.Value;
        }
        return null;
    }

    private static string StripTrailingNumericSuffix(string s)
    {
        int i = s.Length - 1;
        while (i >= 0 && char.IsDigit(s[i]))
            i--;
        if (i < s.Length - 1 && i > 0 && (s[i] == '_' || s[i] == '.'))
            return s[..i];
        return s;
    }

    private static void TryAttachTexture(
        MaterialBuilder mb,
        KnownChannel channel,
        LuciaMaterialDescriptor desc,
        string slotKey,
        string stageAssetsDir)
    {
        if (!desc.Textures.TryGetValue(slotKey, out var relPath) || string.IsNullOrWhiteSpace(relPath))
            return;
        string absPath = Path.Combine(stageAssetsDir, relPath);
        if (!File.Exists(absPath))
            return;
        try
        {
            var info = new FileInfo(absPath);
            // Guard against corrupt or unexpectedly huge files; normal <= 2K PNGs are 0.1-8 MB
            if (info.Length < 16 || info.Length > 32 * 1024 * 1024)
                return;
            byte[] bytes = File.ReadAllBytes(absPath);
            mb.WithChannelImage(channel, new MemoryImage(bytes));
        }
        catch
        {
            // Keep material valid even if one texture image cannot be embedded
        }
    }

    /// <summary>
    /// Builds and writes a complete self-contained binary glTF 2.0 (.glb or .humanoid)
    /// containing skinned meshes, skeleton hierarchy, morph targets (with extras.targetNames),
    /// embedded PNG textures, optional skeletal animation tracks, and optional asset.extras.
    /// </summary>
    public static void WriteSkeletalMeshGlb(string outputPath, SkeletalMeshDocument doc)
    {
        Directory.CreateDirectory(Path.GetDirectoryName(outputPath) ?? ".");
        byte[] bytes = BuildSkeletalMeshGlbBytes(doc);
        File.WriteAllBytes(outputPath, bytes);
    }

    public static byte[] BuildSkeletalMeshGlbBytes(SkeletalMeshDocument doc)
    {
        var scene = new SceneBuilder(doc.Name);

        // 1. Build joint hierarchy (guarantee at least one root joint for valid skinning)
        var bones = doc.Bones.Length > 0
            ? doc.Bones
            : [new SkeletonBoneData("root", -1, Vector3.Zero, Quaternion.Identity, Vector3.One)];

        var jointNodes = new NodeBuilder[bones.Length];
        for (int i = 0; i < bones.Length; i++)
        {
            var b = bones[i];
            var node = new NodeBuilder(string.IsNullOrWhiteSpace(b.Name) ? $"Bone_{i}" : b.Name);
            var rot = b.LocalRotationGltf.LengthSquared() > 1e-12f
                ? Quaternion.Normalize(b.LocalRotationGltf)
                : Quaternion.Identity;
            var scl = b.LocalScaleGltf.LengthSquared() > 1e-12f ? b.LocalScaleGltf : Vector3.One;
            node.WithLocalTranslation(b.LocalTranslationGltf)
                .WithLocalRotation(rot)
                .WithLocalScale(scl);
            jointNodes[i] = node;
        }

        for (int i = 0; i < bones.Length; i++)
        {
            int parent = bones[i].ParentIndex;
            if (parent >= 0 && parent < bones.Length && parent != i)
                jointNodes[parent].AddNode(jointNodes[i]);
            else
                scene.AddNode(jointNodes[i]);
        }

        // 2. Attach optional embedded skeletal animation tracks onto the joint nodes
        if (doc.Animations is { Length: > 0 })
        {
            foreach (var anim in doc.Animations)
            {
                string trackName = string.IsNullOrWhiteSpace(anim.Name) ? "Clip" : anim.Name;
                if (anim.BoneTranslationsGltf is not null)
                {
                    foreach (var (boneIdx, keys) in anim.BoneTranslationsGltf)
                    {
                        if ((uint)boneIdx < (uint)jointNodes.Length && keys.Count > 0)
                            jointNodes[boneIdx].WithLocalTranslation(trackName, keys);
                    }
                }
                if (anim.BoneRotationsGltf is not null)
                {
                    foreach (var (boneIdx, keys) in anim.BoneRotationsGltf)
                    {
                        if ((uint)boneIdx < (uint)jointNodes.Length && keys.Count > 0)
                            jointNodes[boneIdx].WithLocalRotation(trackName, keys);
                    }
                }
                if (anim.BoneScalesGltf is not null)
                {
                    foreach (var (boneIdx, keys) in anim.BoneScalesGltf)
                    {
                        if ((uint)boneIdx < (uint)jointNodes.Length && keys.Count > 0)
                            jointNodes[boneIdx].WithLocalScale(trackName, keys);
                    }
                }
            }
        }

        // 3. Build shared MaterialBuilder map (with optional embedded PNG base color images)
        var materials = new Dictionary<string, MaterialBuilder>(StringComparer.OrdinalIgnoreCase);
        if (doc.Materials is not null)
        {
            foreach (var m in doc.Materials)
            {
                var mb = new MaterialBuilder(m.Name)
                    .WithMetallicRoughnessShader()
                    .WithBaseColor(m.BaseColorFactor)
                    .WithMetallicRoughness(m.MetallicFactor, m.RoughnessFactor)
                    .WithDoubleSide(m.DoubleSided);
                if (m.BaseColorPng is { Length: > 8 })
                {
                    var img = new MemoryImage(m.BaseColorPng);
                    mb.WithChannelImage(KnownChannel.BaseColor, img);
                }
                materials[m.Name] = mb;
            }
        }

        // 4. Build each skinned mesh part + morph targets
        var meshTargetNames = new Dictionary<string, (string[] Names, float[] Weights)>(StringComparer.Ordinal);
        foreach (var part in doc.Parts)
        {
            if (part.PositionsGltf.Length == 0 || part.Sections.Length == 0)
                continue;

            var meshBuilder = new MeshBuilder<VertexPositionNormalTangent, VertexTexture1, VertexJoints4>(part.Name);

            // Cache exact VertexPositionNormalTangent per source vertex index so morph target deltas match cleanly
            var geomVerts = new VertexPositionNormalTangent[part.PositionsGltf.Length];
            var fullVerts = new VertexBuilder<VertexPositionNormalTangent, VertexTexture1, VertexJoints4>[part.PositionsGltf.Length];
            for (int v = 0; v < part.PositionsGltf.Length; v++)
            {
                var geom = MakeGeomVertex(part.PositionsGltf, part.NormalsGltf, part.TangentsGltf, v);
                geomVerts[v] = geom;
                var uv = v < part.Uvs.Length ? part.Uvs[v] : Vector2.Zero;
                var sw = v < part.SkinWeights.Length ? part.SkinWeights[v] : SkinWeight4.Rigid(0);
                var bindings = sw.ToNormalizedBindings(bones.Length);
                var skin = new VertexJoints4(bindings);
                fullVerts[v] = new VertexBuilder<VertexPositionNormalTangent, VertexTexture1, VertexJoints4>(
                    geom, new VertexTexture1(uv), skin);
            }

            bool addedAnyTri = false;
            for (int s = 0; s < part.Sections.Length; s++)
            {
                var sec = part.Sections[s];
                string matName = string.IsNullOrWhiteSpace(sec.MaterialName) ? $"{part.Name}_Slot_{s}" : sec.MaterialName;
                if (!materials.TryGetValue(matName, out var matBuilder))
                {
                    matBuilder = new MaterialBuilder(matName)
                        .WithMetallicRoughnessShader()
                        .WithBaseColor(new Vector4(0.82f, 0.78f, 0.75f, 1.0f))
                        .WithMetallicRoughness(0.0f, 0.58f);
                    materials[matName] = matBuilder;
                }

                var prim = meshBuilder.UsePrimitive(matBuilder);
                int triCount = sec.Indices.Length / 3;
                for (int t = 0; t < triCount; t++)
                {
                    int i0 = sec.Indices[t * 3];
                    int i1 = sec.Indices[t * 3 + 1];
                    int i2 = sec.Indices[t * 3 + 2];
                    if ((uint)i0 >= (uint)fullVerts.Length ||
                        (uint)i1 >= (uint)fullVerts.Length ||
                        (uint)i2 >= (uint)fullVerts.Length)
                        continue;

                    prim.AddTriangle(fullVerts[i0], fullVerts[i1], fullVerts[i2]);
                    addedAnyTri = true;
                }
            }

            if (!addedAnyTri)
                continue;

            // Attach unbaked morph targets / blendshapes
            if (AttachMorphTargets(meshBuilder, geomVerts, part.MorphTargets, out var targetInfo))
                meshTargetNames[part.Name] = targetInfo;

            scene.AddSkinnedMesh(meshBuilder, Matrix4x4.Identity, jointNodes);
        }

        var settings = SceneBuilderSchema2Settings.Default;
        var model = scene.ToGltf2(settings);

        // Stamp mesh targetNames & default morph weights onto Schema2 meshes
        StampMeshMorphTargets(model, meshTargetNames);

        // Stamp asset.extras (e.g., luciaProject, faceFeatures, luciaFace, metaHuman)
        if (doc.AssetExtras is not null)
        {
            model.Asset.Extras = doc.AssetExtras.DeepClone();
        }

        using var ms = new MemoryStream();
        model.WriteGLB(ms);
        return ms.ToArray();
    }

    private static bool AttachMorphTargets<TvM, TvS>(
        MeshBuilder<VertexPositionNormalTangent, TvM, TvS> meshBuilder,
        VertexPositionNormalTangent[] geomVerts,
        MorphTargetData[]? morphTargets,
        out (string[] Names, float[] Weights) targetInfo)
        where TvM : struct, IVertexMaterial
        where TvS : struct, IVertexSkinning
    {
        targetInfo = ([], []);
        if (morphTargets is not { Length: > 0 } || geomVerts.Length == 0)
            return false;

        var names = new List<string>(morphTargets.Length);
        var weights = new List<float>(morphTargets.Length);
        int targetSlot = 0;
        foreach (var mt in morphTargets)
        {
            if (mt.Deltas.Length == 0)
                continue;
            var morphBuilder = meshBuilder.UseMorphTarget(targetSlot);
            bool anyDelta = false;
            foreach (var d in mt.Deltas)
            {
                if ((uint)d.VertexIndex >= (uint)geomVerts.Length)
                    continue;
                if (d.PositionDeltaGltf.LengthSquared() < 1e-12f &&
                    d.NormalDeltaGltf.LengthSquared() < 1e-12f)
                    continue;
                var delta = new VertexGeometryDelta(d.PositionDeltaGltf, d.NormalDeltaGltf, Vector3.Zero);
                morphBuilder.SetVertexDelta(geomVerts[d.VertexIndex], delta);
                anyDelta = true;
            }
            if (!anyDelta)
            {
                // Keep target index aligned with targetNames even if deltas are subtle
                morphBuilder.SetVertexDelta(geomVerts[0], new VertexGeometryDelta(new Vector3(0, 1e-6f, 0), Vector3.Zero, Vector3.Zero));
            }
            names.Add(mt.Name);
            weights.Add(mt.DefaultWeight);
            targetSlot++;
        }

        if (names.Count == 0)
            return false;

        meshBuilder.Extras = new JsonObject
        {
            ["targetNames"] = new JsonArray(names.Select(n => (JsonNode)JsonValue.Create(n)!).ToArray())
        };
        targetInfo = (names.ToArray(), weights.ToArray());
        return true;
    }

    private static void StampMeshMorphTargets(
        ModelRoot model,
        IReadOnlyDictionary<string, (string[] Names, float[] Weights)> meshTargetNames)
    {
        foreach (var lm in model.LogicalMeshes)
        {
            if (lm.Name is not null && meshTargetNames.TryGetValue(lm.Name, out var info))
            {
                var extras = lm.Extras as JsonObject ?? new JsonObject();
                extras["targetNames"] = new JsonArray(info.Names.Select(n => (JsonNode)JsonValue.Create(n)!).ToArray());
                lm.Extras = extras;
                lm.SetMorphWeights(SharpGLTF.Transforms.SparseWeight8.Create(info.Weights));
            }
        }
    }

    private static VertexPositionNormalTangent MakeGeomVertex(
        Vector3[] positions, Vector3[] normals, Vector4[]? tangents, int idx)
    {
        var pos = positions[idx];
        var nrm = idx < normals.Length ? normals[idx] : Vector3.UnitY;
        nrm = nrm.LengthSquared() < 1e-8f ? Vector3.UnitY : Vector3.Normalize(nrm);

        Vector4 tan;
        if (tangents is not null && idx < tangents.Length)
        {
            tan = tangents[idx];
            var t3 = new Vector3(tan.X, tan.Y, tan.Z);
            if (t3.LengthSquared() < 1e-8f)
                tan = DefaultTangent(nrm);
            else
            {
                t3 = Vector3.Normalize(t3);
                tan = new Vector4(t3.X, t3.Y, t3.Z, tan.W < 0f ? -1f : 1f);
            }
        }
        else
        {
            tan = DefaultTangent(nrm);
        }

        return new VertexPositionNormalTangent(pos, nrm, tan);
    }

    private static Vector4 DefaultTangent(Vector3 n)
    {
        var up = MathF.Abs(n.Y) < 0.99f ? Vector3.UnitY : Vector3.UnitX;
        var t = Vector3.Normalize(Vector3.Cross(up, n));
        return new Vector4(t.X, t.Y, t.Z, 1f);
    }
}
