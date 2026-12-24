using System.Numerics;
using System.Text;
using System.Text.Json;

namespace GameEngine.UnrealConverter.Emitters;

public enum GroomRole
{
    Scalp,
    Brows,
    Eyelashes,
    Beard,
    Other
}

public sealed record GroomStrandGroup(
    string Name,
    GroomRole Role,
    Vector3[][] StrandsHumanoidCm,
    float HairWidthCm = 0.01f,
    Vector3? BaseColorLinear = null);

/// <summary>
/// Emits Lucia Humanoid Editor StrandGroom binary files (.hair.strands / .brows.strands)
/// matching Packages/humanoid/Editor/StrandGroom.h::Load verbatim:
///   repeated { uint16_t pointCount (>=2), float32[3] xyz * pointCount } in Y-up centimeters.
/// Also emits a companion .groom.json metadata file preserving width, role, and tint.
/// </summary>
public static class LuciaGroomEmitter
{
    private static readonly JsonSerializerOptions PrettyJson = new() { WriteIndented = true };

    public static GroomRole ClassifyRole(string assetOrGroupName)
    {
        string n = assetOrGroupName.ToLowerInvariant();
        if (n.Contains("brow") || n.Contains("eyebrow"))
            return GroomRole.Brows;
        if (n.Contains("lash") || n.Contains("eyelash"))
            return GroomRole.Eyelashes;
        if (n.Contains("beard") || n.Contains("mustache") || n.Contains("moustache") || n.Contains("stubble") || n.Contains("fuzz"))
            return GroomRole.Beard;
        return GroomRole.Scalp;
    }

    public static string SidecarExtensionForRole(GroomRole role) => role switch
    {
        GroomRole.Brows => ".brows.strands",
        _ => ".hair.strands"
    };

    /// <summary>
    /// Serializes strands directly to the StrandGroom::Load binary wire format.
    /// Rejects invalid/non-finite or degenerate (&lt;2 point) strands cleanly.
    /// </summary>
    public static byte[] EncodeStrandGroomBinary(IReadOnlyList<Vector3[]> strandsHumanoidCm)
    {
        using var ms = new MemoryStream();
        using var bw = new BinaryWriter(ms, Encoding.UTF8, leaveOpen: true);

        foreach (var strand in strandsHumanoidCm)
        {
            if (strand is null || strand.Length < 2)
                continue;
            int count = System.Math.Min(strand.Length, ushort.MaxValue);
            bool valid = true;
            for (int i = 0; i < count; i++)
            {
                var p = strand[i];
                if (!float.IsFinite(p.X) || !float.IsFinite(p.Y) || !float.IsFinite(p.Z) ||
                    p.Length() >= 9999.0f)
                {
                    valid = false;
                    break;
                }
            }
            if (!valid)
                continue;

            bw.Write((ushort)count);
            for (int i = 0; i < count; i++)
            {
                bw.Write(strand[i].X);
                bw.Write(strand[i].Y);
                bw.Write(strand[i].Z);
            }
        }

        bw.Flush();
        return ms.ToArray();
    }

    public static (string StrandsPath, string MetadataPath, int StrandCount, int PointCount) WriteGroom(
        string outputBasePathWithoutExt,
        GroomStrandGroup group)
    {
        string ext = SidecarExtensionForRole(group.Role);
        string strandsPath = outputBasePathWithoutExt + ext;
        string metaPath = outputBasePathWithoutExt + ".groom.json";
        Directory.CreateDirectory(Path.GetDirectoryName(strandsPath) ?? ".");

        byte[] binary = EncodeStrandGroomBinary(group.StrandsHumanoidCm);
        File.WriteAllBytes(strandsPath, binary);

        int validStrands = 0;
        int totalPoints = 0;
        foreach (var s in group.StrandsHumanoidCm)
        {
            if (s is { Length: >= 2 })
            {
                validStrands++;
                totalPoints += s.Length;
            }
        }

        var meta = new Dictionary<string, object>
        {
            ["schemaVersion"] = 1,
            ["name"] = group.Name,
            ["role"] = group.Role.ToString().ToLowerInvariant(),
            ["strandsFile"] = Path.GetFileName(strandsPath),
            ["strandCount"] = validStrands,
            ["pointCount"] = totalPoints,
            ["hairWidthCm"] = group.HairWidthCm,
            ["baseColor"] = group.BaseColorLinear is Vector3 c
                ? new[] { c.X, c.Y, c.Z }
                : new[] { 0.235f, 0.133f, 0.098f }
        };
        File.WriteAllText(metaPath, JsonSerializer.Serialize(meta, PrettyJson), new UTF8Encoding(false));

        return (strandsPath, metaPath, validStrands, totalPoints);
    }
}
