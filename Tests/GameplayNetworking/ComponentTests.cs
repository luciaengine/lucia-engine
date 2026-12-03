using System.Numerics;
using System.Runtime.InteropServices;
using GameEngine.Scripting;
using GameEngine.Scripting.Networking;
using NUnit.Framework;

namespace GameplayNetworkingTests;

[StructLayout(LayoutKind.Sequential)]
public struct AvatarStats : IComponent
{
    public Vector3 LocalAim;
    public uint Score;
    public float Stamina;
}

public class ComponentTests
{
    [Test]
    public void GeneratedComponentSchemaSelectsOnlyTheAuthoredFields()
    {
        var binding = new ReplicatedComponent<AvatarStats>(nameof(AvatarStats.Score), nameof(AvatarStats.Stamina));
        var host = new GameplayServer();
        uint id = host.Spawn(default);
        var source = new AvatarStats { LocalAim = Vector3.UnitZ, Score = uint.MaxValue, Stamina = 4.125f };
        var replica = new AvatarStats { LocalAim = Vector3.UnitY };
        binding.Capture(host, id, source);
        binding.Apply(host.Entities[id], ref replica);
        Assert.That(replica.Score, Is.EqualTo(uint.MaxValue));
        Assert.That(replica.Stamina, Is.EqualTo(4.125f));
        Assert.That(replica.LocalAim, Is.EqualTo(Vector3.UnitY));
        Assert.Throws<ArgumentException>(() => new ReplicatedComponent<AvatarStats>(nameof(AvatarStats.LocalAim)));
    }
}
