using System.Globalization;
using System.Reflection;
using Numerics = System.Numerics;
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
                if (value.IsSZArray)
                    value = value.GetElementType()!;
                if (field.IsStatic || field.IsInitOnly || value.IsEnum || fields.Count >= 256 ||
                    !(value == typeof(bool) || value == typeof(string) || Dimensions(value) != 0 ||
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

    private const int MaxElements = 1024;

    private static int Dimensions(Type type) =>
        type == typeof(Numerics.Vector2) ? 2 : type == typeof(Numerics.Vector3) ? 3 :
        type == typeof(Numerics.Vector4) || type == typeof(Numerics.Quaternion) ? 4 : 0;

    private static void Write(Utf8JsonWriter writer, object? value)
    {
        if (!Valid(value))
            throw new InvalidOperationException("Invalid preview value.");
        if (value is Array array)
        {
            if (array.Length > MaxElements)
                throw new InvalidOperationException("Preview array too long.");
            writer.WriteStartArray();
            foreach (var element in array)
                Write(writer, element);
            writer.WriteEndArray();
        }
        else if (value != null && Dimensions(value.GetType()) is var count && count != 0)
        {
            Numerics.Vector4 vector = value switch
            {
                Numerics.Vector2 v => new(v, 0, 0),
                Numerics.Vector3 v => new(v, 0),
                Numerics.Quaternion q => new(q.X, q.Y, q.Z, q.W),
                _ => (Numerics.Vector4)value
            };
            writer.WriteStartArray();
            for (int i = 0; i < count; ++i)
                writer.WriteNumberValue(vector[i]);
            writer.WriteEndArray();
        }
        else
            writer.WriteStringValue(value == null ? null : Convert.ToString(value, CultureInfo.InvariantCulture));

        if (writer.BytesCommitted + writer.BytesPending > PreviewState.MaxSystemBytes)
            throw new InvalidOperationException("Preview fields exceed the per-system limit.");
    }

    private static object? Read(JsonElement item, Type type)
    {
        if (item.ValueKind == JsonValueKind.Null && (type == typeof(string) || type.IsSZArray))
            return null;
        if (type.IsSZArray)
        {
            if (item.GetArrayLength() > MaxElements)
                throw new FormatException();
            var array = Array.CreateInstanceFromArrayType(type, item.GetArrayLength());
            var elementType = type.GetElementType()!;
            int i = 0;
            foreach (var element in item.EnumerateArray())
                array.SetValue(Read(element, elementType), i++);
            return array;
        }
        int count = Dimensions(type);
        if (count != 0)
        {
            if (item.GetArrayLength() != count)
                throw new FormatException();
            Numerics.Vector4 vector = default;
            for (int i = 0; i < count; ++i)
            {
                vector[i] = item[i].GetSingle();
                if (!float.IsFinite(vector[i]))
                    throw new FormatException();
            }
            if (count == 2) return new Numerics.Vector2(vector.X, vector.Y);
            if (count == 3) return new Numerics.Vector3(vector.X, vector.Y, vector.Z);
            if (type == typeof(Numerics.Quaternion))
                return new Numerics.Quaternion(vector.X, vector.Y, vector.Z, vector.W);
            return vector;
        }
        var result = Convert.ChangeType(item.GetString(), type, CultureInfo.InvariantCulture);
        return Valid(result) ? result : throw new FormatException();
    }

    public byte[] CapturePreviewState()
    {
        using var buffer = new MemoryStream();
        using var writer = new Utf8JsonWriter(buffer);
        writer.WriteStartObject();
        foreach (FieldInfo field in fields)
        {
            writer.WritePropertyName(Key(field));
            Write(writer, field.GetValue(instance));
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
            values[i] = Read(item, field.FieldType);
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
