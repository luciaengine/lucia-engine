using System.Globalization;
using System.Reflection;
using System.Text.Json;

namespace GameEngine.Scripting.Runtime;

// Inspect only during a paused switch. Retaining FieldInfo in a static cache would
// keep collectible project assemblies alive after reload.
internal sealed class PreviewFields(GameSystem instance, FieldInfo[] fields) : IGameSystemPreviewState
{
    internal Type SystemType => instance.GetType();

    internal static PreviewFields? For(GameSystem instance)
    {
        var fields = new List<FieldInfo>();
        for (Type? type = instance.GetType(); type != typeof(GameSystem) && type != null; type = type.BaseType)
        {
            const BindingFlags flags = BindingFlags.Instance | BindingFlags.Static | BindingFlags.Public |
                                       BindingFlags.NonPublic | BindingFlags.DeclaredOnly;
            foreach (var field in type.GetFields(flags))
            {
                if (!field.IsDefined(typeof(PreviewFieldAttribute), false))
                    continue;
                Type value = field.FieldType;
                if (field.IsStatic || field.IsInitOnly || value.IsEnum || fields.Count >= 256 ||
                    !(value == typeof(bool) || value == typeof(string) ||
                      Type.GetTypeCode(value) is >= TypeCode.SByte and <= TypeCode.Double))
                    throw new InvalidOperationException("Unsupported preview field.");
                fields.Add(field);
            }
        }
        if (fields.Count == 0)
            return null;
        fields.Sort((a, b) => string.CompareOrdinal(Key(a), Key(b)));
        return new PreviewFields(instance, fields.ToArray());
    }

    private static string Key(FieldInfo field) => $"{field.DeclaringType!.FullName}.{field.Name}:{field.FieldType.Name}";

    private static bool Valid(object? value) => value switch
    {
        float f => float.IsFinite(f),
        double d => double.IsFinite(d),
        string text => text.Length <= 65536,
        _ => true
    };

    public byte[] CapturePreviewState()
    {
        using var buffer = new MemoryStream();
        using var writer = new Utf8JsonWriter(buffer);
        writer.WriteStartObject();
        foreach (FieldInfo field in fields)
        {
            object? value = field.GetValue(instance);
            if (!Valid(value))
                throw new InvalidOperationException("Invalid preview value.");
            writer.WriteString(Key(field), value == null ? null : Convert.ToString(value, CultureInfo.InvariantCulture));
            if (writer.BytesCommitted + writer.BytesPending > PreviewState.MaxSystemBytes)
                throw new InvalidOperationException("Preview fields exceed the per-system limit.");
        }
        writer.WriteEndObject();
        writer.Flush();
        return buffer.ToArray();
    }

    private object?[]? prepared;

    internal bool Prepare(ReadOnlySpan<byte> state)
    {
        var root = JsonElement.Parse(state);
        if (root.ValueKind != JsonValueKind.Object || root.EnumerateObject().Count() != fields.Length)
            return false;
        var values = new object?[fields.Length];
        for (int i = 0; i < fields.Length; ++i)
        {
            FieldInfo field = fields[i];
            if (!root.TryGetProperty(Key(field), out var item))
                return false;
            if (item.ValueKind == JsonValueKind.Null && field.FieldType == typeof(string))
                continue;
            if (item.ValueKind != JsonValueKind.String)
                return false;
            values[i] = Convert.ChangeType(item.GetString(), field.FieldType, CultureInfo.InvariantCulture);
            if (!Valid(values[i]))
                return false;
        }
        prepared = values;
        return true;
    }

    public bool TryRestorePreviewState(ReadOnlySpan<byte> state)
    {
        if (prepared == null)
            return false;
        for (int i = 0; i < fields.Length; ++i)
            fields[i].SetValue(instance, prepared[i]);
        prepared = null;
        return true;
    }
}
