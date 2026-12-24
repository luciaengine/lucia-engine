using System.Buffers.Binary;
using System.Text;
using System.Text.Json;

namespace GameEngine.UnrealConverter.Emitters;

public sealed record MetaSoundNodeDesc(
    string Id,
    string ClassName,
    Dictionary<string, object> Defaults);

public sealed record MetaSoundEdgeDesc(
    string FromNode,
    string FromPin,
    string ToNode,
    string ToPin);

public sealed record MetaSoundGraphDocument(
    string Name,
    float DurationSeconds,
    int SampleRate,
    List<MetaSoundNodeDesc> Nodes,
    List<MetaSoundEdgeDesc> Edges,
    List<string> Diagnostics);

/// <summary>
/// Clean-room audio emitter producing standard RIFF/WAVE (.wav) PCM16 files, OGG passthrough,
/// and deterministic MetaSounds basic-synth rendering (Sine, Saw, Square, Triangle, White/Pink
/// Noise, AD/ADSR Envelope, One-Pole LowPass filter, Gain) plus unbaked .metasound.json graph
/// sidecars. Zero external audio codec dependencies.
/// </summary>
public static class LuciaAudioEmitter
{
    private static readonly JsonSerializerOptions PrettyJson = new() { WriteIndented = true };

    public static byte[] EncodePcm16Wav(ReadOnlySpan<float> samples, int sampleRate, int channels = 1)
    {
        int sr = System.Math.Clamp(sampleRate, 8000, 192000);
        int ch = System.Math.Clamp(channels, 1, 2);
        int dataBytes = samples.Length * 2;
        byte[] wav = new byte[44 + dataBytes];

        // RIFF header
        wav[0] = (byte)'R'; wav[1] = (byte)'I'; wav[2] = (byte)'F'; wav[3] = (byte)'F';
        BinaryPrimitives.WriteUInt32LittleEndian(wav.AsSpan(4, 4), (uint)(36 + dataBytes));
        wav[8] = (byte)'W'; wav[9] = (byte)'A'; wav[10] = (byte)'V'; wav[11] = (byte)'E';

        // fmt chunk (PCM16)
        wav[12] = (byte)'f'; wav[13] = (byte)'m'; wav[14] = (byte)'t'; wav[15] = (byte)' ';
        BinaryPrimitives.WriteUInt32LittleEndian(wav.AsSpan(16, 4), 16u);
        BinaryPrimitives.WriteUInt16LittleEndian(wav.AsSpan(20, 2), 1); // PCM
        BinaryPrimitives.WriteUInt16LittleEndian(wav.AsSpan(22, 2), (ushort)ch);
        BinaryPrimitives.WriteUInt32LittleEndian(wav.AsSpan(24, 4), (uint)sr);
        BinaryPrimitives.WriteUInt32LittleEndian(wav.AsSpan(28, 4), (uint)(sr * ch * 2));
        BinaryPrimitives.WriteUInt16LittleEndian(wav.AsSpan(32, 2), (ushort)(ch * 2));
        BinaryPrimitives.WriteUInt16LittleEndian(wav.AsSpan(34, 2), 16);

        // data chunk
        wav[36] = (byte)'d'; wav[37] = (byte)'a'; wav[38] = (byte)'t'; wav[39] = (byte)'a';
        BinaryPrimitives.WriteUInt32LittleEndian(wav.AsSpan(40, 4), (uint)dataBytes);

        for (int i = 0; i < samples.Length; i++)
        {
            float clamped = System.Math.Clamp(samples[i], -1f, 1f);
            short s = (short)MathF.Round(clamped * 32767f);
            BinaryPrimitives.WriteInt16LittleEndian(wav.AsSpan(44 + i * 2, 2), s);
        }
        return wav;
    }

    public static byte[] WrapRawPcm16BytesAsWav(ReadOnlySpan<byte> pcm16Bytes, int sampleRate, int channels = 1)
    {
        int sr = System.Math.Clamp(sampleRate, 8000, 192000);
        int ch = System.Math.Clamp(channels, 1, 2);
        byte[] wav = new byte[44 + pcm16Bytes.Length];
        wav[0] = (byte)'R'; wav[1] = (byte)'I'; wav[2] = (byte)'F'; wav[3] = (byte)'F';
        BinaryPrimitives.WriteUInt32LittleEndian(wav.AsSpan(4, 4), (uint)(36 + pcm16Bytes.Length));
        wav[8] = (byte)'W'; wav[9] = (byte)'A'; wav[10] = (byte)'V'; wav[11] = (byte)'E';
        wav[12] = (byte)'f'; wav[13] = (byte)'m'; wav[14] = (byte)'t'; wav[15] = (byte)' ';
        BinaryPrimitives.WriteUInt32LittleEndian(wav.AsSpan(16, 4), 16u);
        BinaryPrimitives.WriteUInt16LittleEndian(wav.AsSpan(20, 2), 1);
        BinaryPrimitives.WriteUInt16LittleEndian(wav.AsSpan(22, 2), (ushort)ch);
        BinaryPrimitives.WriteUInt32LittleEndian(wav.AsSpan(24, 4), (uint)sr);
        BinaryPrimitives.WriteUInt32LittleEndian(wav.AsSpan(28, 4), (uint)(sr * ch * 2));
        BinaryPrimitives.WriteUInt16LittleEndian(wav.AsSpan(32, 2), (ushort)(ch * 2));
        BinaryPrimitives.WriteUInt16LittleEndian(wav.AsSpan(34, 2), 16);
        wav[36] = (byte)'d'; wav[37] = (byte)'a'; wav[38] = (byte)'t'; wav[39] = (byte)'a';
        BinaryPrimitives.WriteUInt32LittleEndian(wav.AsSpan(40, 4), (uint)pcm16Bytes.Length);
        pcm16Bytes.CopyTo(wav.AsSpan(44));
        return wav;
    }

    public static bool IsWavBytes(ReadOnlySpan<byte> data) =>
        data.Length >= 12 &&
        data[0] == (byte)'R' && data[1] == (byte)'I' && data[2] == (byte)'F' && data[3] == (byte)'F' &&
        data[8] == (byte)'W' && data[9] == (byte)'A' && data[10] == (byte)'V' && data[11] == (byte)'E';

    public static bool IsOggBytes(ReadOnlySpan<byte> data) =>
        data.Length >= 4 &&
        data[0] == (byte)'O' && data[1] == (byte)'g' && data[2] == (byte)'g' && data[3] == (byte)'S';

    /// <summary>
    /// Deterministically synthesizes a playable 48 kHz mono PCM16 .wav from a basic MetaSounds
    /// graph (oscillators, noise, AD/ADSR envelope, low-pass filter, gain) AND saves the unbaked
    /// .metasound.json recipe beside it.
    /// </summary>
    public static (string WavPath, string GraphPath) EmitMetaSound(
        string outputBasePathWithoutExt,
        MetaSoundGraphDocument graph)
    {
        string wavPath = outputBasePathWithoutExt + ".wav";
        string graphPath = outputBasePathWithoutExt + ".metasound.json";
        Directory.CreateDirectory(Path.GetDirectoryName(wavPath) ?? ".");

        float[] pcm = SynthesizeMetaSound(graph);
        File.WriteAllBytes(wavPath, EncodePcm16Wav(pcm, graph.SampleRate, 1));

        var recipe = new Dictionary<string, object>
        {
            ["schemaVersion"] = 1,
            ["name"] = graph.Name,
            ["sampleRate"] = graph.SampleRate,
            ["durationSeconds"] = graph.DurationSeconds,
            ["renderedWav"] = Path.GetFileName(wavPath),
            ["nodes"] = graph.Nodes.Select(n => new Dictionary<string, object>
            {
                ["id"] = n.Id,
                ["class"] = n.ClassName,
                ["defaults"] = n.Defaults
            }).ToList(),
            ["edges"] = graph.Edges.Select(e => new Dictionary<string, object>
            {
                ["fromNode"] = e.FromNode,
                ["fromPin"] = e.FromPin,
                ["toNode"] = e.ToNode,
                ["toPin"] = e.ToPin
            }).ToList(),
            ["diagnostics"] = graph.Diagnostics
        };
        File.WriteAllText(graphPath, JsonSerializer.Serialize(recipe, PrettyJson), new UTF8Encoding(false));
        return (wavPath, graphPath);
    }

    public static float[] SynthesizeMetaSound(MetaSoundGraphDocument graph)
    {
        int sr = System.Math.Clamp(graph.SampleRate > 0 ? graph.SampleRate : 48000, 8000, 96000);
        float dur = System.Math.Clamp(graph.DurationSeconds > 0f ? graph.DurationSeconds : 1.0f, 0.05f, 10.0f);
        int sampleCount = (int)MathF.Round(sr * dur);
        var buf = new float[sampleCount];

        // Gather synth parameters from recognized MetaSound nodes
        var oscillators = new List<(string Kind, float FreqHz, float Gain)>();
        float attackSec = 0.01f, decaySec = dur * 0.85f;
        bool hasEnvelope = false;
        float lowPassHz = 0f;
        float masterGain = 0.7f;

        foreach (var node in graph.Nodes)
        {
            string cls = node.ClassName.ToLowerInvariant();
            if (cls.Contains("sine") || cls.Contains("saw") || cls.Contains("square") || cls.Contains("triangle"))
            {
                string kind = cls.Contains("saw") ? "saw"
                    : cls.Contains("square") ? "square"
                    : cls.Contains("triangle") ? "triangle"
                    : "sine";
                float freq = GetFloat(node.Defaults, "Frequency", 440f);
                float gain = GetFloat(node.Defaults, "Gain", 0.5f);
                oscillators.Add((kind, System.Math.Clamp(freq, 20f, 16000f), System.Math.Clamp(gain, 0f, 2f)));
            }
            else if (cls.Contains("noise"))
            {
                float gain = GetFloat(node.Defaults, "Gain", 0.35f);
                oscillators.Add((cls.Contains("pink") ? "pink" : "white", 0f, System.Math.Clamp(gain, 0f, 2f)));
            }
            else if (cls.Contains("envelope") || cls.Contains("adsr"))
            {
                hasEnvelope = true;
                attackSec = System.Math.Clamp(GetFloat(node.Defaults, "AttackTime", 0.01f), 0.001f, dur);
                decaySec = System.Math.Clamp(GetFloat(node.Defaults, "DecayTime", dur * 0.75f), 0.01f, dur);
            }
            else if (cls.Contains("lowpass") || cls.Contains("biquad") || cls.Contains("filter"))
            {
                lowPassHz = System.Math.Clamp(GetFloat(node.Defaults, "CutoffFrequency", GetFloat(node.Defaults, "Frequency", 1800f)), 40f, sr * 0.45f);
            }
            else if (cls.Contains("gain") || cls.Contains("multiply"))
            {
                masterGain = System.Math.Clamp(GetFloat(node.Defaults, "Gain", GetFloat(node.Defaults, "Multiplier", masterGain)), 0f, 2f);
            }
        }

        if (oscillators.Count == 0)
            oscillators.Add(("sine", 440f, 0.5f));

        uint rng = 0x5EED1234u;
        float pinkState = 0f;
        float NextNoise(bool pink)
        {
            rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5;
            float white = (rng / (float)uint.MaxValue) * 2f - 1f;
            if (!pink) return white;
            pinkState = 0.85f * pinkState + 0.15f * white;
            return pinkState;
        }

        float invSr = 1f / sr;
        for (int i = 0; i < sampleCount; i++)
        {
            float t = i * invSr;
            float sum = 0f;
            foreach (var (kind, freq, gain) in oscillators)
            {
                float phase = (t * freq) % 1f;
                float s = kind switch
                {
                    "sine" => MathF.Sin(2f * MathF.PI * phase),
                    "saw" => 2f * phase - 1f,
                    "square" => phase < 0.5f ? 1f : -1f,
                    "triangle" => 1f - 4f * MathF.Abs(phase - 0.5f),
                    "pink" => NextNoise(true),
                    _ => NextNoise(false)
                };
                sum += s * gain;
            }

            float env = 1f;
            if (hasEnvelope)
            {
                if (t < attackSec)
                    env = t / MathF.Max(1e-5f, attackSec);
                else
                {
                    float dt = (t - attackSec) / MathF.Max(1e-5f, decaySec);
                    env = MathF.Exp(-3.5f * dt);
                }
            }
            else
            {
                // Gentle 5 ms fade-in / fade-out to avoid click
                float fade = MathF.Min(0.005f, dur * 0.2f);
                if (t < fade) env = t / fade;
                else if (t > dur - fade) env = MathF.Max(0f, (dur - t) / fade);
            }

            buf[i] = sum * env * masterGain;
        }

        // Optional one-pole low-pass filter
        if (lowPassHz > 0f)
        {
            float rc = 1f / (2f * MathF.PI * lowPassHz);
            float alpha = invSr / (rc + invSr);
            float y = 0f;
            for (int i = 0; i < sampleCount; i++)
            {
                y += alpha * (buf[i] - y);
                buf[i] = y;
            }
        }

        // Normalize peak if clipping
        float peak = 0f;
        for (int i = 0; i < sampleCount; i++) peak = MathF.Max(peak, MathF.Abs(buf[i]));
        if (peak > 0.98f)
        {
            float inv = 0.98f / peak;
            for (int i = 0; i < sampleCount; i++) buf[i] *= inv;
        }

        return buf;
    }

    private static float GetFloat(Dictionary<string, object> map, string key, float fallback)
    {
        foreach (var kv in map)
        {
            if (kv.Key.Equals(key, StringComparison.OrdinalIgnoreCase) && kv.Value is IConvertible c)
            {
                try { return Convert.ToSingle(c); } catch { }
            }
        }
        return fallback;
    }
}
