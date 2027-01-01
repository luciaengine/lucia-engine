using System.Buffers;
using System.Runtime.CompilerServices;
using System.Text.Json;

[assembly: InternalsVisibleTo("Lucia.Web.Editor")]

namespace GameEngine.Scripting.Runtime;

/// <summary>Bounded preview records shared by native and browser Play sessions.</summary>
internal static class PreviewState
{
    private const int Version = 2;
    internal const int MaxSystemBytes = 256 * 1024;
    internal const int MaxEnvelopeBytes = 1024 * 1024;
    private const int MaxSystems = 1024;

    private static (string Assembly, string Type) Identity(IGameSystemPreviewState system, bool web)
    {
        Type type = system is PreviewFields fields ? fields.SystemType : system.GetType();
        var assembly = type.Assembly.GetName().Name ?? throw new InvalidOperationException();
        // Browser compilation gives each collectible assembly a fresh suffix.
        // The host checks the exact project sources separately before restoring.
        const string prefix = "GameEngine.WebProject.";
        if (web && assembly.StartsWith(prefix, StringComparison.Ordinal) &&
            Guid.TryParseExact(assembly.AsSpan(prefix.Length), "N", out _))
            assembly = "GameEngine.WebProject";
        return (assembly, type.FullName ?? throw new InvalidOperationException());
    }

    /// <summary>Capture once, returning the UTF-8 byte count or a negative result on failure.</summary>
    internal static int Capture(Span<byte> output, bool web = false)
    {
        try
        {
            var systems = new List<IGameSystemPreviewState>();
            var enabled = new Dictionary<string, bool>(StringComparer.Ordinal);
            var order = GameSystemRunner.GetPreviewSystems(systems, enabled);
            int skipped = enabled.Count - systems.Count;
            if (enabled.Count > MaxSystems)
                return -1;

            var buffer = new ArrayBufferWriter<byte>();
            using var writer = new Utf8JsonWriter(buffer);
            writer.WriteStartObject();
            writer.WriteNumber("version", order == null ? 1 : Version);
            writer.WriteBoolean("available", order != null);
            writer.WriteNumber("skipped", skipped);
            if (order != null)
            {
                writer.WriteStartObject("enabled");
                foreach (var (name, active) in enabled)
                    writer.WriteBoolean(name, active);
                writer.WriteEndObject();
            }
            writer.WriteStartArray("systems");
            var seen = new HashSet<(string, string)>();
            foreach (var system in systems)
            {
                var id = Identity(system, web);
                if (!seen.Add(id) || !GameSystemRunner.IsCurrentPreview(order))
                    return -1;
                byte[] data = system.CapturePreviewState();
                if (data == null || data.Length > MaxSystemBytes)
                    return -1;
                writer.WriteStartObject();
                writer.WriteString("assembly", id.Assembly);
                writer.WriteString("type", id.Type);
                writer.WriteBase64String("data", data);
                writer.WriteEndObject();
                if (writer.BytesCommitted + writer.BytesPending > MaxEnvelopeBytes)
                    return -1;
            }
            writer.WriteEndArray();
            writer.WriteEndObject();
            writer.Flush();
            if (buffer.WrittenCount > Math.Min(output.Length, MaxEnvelopeBytes) || !GameSystemRunner.IsCurrentPreview(order))
                return -1;
            buffer.WrittenSpan.CopyTo(output);
            return buffer.WrittenCount;
        }
        catch (Exception ex)
        {
            Console.Error.WriteLine($"[PreviewScripts] Capture failed ({ex.GetType().Name}).");
            return -1;
        }
    }

    /// <summary>Validate the complete system set before the first callback. Discard the preview on any error.</summary>
    internal static int Restore(ReadOnlySpan<byte> input, bool web = false)
    {
        if (input.IsEmpty || input.Length > MaxEnvelopeBytes)
            return -1;
        try
        {
            var systems = new List<IGameSystemPreviewState>();
            var enabled = new Dictionary<string, bool>(StringComparer.Ordinal);
            var order = GameSystemRunner.GetPreviewSystems(systems, enabled);
            int skipped = enabled.Count - systems.Count;
            var root = JsonElement.Parse(input);
            var entries = root.GetProperty("systems");
            int version = root.GetProperty("version").GetInt32();
            if (version is not (1 or Version) || (version == Version) != root.TryGetProperty("enabled", out var flags) ||
                root.GetProperty("available").GetBoolean() != (order != null) ||
                root.GetProperty("skipped").GetInt32() != skipped ||
                entries.GetArrayLength() != systems.Count || enabled.Count > MaxSystems)
                return -1;

            var transitions = new List<(string Name, bool Enabled)>();
            if (version == Version)
            {
                var seen = new HashSet<string>(StringComparer.Ordinal);
                foreach (var flag in flags.EnumerateObject())
                {
                    if (!seen.Add(flag.Name) || !enabled.TryGetValue(flag.Name, out bool active))
                        return -1;
                    if (active != flag.Value.GetBoolean())
                        transitions.Add((flag.Name, !active));
                }
                if (seen.Count != enabled.Count)
                    return -1;
            }

            var records = new Dictionary<(string, string), byte[]>();
            foreach (var entry in entries.EnumerateArray())
            {
                string? assembly = entry.GetProperty("assembly").GetString();
                string? type = entry.GetProperty("type").GetString();
                byte[] data = entry.GetProperty("data").GetBytesFromBase64();
                if (string.IsNullOrEmpty(assembly) || string.IsNullOrEmpty(type) || data.Length > MaxSystemBytes ||
                    !records.TryAdd((assembly, type), data))
                    return -1;
            }
            // Validate by identity, apply in the preview's execution order.
            var payloads = new List<byte[]>(systems.Count);
            foreach (var system in systems)
            {
                if (!records.Remove(Identity(system, web), out byte[]? data))
                    return -1;
                if (system is PreviewFields fields && !fields.Prepare(data))
                    return -1;
                payloads.Add(data);
            }
            // Run transitions first so OnEnable defaults cannot overwrite restored data.
            foreach (var (name, active) in transitions)
                if (!GameSystemRunner.IsCurrentPreview(order) || !GameSystemRunner.SetSystemEnabled(name, active))
                    return -1;
            for (int i = 0; i < systems.Count; ++i)
            {
                if (!GameSystemRunner.IsCurrentPreview(order) || !systems[i].TryRestorePreviewState(payloads[i]))
                    return -1;
            }
            return GameSystemRunner.IsCurrentPreview(order) ? 0 : -1;
        }
        catch (Exception ex)
        {
            Console.Error.WriteLine($"[PreviewScripts] Restore failed ({ex.GetType().Name}).");
            return -1;
        }
    }
}
