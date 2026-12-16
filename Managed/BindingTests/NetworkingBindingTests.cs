using System.Numerics;
using GameEngine.Scripting.Networking;
using NUnit.Framework;

namespace GameEngine.ManagedBindingTests;

/// <summary>Managed networking session, delta replication, RPC, [Networked] packing, and Steam lobby smoke tests.</summary>
[NonParallelizable]
public class NetworkingBindingTests
{
    private sealed class PlayerReplicatedState
    {
        [Networked(Order = 1)]
        public int Health { get; set; }

        [Networked(Order = 2)]
        public float Stamina { get; set; }

        [Networked(Order = 3)]
        public bool IsCrouching { get; set; }

        [Networked(Order = 4)]
        public Vector3 AimDirection;
    }

    /// <summary>[Networked] fields and properties serialize deterministically and round-trip cleanly.</summary>
    [Test]
    public void NetworkedStateSerializerRoundTrips()
    {
        var source = new PlayerReplicatedState
        {
            Health = 87,
            Stamina = 0.65f,
            IsCrouching = true,
            AimDirection = new Vector3(0.25f, -0.5f, 0.75f),
        };

        byte[] packed = NetworkedStateSerializer.Serialize(source);
        Assert.That(packed.Length, Is.GreaterThan(0));

        var restored = new PlayerReplicatedState();
        NetworkedStateSerializer.Deserialize(restored, packed);

        Assert.That(restored.Health, Is.EqualTo(87));
        Assert.That(restored.Stamina, Is.EqualTo(0.65f).Within(1e-6f));
        Assert.That(restored.IsCrouching, Is.True);
        Assert.That(restored.AimDirection.X, Is.EqualTo(0.25f).Within(1e-6f));
        Assert.That(restored.AimDirection.Y, Is.EqualTo(-0.5f).Within(1e-6f));
        Assert.That(restored.AimDirection.Z, Is.EqualTo(0.75f).Within(1e-6f));
    }

    /// <summary>Native C ABI NetworkSession replicates entity state and reliable RPCs over loopback.</summary>
    [Test]
    public void NativeNetworkSessionReplicatesEntitiesAndRpcsOverLoopback()
    {
        using var host = new NetworkSession();
        using var client = new NetworkSession();

        Assert.That(host.StartHost(NetworkTransportKind.Loopback, port: 28955), Is.True);
        Assert.That(client.Connect("loopback://127.0.0.1:28955", NetworkTransportKind.Loopback, port: 28955), Is.True);

        for (int i = 0; i < 6; ++i)
        {
            host.StepTick();
            client.StepTick();
        }

        Assert.That(host.PeerCount, Is.EqualTo(1u));
        Assert.That(client.LocalPeerId, Is.GreaterThanOrEqualTo(2u));

        var initialTx = NetTransformState.FromPositionRotation(new Vector3(4.0f, 2.0f, -8.0f));
        ulong netId = host.RegisterEntity(initialTx, ownerPeerId: host.LocalPeerId, alwaysRelevant: true);
        Assert.That(netId, Is.Not.EqualTo(0UL));

        var replicatedState = new PlayerReplicatedState
        {
            Health = 42,
            Stamina = 0.9f,
            IsCrouching = false,
            AimDirection = new Vector3(1.0f, 0.0f, 0.0f),
        };
        Assert.That(host.SetEntityNetworkedState(netId, replicatedState, 3u), Is.True);

        for (int i = 0; i < 6; ++i)
        {
            host.StepTick();
            client.StepTick();
        }

        Assert.That(client.TryGetEntityTransform(netId, out NetTransformState clientTx, out _, out uint ver), Is.True);
        Assert.That(clientTx.PosX, Is.EqualTo(4.0f).Within(1e-4f));
        Assert.That(clientTx.PosY, Is.EqualTo(2.0f).Within(1e-4f));
        Assert.That(ver, Is.EqualTo(3u));

        Assert.That(client.TryGetEntityState(netId, out byte[] rawState, out _), Is.True);
        var decoded = new PlayerReplicatedState();
        NetworkedStateSerializer.Deserialize(decoded, rawState);
        Assert.That(decoded.Health, Is.EqualTo(42));
        Assert.That(decoded.Stamina, Is.EqualTo(0.9f).Within(1e-5f));

        byte[] pingBytes = [1, 2, 3, 4];
        Assert.That(client.SendRpc(netId, 0xCAFEBABEu, pingBytes, targetPeerId: 1u), Is.True);
        host.StepTick();

        Assert.That(host.TryPollRpc(out NetRpcMessage rpc), Is.True);
        Assert.That(rpc.TargetNetId, Is.EqualTo(netId));
        Assert.That(rpc.MethodHash, Is.EqualTo(0xCAFEBABEu));
        Assert.That(rpc.Payload, Is.EqualTo(pingBytes));

        client.Stop();
        host.Stop();
    }

    /// <summary>SteamLobby gracefully reports inactive state when no Steam client runtime is loaded.</summary>
    [Test]
    public void SteamLobbyReportsEmptyInfoWithoutSteamRuntime()
    {
        using var session = new NetworkSession();
        SteamLobbyInfo info = session.Steam.GetInfo();
        Assert.That(info.InLobby, Is.False);
        Assert.That(session.Steam.ResolveHostAddress(), Is.Empty);
    }
}
