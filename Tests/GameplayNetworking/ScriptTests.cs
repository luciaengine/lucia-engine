using GameEngine.Scripting.Networking;
using System.Net;
using System.Numerics;
using NUnit.Framework;

namespace GameplayNetworkingTests;

public class ScriptTests
{
    private sealed class Score
    {
        [Replicated(2)] public int Points { get; set; }
        [OwnerCall(4)] public void Add(int points) => Points += Math.Clamp(points, 0, 10);
    }

    [Test]
    public void ReflectedOwnerCallAndPropertyConvergeForLateObserver()
    {
        var host = new GameplayServer();
        var clients = new[] { new GameplayClient(), new GameplayClient() };
        var peers = new[] { new IPEndPoint(IPAddress.Loopback, 7341), new IPEndPoint(IPAddress.Loopback, 7342) };
        host.Send += (ep, data) => clients[Array.IndexOf(peers, ep)].Receive(data);
        void Step(int count)
        {
            for (int i = 0; i < count; ++i) host.Receive(peers[i], clients[i].Outgoing());
            host.Step();
        }
        Step(1);
        Step(1);
        var authority = ReplicatedScript.Bind(new Score());
        host.RemoteCall = (entity, method, value) => {
            authority.Invoke(method, value);
            authority.Capture(host, entity.Id);
        };
        clients[0].Call(clients[0].Avatar, 200, 4);
        Step(1);
        Step(2);
        Step(2);
        var observed = new Score();
        ReplicatedScript.Bind(observed).Apply(clients[1].Entities[clients[0].Avatar]);
        Assert.That(observed.Points, Is.EqualTo(10));
        host.Teleport(clients[1].Avatar, Vector3.UnitX * 150);
        Step(2);
        Assert.That(clients[1].Entities.ContainsKey(clients[0].Avatar), Is.False);
        Assert.That(clients[0].Entities.ContainsKey(clients[1].Avatar), Is.False);
        host.Teleport(clients[1].Avatar, Vector3.UnitX * 5);
        Step(2);
        Assert.That(clients[1].Entities[clients[0].Avatar].GetProperty(2), Is.EqualTo(10));
    }
}
