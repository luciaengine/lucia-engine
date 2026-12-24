namespace GameEngine.UnrealConverter;

public sealed class ConversionOptions
{
    public string InputPath { get; set; } = "";
    public string OutputProjectDir { get; set; } = "";
    public string? AssetDbPath { get; set; }
    public List<string> SelectedScenes { get; } = [];
    public List<string> SelectedAssets { get; } = [];
    public bool ListOnly { get; set; }
    public bool JsonOutput { get; set; }
    public bool KeepProceduralUnbaked { get; set; } = true;
    public string UeVersion { get; set; } = "Auto"; // e.g. Auto, UE4_27, UE5_3, UE5_4, UE5_5
    public string? AesKeyHex { get; set; }
    public string? UsmapPath { get; set; }
    public string? OodleLibraryPath { get; set; }

    public static ConversionOptions Parse(string[] args)
    {
        var opts = new ConversionOptions();
        for (int i = 0; i < args.Length; i++)
        {
            string a = args[i];
            switch (a)
            {
                case "--list":
                case "--list-scenes":
                    opts.ListOnly = true;
                    if (i + 1 < args.Length && !args[i + 1].StartsWith("--"))
                        opts.InputPath = args[++i];
                    break;
                case "--input":
                case "--pkg":
                    if (i + 1 < args.Length) opts.InputPath = args[++i];
                    break;
                case "--project":
                case "--out":
                    if (i + 1 < args.Length) opts.OutputProjectDir = args[++i];
                    break;
                case "--scene":
                case "--umap":
                    if (i + 1 < args.Length) opts.SelectedScenes.Add(args[++i]);
                    break;
                case "--asset":
                    if (i + 1 < args.Length) opts.SelectedAssets.Add(args[++i]);
                    break;
                case "--assetdb":
                    if (i + 1 < args.Length) opts.AssetDbPath = args[++i];
                    break;
                case "--ue-version":
                    if (i + 1 < args.Length) opts.UeVersion = args[++i];
                    break;
                case "--aes":
                    if (i + 1 < args.Length) opts.AesKeyHex = args[++i];
                    break;
                case "--usmap":
                    if (i + 1 < args.Length) opts.UsmapPath = args[++i];
                    break;
                case "--oodle":
                    if (i + 1 < args.Length) opts.OodleLibraryPath = args[++i];
                    break;
                case "--no-bake":
                case "--unbaked":
                    opts.KeepProceduralUnbaked = true;
                    break;
                case "--json":
                    opts.JsonOutput = true;
                    break;
                default:
                    if (!a.StartsWith("--") && string.IsNullOrEmpty(opts.InputPath))
                        opts.InputPath = a;
                    break;
            }
        }
        return opts;
    }
}

public sealed record InventorySceneItem(string Name, string Path, string Kind);

public sealed record InventoryAssetItem(string Name, string Path, string Category, bool IsProcedural);

public sealed class InventoryResult
{
    public string SourceMode { get; set; } = "uncooked"; // uncooked | cooked | mixed
    public List<InventorySceneItem> Scenes { get; } = [];
    public List<InventoryAssetItem> Assets { get; } = [];
    public Dictionary<string, int> AssetCounts { get; } = new(StringComparer.Ordinal);
}

public sealed record OutputFileRecord(string Path, string Kind);

public sealed class SceneConversionReport
{
    public string Scene { get; set; } = "";
    public string Output { get; set; } = "";
    public int Entities { get; set; }
    public int ResolvedMeshes { get; set; }
    public int UnresolvedMeshes { get; set; }
    public int SeededMeshes { get; set; }
    public int UnbakedProceduralEntities { get; set; }
    public List<(string Kind, string Detail)> Dropped { get; } = [];
}

public sealed class ConversionSummary
{
    public bool Ok { get; set; }
    public string SourceMode { get; set; } = "uncooked";
    public List<OutputFileRecord> Outputs { get; } = [];
    public List<SceneConversionReport> Scenes { get; } = [];
    public int MaterialsGenerated { get; set; }
    public int ShaderGraphsGenerated { get; set; }
    public int ProceduralGraphsGenerated { get; set; }
    public int SplinesPreserved { get; set; }
    public int TerrainsPreserved { get; set; }
    public int TexturesCopied { get; set; }
    public int ModelsSeeded { get; set; }
    public int SkeletalMeshesConverted { get; set; }
    public int AnimationsConverted { get; set; }
    public int MorphTargetsPreserved { get; set; }
    public int GroomsConverted { get; set; }
    public int HumanoidDocumentsGenerated { get; set; }
    public int ParticleStacksGenerated { get; set; }
    public int TimelinesGenerated { get; set; }
    public int AudioClipsGenerated { get; set; }
    public int MetaSoundsSynthesized { get; set; }
    public List<(string Asset, string Kind, string Detail)> Diagnostics { get; } = [];
}
