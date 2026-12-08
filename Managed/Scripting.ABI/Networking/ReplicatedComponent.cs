using System.Runtime.InteropServices;
using GameEngine.ECS;

namespace GameEngine.Scripting.Networking;

/// <summary>Replicates up to four explicitly named 32-bit scalar fields of a reflected C# ECS component.</summary>
public sealed class ReplicatedComponent<T> where T : unmanaged, IComponent
{
    private readonly int[] m_Offsets;

    /// <summary>Field order defines wire slots 0 through 3. Build the binding once for each component layout.</summary>
    public ReplicatedComponent(params string[] fields)
    {
        if (fields.Length is < 1 or > 4 || fields.Distinct().Count() != fields.Length)
            throw new ArgumentException("Select one to four distinct fields.", nameof(fields));
        m_Offsets = new int[fields.Length];
        for (int i = 0; i < fields.Length; ++i)
        {
            if (!ComponentType<T>.TryGetField(fields[i], out var field) || field.Size != 4 ||
                field.Type is not (ComponentFieldType.Int32 or ComponentFieldType.UInt32 or ComponentFieldType.Float))
                throw new ArgumentException($"{typeof(T).Name}.{fields[i]} must be a reflected int, uint, or float.", nameof(fields));
            m_Offsets[i] = checked((int)field.Offset);
        }
    }

    /// <summary>Publish only the selected fields from the authoritative component.</summary>
    public void Capture(GameplayServer server, EntityId entity, in T component)
    {
        var bytes = MemoryMarshal.AsBytes(MemoryMarshal.CreateReadOnlySpan(in component, 1));
        for (int i = 0; i < m_Offsets.Length; ++i)
            server.SetProperty(entity, MemoryMarshal.Read<int>(bytes[m_Offsets[i]..]), i);
    }

    /// <summary>Merge received fields into the local component, preserving every unselected field.</summary>
    public void Apply(NetworkEntity entity, ref T component)
    {
        var bytes = MemoryMarshal.AsBytes(MemoryMarshal.CreateSpan(ref component, 1));
        for (int i = 0; i < m_Offsets.Length; ++i)
        {
            int value = entity.GetProperty(i);
            MemoryMarshal.Write(bytes[m_Offsets[i]..], in value);
        }
    }
}
