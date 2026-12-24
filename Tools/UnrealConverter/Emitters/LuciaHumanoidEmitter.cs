using System.Numerics;
using System.Text.Json.Nodes;
using GameEngine.UnrealConverter.Math;
using GameEngine.UnrealConverter.Parsers;

namespace GameEngine.UnrealConverter.Emitters;

public sealed record MetaHumanImportResult(
    string HumanoidProjectPath,
    string? HumanoidRigPath,
    string? ScalpStrandsPath,
    string? BrowsStrandsPath,
    string? FaceAnimPath,
    string? RawDnaCopyPath,
    int MeshCount,
    int MorphTargetCount,
    int JointCount);

/// <summary>
/// Translates MetaHuman DNA (RigLogic DNA binary or cooked/uncooked UDNAAsset + paired
/// UGroomAsset hair/brows + facial expression clips + optional body skeletal mesh) into a
/// native, directly editable Lucia Humanoid Editor document (.humanoid GLB CharacterDocument)
/// with unbaked morph targets, FaceFeatures/FaceShape metadata, StrandGroom sidecars,
/// HumanoidRig bone map, and optional raw .dna / .faceanim.json sidecars.
/// </summary>
public static class LuciaHumanoidEmitter
{
    public static MetaHumanImportResult EmitFromDna(
        MetaHumanDnaData dna,
        string outputDir,
        string? baseNameOverride = null,
        IReadOnlyList<GroomStrandGroup>? grooms = null,
        IReadOnlyList<LuciaFaceClipDocument>? faceClips = null,
        IReadOnlyDictionary<string, byte[]>? embeddedTexturePngs = null,
        SkeletalPartGeometry[]? extraBodyParts = null)
    {
        Directory.CreateDirectory(outputDir);
        string baseName = SanitizeName(string.IsNullOrWhiteSpace(baseNameOverride) ? dna.Name : baseNameOverride);
        string humanoidPath = Path.Combine(outputDir, baseName + ".humanoid");

        // 1. Build skeleton hierarchy in glTF 2.0 RH meters
        int jointCount = dna.JointNames.Length;
        var bones = new List<SkeletonBoneData>(System.Math.Max(1, jointCount));
        if (jointCount == 0)
        {
            bones.Add(new SkeletonBoneData("root", -1, Vector3.Zero, Quaternion.Identity, Vector3.One));
        }
        else
        {
            for (int i = 0; i < jointCount; i++)
            {
                string jName = string.IsNullOrWhiteSpace(dna.JointNames[i]) ? $"Joint_{i}" : dna.JointNames[i];
                int parent = i < dna.JointParents.Length ? dna.JointParents[i] : -1;
                var rawT = i < dna.NeutralJointTranslations.Length ? dna.NeutralJointTranslations[i] : Vector3.Zero;
                var rawR = i < dna.NeutralJointRotationsDeg.Length ? dna.NeutralJointRotationsDeg[i] : Vector3.Zero;

                var tGltf = UnrealTransform.DnaYUpCmToGltf(rawT.X, rawT.Y, rawT.Z, dna.ZUp, dna.Meters);
                var rGltf = UnrealTransform.EulerDegToQuat(rawR.X, rawR.Y, rawR.Z);
                bones.Add(new SkeletonBoneData(jName, parent, tGltf, rGltf, Vector3.One));
            }
        }

        // 2. Convert DNA meshes -> unbaked skinned SkeletalPartGeometry with all blendshape targets
        var parts = new List<SkeletalPartGeometry>(dna.Meshes.Length + (extraBodyParts?.Length ?? 0));
        var materials = new List<EmbeddedMaterialStyle>();
        int totalMorphs = 0;

        for (int m = 0; m < dna.Meshes.Length; m++)
        {
            var dm = dna.Meshes[m];
            if (dm.Positions.Length == 0 || dm.TriangleIndices.Length < 3)
                continue;

            var posGltf = new Vector3[dm.Positions.Length];
            var nrmGltf = new Vector3[dm.Positions.Length];
            var sw4 = new SkinWeight4[dm.Positions.Length];

            for (int v = 0; v < dm.Positions.Length; v++)
            {
                var p = dm.Positions[v];
                posGltf[v] = UnrealTransform.DnaYUpCmToGltf(p.X, p.Y, p.Z, dna.ZUp, dna.Meters);
                var n = v < dm.Normals.Length ? dm.Normals[v] : Vector3.UnitY;
                nrmGltf[v] = UnrealTransform.DnaNormalToGltf(n.X, n.Y, n.Z, dna.ZUp);
                sw4[v] = PackSkinWeights(v < dm.SkinWeights.Length ? dm.SkinWeights[v] : ([0], [1f]));
            }

            var morphs = new List<MorphTargetData>(dm.BlendShapeTargets.Length);
            float scale = dna.Meters ? 1.0f : UnrealTransform.CmToMeters;
            foreach (var bst in dm.BlendShapeTargets)
            {
                var deltas = new MorphTargetDeltaData[bst.Deltas.Length];
                for (int k = 0; k < bst.Deltas.Length; k++)
                {
                    var d = bst.Deltas[k].Delta;
                    var dGltf = dna.ZUp
                        ? new Vector3(d.X * scale, d.Z * scale, -d.Y * scale)
                        : new Vector3(d.X * scale, d.Y * scale, d.Z * scale);
                    deltas[k] = new MorphTargetDeltaData(bst.Deltas[k].VertexIndex, dGltf, Vector3.Zero);
                }
                if (deltas.Length > 0)
                {
                    morphs.Add(new MorphTargetData(bst.ChannelName, deltas));
                    totalMorphs++;
                }
            }

            string partName = ClassifyHumanoidPartName(dm.Name, m);
            string matName = ClassifyMaterialName(partName);
            if (!materials.Any(x => x.Name.Equals(matName, StringComparison.OrdinalIgnoreCase)))
            {
                byte[]? texPng = null;
                if (embeddedTexturePngs is not null)
                {
                    embeddedTexturePngs.TryGetValue(matName, out texPng);
                    texPng ??= embeddedTexturePngs.TryGetValue(partName, out var p2) ? p2 : null;
                }
                materials.Add(DefaultMaterialStyleForPart(matName, texPng));
            }

            var indices = (int[])dm.TriangleIndices.Clone();
            parts.Add(new SkeletalPartGeometry(
                partName,
                posGltf,
                nrmGltf,
                dm.Uvs,
                sw4,
                [new MeshSectionData(matName, indices)],
                morphs.Count > 0 ? morphs.ToArray() : null));
        }

        if (extraBodyParts is { Length: > 0 })
            parts.AddRange(extraBodyParts);

        // 3. Emit sidecars next to <Name>.humanoid so HumanoidPanel::OpenFile auto-loads them
        string? scalpPath = null;
        string? browsPath = null;
        if (grooms is { Count: > 0 })
        {
            var scalpStrands = new List<Vector3[]>();
            var browStrands = new List<Vector3[]>();
            foreach (var g in grooms)
            {
                if (g.Role == GroomRole.Brows)
                    browStrands.AddRange(g.StrandsHumanoidCm);
                else
                    scalpStrands.AddRange(g.StrandsHumanoidCm);
            }

            if (scalpStrands.Count > 0)
            {
                var res = LuciaGroomEmitter.WriteGroom(
                    Path.Combine(outputDir, baseName),
                    new GroomStrandGroup(baseName + "_Hair", GroomRole.Scalp, scalpStrands.ToArray()));
                scalpPath = res.StrandsPath;
            }
            if (browStrands.Count > 0)
            {
                var res = LuciaGroomEmitter.WriteGroom(
                    Path.Combine(outputDir, baseName),
                    new GroomStrandGroup(baseName + "_Brows", GroomRole.Brows, browStrands.ToArray()));
                browsPath = res.StrandsPath;
            }
        }

        string? faceAnimPath = null;
        if (faceClips is { Count: > 0 })
        {
            faceAnimPath = Path.Combine(outputDir, baseName + ".faceanim.json");
            LuciaAnimationEmitter.WriteFaceAnimLibrary(faceAnimPath, faceClips);
        }

        string? rawDnaCopyPath = null;
        if (dna.RawDnaBytes is { Length: > 32 })
        {
            rawDnaCopyPath = Path.Combine(outputDir, baseName + ".dna");
            File.WriteAllBytes(rawDnaCopyPath, dna.RawDnaBytes);
        }

        string? rigPath = Path.Combine(outputDir, baseName + ".humanoidrig");
        if (!LuciaAnimationEmitter.TryWriteHumanoidRig(rigPath, bones))
            rigPath = null;

        // 4. Build editable Humanoid Editor asset.extras (exact HumanoidPanel::OpenFile + FaceFeatures schema)
        var extras = BuildHumanoidExtras(dna, scalpPath, browsPath, faceAnimPath, rawDnaCopyPath);

        var skelDoc = new SkeletalMeshDocument(
            baseName,
            bones.ToArray(),
            parts.ToArray(),
            materials.ToArray(),
            Animations: null,
            AssetExtras: extras);

        GltfEmitter.WriteSkeletalMeshGlb(humanoidPath, skelDoc);

        return new MetaHumanImportResult(
            humanoidPath,
            rigPath,
            scalpPath,
            browsPath,
            faceAnimPath,
            rawDnaCopyPath,
            parts.Count,
            totalMorphs,
            bones.Count);
    }

    /// <summary>
    /// Detects whether a skeletal mesh looks like a MetaHuman head/character (based on
    /// bone names such as FACIAL_L_Eye / FACIAL_C_Jaw, morph target naming, or asset name).
    /// </summary>
    public static bool LooksLikeMetaHumanSkeleton(string assetName, IReadOnlyList<SkeletonBoneData> bones, int morphTargetCount)
    {
        if (assetName.Contains("MetaHuman", StringComparison.OrdinalIgnoreCase) ||
            assetName.Contains("Face_Archetype", StringComparison.OrdinalIgnoreCase))
            return true;

        bool hasFacialEyeL = false, hasFacialEyeR = false, hasFacialPrefix = false;
        foreach (var b in bones)
        {
            if (b.Name.StartsWith("FACIAL_", StringComparison.OrdinalIgnoreCase))
                hasFacialPrefix = true;
            if (b.Name.Equals("FACIAL_L_Eye", StringComparison.OrdinalIgnoreCase))
                hasFacialEyeL = true;
            if (b.Name.Equals("FACIAL_R_Eye", StringComparison.OrdinalIgnoreCase))
                hasFacialEyeR = true;
        }
        return (hasFacialEyeL && hasFacialEyeR) || (hasFacialPrefix && morphTargetCount > 0);
    }

    /// <summary>
    /// Wraps an already-extracted MetaHuman skeletal mesh (when no standalone .dna file was present)
    /// into a directly editable .humanoid CharacterDocument with FaceFeatures + luciaProject extras.
    /// </summary>
    public static MetaHumanImportResult EmitFromSkeletalMesh(
        SkeletalMeshDocument skelDoc,
        string outputDir,
        IReadOnlyList<GroomStrandGroup>? grooms = null,
        IReadOnlyList<LuciaFaceClipDocument>? faceClips = null)
    {
        Directory.CreateDirectory(outputDir);
        string baseName = SanitizeName(skelDoc.Name);
        string humanoidPath = Path.Combine(outputDir, baseName + ".humanoid");

        string? scalpPath = null;
        string? browsPath = null;
        if (grooms is { Count: > 0 })
        {
            foreach (var g in grooms)
            {
                var res = LuciaGroomEmitter.WriteGroom(Path.Combine(outputDir, baseName), g);
                if (g.Role == GroomRole.Brows) browsPath = res.StrandsPath;
                else scalpPath = res.StrandsPath;
            }
        }

        string? faceAnimPath = null;
        if (faceClips is { Count: > 0 })
        {
            faceAnimPath = Path.Combine(outputDir, baseName + ".faceanim.json");
            LuciaAnimationEmitter.WriteFaceAnimLibrary(faceAnimPath, faceClips);
        }

        string? rigPath = Path.Combine(outputDir, baseName + ".humanoidrig");
        if (!LuciaAnimationEmitter.TryWriteHumanoidRig(rigPath, skelDoc.Bones))
            rigPath = null;

        var syntheticMeta = new MetaHumanDnaData(
            baseName, 2, 1, "Other", "Other", 25, false, true,
            skelDoc.Bones.Select(b => b.Name).ToArray(),
            skelDoc.Bones.Select(b => b.ParentIndex).ToArray(),
            [], [], [], [], [], []);

        var extras = BuildHumanoidExtras(syntheticMeta, scalpPath, browsPath, faceAnimPath, null);
        var wrapped = skelDoc with { AssetExtras = extras };
        GltfEmitter.WriteSkeletalMeshGlb(humanoidPath, wrapped);

        int morphs = skelDoc.Parts.Sum(p => p.MorphTargets?.Length ?? 0);
        return new MetaHumanImportResult(
            humanoidPath, rigPath, scalpPath, browsPath, faceAnimPath, null,
            skelDoc.Parts.Length, morphs, skelDoc.Bones.Length);
    }

    private static JsonObject BuildHumanoidExtras(
        MetaHumanDnaData dna,
        string? scalpPath,
        string? browsPath,
        string? faceAnimPath,
        string? rawDnaPath)
    {
        // Matches Packages/humanoid/Editor/HumanoidPanel.cpp::OpenFile (luciaProject v1),
        // FaceShape.h (luciaFace 7 weights), and FaceFeatures.h (faceFeatures).
        var luciaProject = new JsonObject
        {
            ["version"] = 1,
            ["visible"] = new JsonArray(true, true, true, true, true),
            ["clips"] = new JsonArray(true, false, false, false),
            ["hair"] = true,
            ["clothing"] = true,
            ["exposure"] = 1.0f,
            ["yaw"] = 0.0f,
            ["pitch"] = 0.0f,
            ["zoom"] = 1.0f,
            ["illustrated"] = false,
            ["gaze"] = new JsonArray(0.0f, 0.0f),
            ["view"] = "Face"
        };

        var faceFeatures = new JsonObject
        {
            ["showTeeth"] = true,
            ["preview"] = 0,
            ["jawOpen"] = 0.0f,
            ["wornDown"] = 0.0f,
            ["centralGap"] = 0.0f,
            ["upperArchWidth"] = 0.5f,
            ["upperIncisorHeight"] = 0.5f,
            ["lowerArchHeight"] = 0.5f,
            ["canineProminence"] = 0.5f,
            ["molarWidth"] = 0.5f,
            ["gumExposure"] = 0.0f,
            ["smileWidth"] = 0.0f,
            ["cornerLift"] = 0.0f,
            ["lowerTeeth"] = 0.0f,
            ["asymmetry"] = 0.0f,
            ["lipThinning"] = 0.0f,
            ["cheekLift"] = 0.0f,
            ["teethColor"] = new JsonArray(0.93f, 0.90f, 0.82f),
            ["teethRoughness"] = 0.22f,
            ["showEyelashes"] = true,
            ["lashLength"] = 0.5f,
            ["lashCurl"] = 0.5f,
            ["lashDensity"] = 0.65f,
            ["lashThickness"] = 0.45f,
            ["lowerLashes"] = 0.35f,
            ["lashColor"] = new JsonArray(0.10f, 0.08f, 0.07f),
            ["faceBalance"] = false,
            ["surfaceSmoothing"] = 0.0f,
            ["neckLength"] = 0.0f,
            ["neckWidth"] = 0.0f,
            ["headScale"] = 0.0f,
            ["headPitch"] = 0.0f,
            ["headYaw"] = 0.0f,
            ["headRoll"] = 0.0f,
            ["regions"] = new JsonArray(0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f)
        };

        var metaHuman = new JsonObject
        {
            ["schemaVersion"] = 1,
            ["name"] = dna.Name,
            ["dnaVersion"] = $"{dna.Generation}.{dna.Version}",
            ["archetype"] = dna.Archetype,
            ["gender"] = dna.Gender,
            ["age"] = dna.Age,
            ["guiControls"] = new JsonArray(dna.GuiControlNames.Select(c => (JsonNode)JsonValue.Create(c)!).ToArray()),
            ["rawControls"] = new JsonArray(dna.RawControlNames.Select(c => (JsonNode)JsonValue.Create(c)!).ToArray()),
            ["blendShapeChannels"] = new JsonArray(dna.BlendShapeChannelNames.Select(c => (JsonNode)JsonValue.Create(c)!).ToArray())
        };
        if (!string.IsNullOrWhiteSpace(scalpPath))
            metaHuman["scalpStrands"] = Path.GetFileName(scalpPath);
        if (!string.IsNullOrWhiteSpace(browsPath))
            metaHuman["browsStrands"] = Path.GetFileName(browsPath);
        if (!string.IsNullOrWhiteSpace(faceAnimPath))
            metaHuman["faceAnim"] = Path.GetFileName(faceAnimPath);
        if (!string.IsNullOrWhiteSpace(rawDnaPath))
            metaHuman["dnaSidecar"] = Path.GetFileName(rawDnaPath);

        return new JsonObject
        {
            ["luciaProject"] = luciaProject,
            ["faceFeatures"] = faceFeatures,
            ["luciaFace"] = new JsonArray(0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f),
            ["metaHuman"] = metaHuman
        };
    }

    private static SkinWeight4 PackSkinWeights((int[] JointIndices, float[] Weights) sw)
    {
        if (sw.JointIndices is null || sw.Weights is null || sw.JointIndices.Length == 0)
            return SkinWeight4.Rigid(0);
        int n = System.Math.Min(sw.JointIndices.Length, sw.Weights.Length);
        var pairs = new List<(int J, float W)>(n);
        for (int i = 0; i < n; i++)
            if (sw.Weights[i] > 1e-6f)
                pairs.Add((sw.JointIndices[i], sw.Weights[i]));
        if (pairs.Count == 0)
            return SkinWeight4.Rigid(0);
        pairs.Sort((a, b) => b.W.CompareTo(a.W));
        return new SkinWeight4(
            pairs.Count > 0 ? pairs[0].J : 0,
            pairs.Count > 1 ? pairs[1].J : 0,
            pairs.Count > 2 ? pairs[2].J : 0,
            pairs.Count > 3 ? pairs[3].J : 0,
            pairs.Count > 0 ? pairs[0].W : 1f,
            pairs.Count > 1 ? pairs[1].W : 0f,
            pairs.Count > 2 ? pairs[2].W : 0f,
            pairs.Count > 3 ? pairs[3].W : 0f);
    }

    private static string ClassifyHumanoidPartName(string rawName, int index)
    {
        string n = rawName.ToLowerInvariant();
        if (n.Contains("head")) return "Face";
        if (n.Contains("teeth")) return "Teeth";
        if (n.Contains("eyeleft") || n.Contains("eye_l") || n.Contains("left_eye")) return "Left eye";
        if (n.Contains("eyeright") || n.Contains("eye_r") || n.Contains("right_eye")) return "Right eye";
        if (n.Contains("eyelash")) return "Eyelashes";
        if (n.Contains("saliva") || n.Contains("cartilage")) return rawName;
        return index switch
        {
            0 => "Face",
            1 => "Teeth",
            2 => "Left eye",
            3 => "Right eye",
            _ => string.IsNullOrWhiteSpace(rawName) ? $"Part_{index}" : rawName
        };
    }

    private static string ClassifyMaterialName(string partName) => partName switch
    {
        "Face" => "Skin",
        "Teeth" => "Teeth",
        "Left eye" or "Right eye" => "Iris",
        "Eyelashes" => "Eyelashes",
        _ => partName
    };

    private static EmbeddedMaterialStyle DefaultMaterialStyleForPart(string matName, byte[]? png) => matName switch
    {
        "Skin" => new EmbeddedMaterialStyle("Skin", new Vector4(0.66f, 0.36f, 0.24f, 1.0f), 0f, 0.56f, png, DoubleSided: true),
        "Teeth" => new EmbeddedMaterialStyle("Teeth", new Vector4(0.93f, 0.90f, 0.82f, 1.0f), 0f, 0.22f, png, DoubleSided: true),
        "Iris" => new EmbeddedMaterialStyle("Iris", new Vector4(0.18f, 0.30f, 0.26f, 1.0f), 0f, 0.14f, png, DoubleSided: true),
        "Eyelashes" => new EmbeddedMaterialStyle("Eyelashes", new Vector4(0.10f, 0.08f, 0.07f, 1.0f), 0f, 0.65f, png, DoubleSided: true),
        _ => new EmbeddedMaterialStyle(matName, new Vector4(0.80f, 0.78f, 0.76f, 1.0f), 0f, 0.58f, png, DoubleSided: true)
    };

    private static string SanitizeName(string raw)
    {
        var sb = new System.Text.StringBuilder(raw.Length);
        foreach (char c in raw)
            sb.Append(char.IsLetterOrDigit(c) || c is '_' or '-' ? c : '_');
        return sb.Length > 0 ? sb.ToString() : "MetaHuman";
    }
}
