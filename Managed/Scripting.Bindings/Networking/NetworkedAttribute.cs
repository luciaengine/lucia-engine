using System.Buffers.Binary;
using System.Collections.Concurrent;
using System.Numerics;
using System.Reflection;

namespace GameEngine.Scripting.Networking;

/// <summary>Marks a field or property for deterministic binary replication in replicated entity state.</summary>
[AttributeUsage(AttributeTargets.Field | AttributeTargets.Property, AllowMultiple = false, Inherited = true)]
public sealed class NetworkedAttribute : Attribute
{
    /// <summary>Explicit deterministic serialization slot order. Lower values serialize first.</summary>
    public int Order { get; init; }
}

/// <summary>Deterministic binary serializer for properties and fields annotated with <see cref="NetworkedAttribute"/>.</summary>
public static class NetworkedStateSerializer
{
    private readonly record struct MemberEntry(MemberInfo Member, Type ValueType, int Order, string Name);

    private static readonly ConcurrentDictionary<Type, MemberEntry[]> s_Cache = new();

    /// <summary>Serializes all <see cref="NetworkedAttribute"/> members of <paramref name="instance"/> into bytes.</summary>
    public static byte[] Serialize(object instance)
    {
        ArgumentNullException.ThrowIfNull(instance);
        MemberEntry[] entries = GetEntries(instance.GetType());
        using var stream = new MemoryStream(entries.Length * 8);
        using var writer = new BinaryWriter(stream);

        foreach (MemberEntry entry in entries)
        {
            object? value = ReadMember(entry.Member, instance);
            WriteValue(writer, entry.ValueType, value);
        }

        return stream.ToArray();
    }

    /// <summary>Populates all <see cref="NetworkedAttribute"/> members of <paramref name="instance"/> from <paramref name="bytes"/>.</summary>
    public static void Deserialize(object instance, ReadOnlySpan<byte> bytes)
    {
        ArgumentNullException.ThrowIfNull(instance);
        MemberEntry[] entries = GetEntries(instance.GetType());
        int offset = 0;

        foreach (MemberEntry entry in entries)
        {
            object value = ReadValue(entry.ValueType, bytes, ref offset);
            WriteMember(entry.Member, instance, value);
        }
    }

    private static MemberEntry[] GetEntries(Type type)
    {
        return s_Cache.GetOrAdd(type, static t =>
        {
            var list = new List<MemberEntry>();
            const BindingFlags flags = BindingFlags.Instance | BindingFlags.Public | BindingFlags.NonPublic;

            foreach (FieldInfo field in t.GetFields(flags))
            {
                NetworkedAttribute? attr = field.GetCustomAttribute<NetworkedAttribute>();
                if (attr is not null)
                    list.Add(new MemberEntry(field, field.FieldType, attr.Order, field.Name));
            }

            foreach (PropertyInfo prop in t.GetProperties(flags))
            {
                if (!prop.CanRead || !prop.CanWrite)
                    continue;
                NetworkedAttribute? attr = prop.GetCustomAttribute<NetworkedAttribute>();
                if (attr is not null)
                    list.Add(new MemberEntry(prop, prop.PropertyType, attr.Order, prop.Name));
            }

            list.Sort(static (a, b) =>
            {
                int cmp = a.Order.CompareTo(b.Order);
                return cmp != 0 ? cmp : string.CompareOrdinal(a.Name, b.Name);
            });
            return list.ToArray();
        });
    }

    private static object? ReadMember(MemberInfo member, object instance) => member switch
    {
        FieldInfo f => f.GetValue(instance),
        PropertyInfo p => p.GetValue(instance),
        _ => null,
    };

    private static void WriteMember(MemberInfo member, object instance, object value)
    {
        if (member is FieldInfo f)
            f.SetValue(instance, value);
        else if (member is PropertyInfo p)
            p.SetValue(instance, value);
    }

    private static void WriteValue(BinaryWriter writer, Type type, object? value)
    {
        if (type == typeof(bool))
            writer.Write(value is bool b && b ? (byte)1 : (byte)0);
        else if (type == typeof(byte))
            writer.Write(value is byte u8 ? u8 : (byte)0);
        else if (type == typeof(sbyte))
            writer.Write(value is sbyte i8 ? i8 : (sbyte)0);
        else if (type == typeof(short))
            writer.Write(value is short i16 ? i16 : (short)0);
        else if (type == typeof(ushort))
            writer.Write(value is ushort u16 ? u16 : (ushort)0);
        else if (type == typeof(int))
            writer.Write(value is int i32 ? i32 : 0);
        else if (type == typeof(uint))
            writer.Write(value is uint u32 ? u32 : 0u);
        else if (type == typeof(long))
            writer.Write(value is long i64 ? i64 : 0L);
        else if (type == typeof(ulong))
            writer.Write(value is ulong u64 ? u64 : 0UL);
        else if (type == typeof(float))
            writer.Write(value is float f32 ? f32 : 0.0f);
        else if (type == typeof(double))
            writer.Write(value is double f64 ? f64 : 0.0);
        else if (type == typeof(Vector3))
        {
            Vector3 v = value is Vector3 vec ? vec : Vector3.Zero;
            writer.Write(v.X);
            writer.Write(v.Y);
            writer.Write(v.Z);
        }
        else if (type == typeof(Quaternion))
        {
            Quaternion q = value is Quaternion quat ? quat : Quaternion.Identity;
            writer.Write(q.X);
            writer.Write(q.Y);
            writer.Write(q.Z);
            writer.Write(q.W);
        }
        else
        {
            throw new NotSupportedException($"Unsupported [Networked] member type: {type.FullName}");
        }
    }

    private static object ReadValue(Type type, ReadOnlySpan<byte> bytes, ref int offset)
    {
        if (type == typeof(bool))
        {
            byte v = bytes[offset];
            offset += 1;
            return v != 0;
        }
        if (type == typeof(byte))
        {
            byte v = bytes[offset];
            offset += 1;
            return v;
        }
        if (type == typeof(sbyte))
        {
            sbyte v = (sbyte)bytes[offset];
            offset += 1;
            return v;
        }
        if (type == typeof(short))
        {
            short v = BinaryPrimitives.ReadInt16LittleEndian(bytes.Slice(offset, 2));
            offset += 2;
            return v;
        }
        if (type == typeof(ushort))
        {
            ushort v = BinaryPrimitives.ReadUInt16LittleEndian(bytes.Slice(offset, 2));
            offset += 2;
            return v;
        }
        if (type == typeof(int))
        {
            int v = BinaryPrimitives.ReadInt32LittleEndian(bytes.Slice(offset, 4));
            offset += 4;
            return v;
        }
        if (type == typeof(uint))
        {
            uint v = BinaryPrimitives.ReadUInt32LittleEndian(bytes.Slice(offset, 4));
            offset += 4;
            return v;
        }
        if (type == typeof(long))
        {
            long v = BinaryPrimitives.ReadInt64LittleEndian(bytes.Slice(offset, 8));
            offset += 8;
            return v;
        }
        if (type == typeof(ulong))
        {
            ulong v = BinaryPrimitives.ReadUInt64LittleEndian(bytes.Slice(offset, 8));
            offset += 8;
            return v;
        }
        if (type == typeof(float))
        {
            float v = BinaryPrimitives.ReadSingleLittleEndian(bytes.Slice(offset, 4));
            offset += 4;
            return v;
        }
        if (type == typeof(double))
        {
            double v = BinaryPrimitives.ReadDoubleLittleEndian(bytes.Slice(offset, 8));
            offset += 8;
            return v;
        }
        if (type == typeof(Vector3))
        {
            float x = BinaryPrimitives.ReadSingleLittleEndian(bytes.Slice(offset, 4));
            float y = BinaryPrimitives.ReadSingleLittleEndian(bytes.Slice(offset + 4, 4));
            float z = BinaryPrimitives.ReadSingleLittleEndian(bytes.Slice(offset + 8, 4));
            offset += 12;
            return new Vector3(x, y, z);
        }
        if (type == typeof(Quaternion))
        {
            float x = BinaryPrimitives.ReadSingleLittleEndian(bytes.Slice(offset, 4));
            float y = BinaryPrimitives.ReadSingleLittleEndian(bytes.Slice(offset + 4, 4));
            float z = BinaryPrimitives.ReadSingleLittleEndian(bytes.Slice(offset + 8, 4));
            float w = BinaryPrimitives.ReadSingleLittleEndian(bytes.Slice(offset + 12, 4));
            offset += 16;
            return new Quaternion(x, y, z, w);
        }
        throw new NotSupportedException($"Unsupported [Networked] member type: {type.FullName}");
    }
}
