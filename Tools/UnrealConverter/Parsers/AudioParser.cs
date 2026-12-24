using System.Buffers.Binary;
using CUE4Parse.UE4.Assets.Exports.MetaSound;
using CUE4Parse.UE4.Assets.Exports.Sound;
using GameEngine.UnrealConverter.Emitters;
using UAssetAPI;
using UAssetAPI.ExportTypes;
using UAssetAPI.PropertyTypes.Objects;
using UAssetAPI.PropertyTypes.Structs;

namespace GameEngine.UnrealConverter.Parsers;

public sealed record DecodedSoundWaveResult(
    byte[] FileBytes,
    string Extension, // ".wav" | ".ogg"
    string? Diagnostic = null);

/// <summary>
/// Extracts Unreal Engine USoundWave (raw WAV/PCM16 or OGG Vorbis) and basic MetaSounds
/// (UMetaSoundSource / FMetasoundFrontendDocument) from both cooked CUE4Parse archives
/// and uncooked UAssetAPI packages. Proprietary codec-locked audio formats (e.g. BINKA)
/// are reported cleanly in diagnostics without failing conversion.
/// </summary>
public static class AudioParser
{
    public static readonly byte[] UncookedPcmMagic = [(byte)'L', (byte)'P', (byte)'C', (byte)'M'];

    private static readonly string[] SupportedMetaSoundNodes =
    [
        "Sine", "Saw", "Square", "Triangle", "WhiteNoise", "PinkNoise", "Noise",
        "AD Envelope", "ADSR", "Envelope", "LowPass", "Biquad", "Filter",
        "Gain", "Multiply", "Add", "Mix", "WavePlayer", "Input", "Output", "Trigger"
    ];

    public static DecodedSoundWaveResult? ExtractCookedSoundWave(USoundWave sw)
    {
        int sampleRate = 48000;
        int channels = 1;
        if (sw.TryGetValue(out int sr, "__SampleRate") || sw.TryGetValue(out sr, "SampleRate"))
            if (sr >= 8000) sampleRate = sr;
        if (sw.TryGetValue(out int ch, "NumChannels"))
            if (ch is 1 or 2) channels = ch;

        // 1. Check uncompressed editor RawData
        if (sw.RawData?.Data is { Length: > 16 } raw)
        {
            if (LuciaAudioEmitter.IsWavBytes(raw))
                return new DecodedSoundWaveResult(raw, ".wav");
            if (LuciaAudioEmitter.IsOggBytes(raw))
                return new DecodedSoundWaveResult(raw, ".ogg");
            return new DecodedSoundWaveResult(LuciaAudioEmitter.WrapRawPcm16BytesAsWav(raw, sampleRate, channels), ".wav");
        }

        // 2. Check CompressedFormatData (OGG / WAV / PCM)
        if (sw.CompressedFormatData?.Formats is { Count: > 0 } formats)
        {
            foreach (var kv in formats)
            {
                string fmtKey = kv.Key.Text ?? "";
                byte[]? data = kv.Value?.Data;
                if (data is null || data.Length < 8) continue;

                if (LuciaAudioEmitter.IsWavBytes(data))
                    return new DecodedSoundWaveResult(data, ".wav");
                if (LuciaAudioEmitter.IsOggBytes(data) || fmtKey.Contains("OGG", StringComparison.OrdinalIgnoreCase))
                    return new DecodedSoundWaveResult(data, ".ogg");
                if (fmtKey.Contains("PCM", StringComparison.OrdinalIgnoreCase) && !fmtKey.Contains("ADPCM", StringComparison.OrdinalIgnoreCase))
                    return new DecodedSoundWaveResult(LuciaAudioEmitter.WrapRawPcm16BytesAsWav(data, sampleRate, channels), ".wav");

                return new DecodedSoundWaveResult([], ".wav",
                    $"SoundWave '{sw.Name}' uses unsupported cooked audio codec '{fmtKey}'.");
            }
        }

        // 3. Check RunningPlatformData streamed chunks
        if (sw.RunningPlatformData?.Chunks is { Length: > 0 } chunks)
        {
            string fmt = sw.RunningPlatformData.AudioFormat.Text ?? "";
            using var ms = new MemoryStream();
            foreach (var c in chunks)
            {
                if (c.BulkData?.Data is { Length: > 0 } chunkData)
                {
                    int len = c.AudioDataSize > 0 && c.AudioDataSize <= chunkData.Length ? c.AudioDataSize : chunkData.Length;
                    ms.Write(chunkData, 0, len);
                }
            }
            byte[] joined = ms.ToArray();
            if (joined.Length >= 8)
            {
                if (LuciaAudioEmitter.IsWavBytes(joined))
                    return new DecodedSoundWaveResult(joined, ".wav");
                if (LuciaAudioEmitter.IsOggBytes(joined) || fmt.Contains("OGG", StringComparison.OrdinalIgnoreCase))
                    return new DecodedSoundWaveResult(joined, ".ogg");
                if (fmt.Contains("PCM", StringComparison.OrdinalIgnoreCase) && !fmt.Contains("ADPCM", StringComparison.OrdinalIgnoreCase))
                    return new DecodedSoundWaveResult(LuciaAudioEmitter.WrapRawPcm16BytesAsWav(joined, sampleRate, channels), ".wav");

                return new DecodedSoundWaveResult([], ".wav",
                    $"Streamed SoundWave '{sw.Name}' uses unsupported codec '{fmt}'.");
            }
        }

        return null;
    }

    public static byte[] EncodeUncookedPcm16Bulk(int sampleRate, int channels, byte[] pcm16Bytes)
    {
        using var ms = new MemoryStream(12 + pcm16Bytes.Length);
        using var bw = new BinaryWriter(ms);
        bw.Write(UncookedPcmMagic);
        bw.Write(sampleRate);
        bw.Write(channels);
        bw.Write(pcm16Bytes);
        bw.Flush();
        return ms.ToArray();
    }

    public static DecodedSoundWaveResult? ExtractUncookedSoundWave(UAsset asset, NormalExport swExport)
    {
        int sampleRate = ReadIntProp(swExport, "SampleRate", 48000);
        int channels = System.Math.Clamp(ReadIntProp(swExport, "NumChannels", 1), 1, 2);

        if (swExport.Extras is not { Length: >= 12 } extras)
            return null;

        // 1. Embedded RIFF/WAVE header
        int wavOff = FindAscii(extras, "RIFF");
        if (wavOff >= 0 && wavOff + 12 <= extras.Length &&
            LuciaAudioEmitter.IsWavBytes(extras.AsSpan(wavOff)))
        {
            uint riffSize = BinaryPrimitives.ReadUInt32LittleEndian(extras.AsSpan(wavOff + 4, 4));
            int total = (int)System.Math.Min((long)extras.Length - wavOff, (long)riffSize + 8);
            return new DecodedSoundWaveResult(extras[wavOff..(wavOff + total)], ".wav");
        }

        // 2. Embedded OggS stream
        int oggOff = FindAscii(extras, "OggS");
        if (oggOff >= 0)
            return new DecodedSoundWaveResult(extras[oggOff..], ".ogg");

        // 3. Clean-room LPCM bulk blob
        int pcmOff = FindBytes(extras, UncookedPcmMagic);
        if (pcmOff >= 0 && pcmOff + 12 < extras.Length)
        {
            int sr = BinaryPrimitives.ReadInt32LittleEndian(extras.AsSpan(pcmOff + 4, 4));
            int ch = BinaryPrimitives.ReadInt32LittleEndian(extras.AsSpan(pcmOff + 8, 4));
            byte[] pcm = extras[(pcmOff + 12)..];
            return new DecodedSoundWaveResult(
                LuciaAudioEmitter.WrapRawPcm16BytesAsWav(pcm, sr > 0 ? sr : sampleRate, ch is 1 or 2 ? ch : channels),
                ".wav");
        }

        return null;
    }

    public static MetaSoundGraphDocument? ExtractCookedMetaSound(UMetaSoundSource ms, string assetName)
    {
        var nodes = new List<MetaSoundNodeDesc>();
        var edges = new List<MetaSoundEdgeDesc>();
        var diagnostics = new List<string>();

        var doc = ms.RootMetasoundDocument;
        if (doc?.RootGraph?.PagedGraphs is { Length: > 0 } paged)
        {
            var depLookup = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
            if (doc.Dependencies is not null)
            {
                foreach (var dep in doc.Dependencies)
                {
                    string depName = dep.Metadata?.ClassName?.Name.Text ?? dep.ID.ToString();
                    depLookup[dep.ID.ToString()] = depName;
                }
            }

            var g = paged[0];
            var nodeNames = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
            if (g.Nodes is not null)
            {
                foreach (var n in g.Nodes)
                {
                    string id = n.ID.ToString();
                    string cls = depLookup.TryGetValue(n.ClassID.ToString(), out var mapped)
                        ? mapped
                        : (n.Name.Text ?? "MetaSoundNode");
                    nodeNames[id] = cls;

                    var defaults = new Dictionary<string, object>();
                    if (n.InputLiterals is not null)
                    {
                        foreach (var lit in n.InputLiterals)
                        {
                            // Best-effort extraction of float/int/string input defaults
                            string key = lit.VertexID.ToString();
                            if (lit.Value?.AsFloat is { Length: > 0 }) defaults[key] = lit.Value.AsFloat[0];
                            else if (lit.Value?.AsInteger is { Length: > 0 }) defaults[key] = lit.Value.AsInteger[0];
                            else if (lit.Value?.AsString is { Length: > 0 }) defaults[key] = lit.Value.AsString[0];
                        }
                    }

                    nodes.Add(new MetaSoundNodeDesc(id, cls, defaults));
                    if (!IsSupportedMetaSoundClass(cls))
                        diagnostics.Add($"MetaSound node '{cls}' in '{assetName}' is outside basic synth subset; preserved in .metasound.json.");
                }
            }
            if (g.Edges is not null)
            {
                foreach (var e in g.Edges)
                {
                    edges.Add(new MetaSoundEdgeDesc(
                        e.FromNodeID.ToString(), e.FromVertexID.ToString(),
                        e.ToNodeID.ToString(), e.ToVertexID.ToString()));
                }
            }
        }

        if (nodes.Count == 0)
            return null;

        float dur = 1.0f;
        if (ms.TryGetValue(out float d, "Duration") && d > 0.05f)
            dur = d;
        return new MetaSoundGraphDocument(assetName, dur, 48000, nodes, edges, diagnostics);
    }

    public static MetaSoundGraphDocument? ExtractUncookedMetaSound(UAsset asset, string assetName)
    {
        var nodes = new List<MetaSoundNodeDesc>();
        var edges = new List<MetaSoundEdgeDesc>();
        var diagnostics = new List<string>();
        float duration = 1.0f;

        foreach (var exp in asset.Exports)
        {
            if (exp is not NormalExport ne) continue;
            string cls = GetExportClassName(asset, ne);
            string objName = ne.ObjectName.Value.Value;

            if (cls is "MetaSoundSource" or "MetaSoundPatch")
            {
                float d = ReadFloatProp(ne, "Duration", -1f);
                if (d > 0.05f) duration = d;
                continue;
            }

            if (cls.Contains("MetaSound", StringComparison.OrdinalIgnoreCase) ||
                cls.Contains("Synth", StringComparison.OrdinalIgnoreCase))
            {
                string nodeClass = ReadStringOrNameProp(ne, "NodeClass") ?? objName;
                var defaults = new Dictionary<string, object>();
                foreach (var prop in ne.Data)
                {
                    string pn = prop.Name?.Value?.Value ?? "";
                    if (pn.Equals("NodeClass", StringComparison.OrdinalIgnoreCase)) continue;
                    if (prop is FloatPropertyData fp) defaults[pn] = fp.Value;
                    else if (prop is IntPropertyData ip) defaults[pn] = ip.Value;
                    else if (prop is StrPropertyData sp && sp.Value?.Value is not null) defaults[pn] = sp.Value.Value;
                }
                nodes.Add(new MetaSoundNodeDesc(objName, nodeClass, defaults));
                if (!IsSupportedMetaSoundClass(nodeClass))
                    diagnostics.Add($"MetaSound node '{nodeClass}' in '{assetName}' is outside basic synth subset; preserved in .metasound.json.");
            }
        }

        if (nodes.Count == 0)
            return null;

        // Wire sequential edges for linear uncooked synth chains
        for (int i = 0; i + 1 < nodes.Count; i++)
            edges.Add(new MetaSoundEdgeDesc(nodes[i].Id, "Out", nodes[i + 1].Id, "In"));

        return new MetaSoundGraphDocument(assetName, duration, 48000, nodes, edges, diagnostics);
    }

    private static bool IsSupportedMetaSoundClass(string cls)
    {
        foreach (string s in SupportedMetaSoundNodes)
            if (cls.Contains(s, StringComparison.OrdinalIgnoreCase))
                return true;
        return false;
    }

    private static string GetExportClassName(UAsset asset, Export exp)
    {
        if (exp.ClassIndex.IsImport()) return exp.ClassIndex.ToImport(asset).ObjectName.Value.Value;
        if (exp.ClassIndex.IsExport()) return exp.ClassIndex.ToExport(asset).ObjectName.Value.Value;
        return exp.GetType().Name;
    }

    private static string? ReadStringOrNameProp(NormalExport ne, string name)
    {
        foreach (var p in ne.Data)
        {
            if (!(p.Name?.Value?.Value ?? "").Equals(name, StringComparison.OrdinalIgnoreCase)) continue;
            if (p is StrPropertyData sp && !string.IsNullOrWhiteSpace(sp.Value?.Value)) return sp.Value.Value;
            if (p is NamePropertyData np && !string.IsNullOrWhiteSpace(np.Value?.Value?.Value)) return np.Value.Value.Value;
        }
        return null;
    }

    private static float ReadFloatProp(NormalExport ne, string name, float fallback)
    {
        foreach (var p in ne.Data)
        {
            if (!(p.Name?.Value?.Value ?? "").Equals(name, StringComparison.OrdinalIgnoreCase)) continue;
            if (p is FloatPropertyData fp) return fp.Value;
            if (p is DoublePropertyData dp) return (float)dp.Value;
            if (p is IntPropertyData ip) return ip.Value;
        }
        return fallback;
    }

    private static int ReadIntProp(NormalExport ne, string name, int fallback)
    {
        foreach (var p in ne.Data)
        {
            if (!(p.Name?.Value?.Value ?? "").Equals(name, StringComparison.OrdinalIgnoreCase)) continue;
            if (p is IntPropertyData ip) return ip.Value;
        }
        return fallback;
    }

    private static int FindAscii(byte[] haystack, string ascii) =>
        FindBytes(haystack, System.Text.Encoding.ASCII.GetBytes(ascii));

    private static int FindBytes(byte[] haystack, byte[] needle)
    {
        for (int i = 0; i <= haystack.Length - needle.Length; i++)
        {
            bool match = true;
            for (int j = 0; j < needle.Length; j++)
                if (haystack[i + j] != needle[j]) { match = false; break; }
            if (match) return i;
        }
        return -1;
    }
}
