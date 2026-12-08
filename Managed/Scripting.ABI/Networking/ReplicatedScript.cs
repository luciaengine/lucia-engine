using System.Diagnostics.CodeAnalysis;
using System.Reflection;

namespace GameEngine.Scripting.Networking;

/// <summary>Assigns an integer script property a wire slot from 0 through 3.</summary>
[AttributeUsage(AttributeTargets.Property)]
public sealed class ReplicatedAttribute(int slot) : Attribute
{
    public int Slot { get; } = slot;
}

/// <summary>Exposes an explicitly numbered void method with one integer argument to the owning client.</summary>
[AttributeUsage(AttributeTargets.Method)]
public sealed class OwnerCallAttribute(byte id) : Attribute
{
    public byte Id { get; } = id;
}

/// <summary>A replicated script instance. Bind once per entity and use Capture or Apply on the game thread.</summary>
public sealed class ReplicatedScript
{
    private readonly List<(int Slot, Func<int> Get, Action<int> Set)> m_Properties = new();
    private readonly Dictionary<byte, Action<int>> m_Calls = new();

    public static ReplicatedScript Bind<[DynamicallyAccessedMembers(DynamicallyAccessedMemberTypes.PublicProperties |
        DynamicallyAccessedMemberTypes.PublicMethods)] T>(T script) where T : class
    {
        var binding = new ReplicatedScript();
        var slots = new HashSet<int>();
        foreach (var property in typeof(T).GetProperties(BindingFlags.Instance | BindingFlags.Public))
        {
            var field = property.GetCustomAttribute<ReplicatedAttribute>();
            if (field == null) continue;
            if (field.Slot is < 0 or >= 4 || !slots.Add(field.Slot) || property.PropertyType != typeof(int) ||
                property.GetMethod == null || property.SetMethod == null || property.GetIndexParameters().Length != 0)
                throw new ArgumentException($"Replicated property {property.Name} needs a unique slot 0–3 and integer getter and setter.");
            binding.m_Properties.Add((field.Slot, property.GetMethod.CreateDelegate<Func<int>>(script),
                property.SetMethod.CreateDelegate<Action<int>>(script)));
        }
        foreach (var method in typeof(T).GetMethods(BindingFlags.Instance | BindingFlags.Public))
        {
            var call = method.GetCustomAttribute<OwnerCallAttribute>();
            if (call != null)
                binding.m_Calls.Add(call.Id, method.CreateDelegate<Action<int>>(script));
        }
        return binding;
    }

    public void Capture(GameplayServer server, EntityId entity)
    {
        foreach (var field in m_Properties)
            server.SetProperty(entity, field.Get(), field.Slot);
    }

    public void Apply(NetworkEntity entity)
    {
        foreach (var field in m_Properties)
            field.Set(entity.GetProperty(field.Slot));
    }

    public bool Invoke(byte method, int argument)
    {
        if (!m_Calls.TryGetValue(method, out var call)) return false;
        call(argument);
        return true;
    }
}
