using GameEngine.Scripting.Networking;
using System.Numerics;
using NUnit.Framework;

namespace GameplayNetworkingTests;

public class MovementTests
{
    [Test]
    public void RewindExpiresAndDoesNotInterpolateAcrossTeleport()
    {
        var history = new PoseHistory(4);
        for (uint tick = 1; tick <= 5; ++tick)
            history.Record(tick, Vector3.UnitX * tick, 0);
        Assert.That(history.TrySample(1, out _), Is.False);
        Assert.That(history.TrySample(4.5, out var pose), Is.True);
        Assert.That(pose.X, Is.EqualTo(4.5f));
        history.Record(6, Vector3.UnitX * 100, 1);
        Assert.That(history.TrySample(5.5, out pose), Is.True);
        Assert.That(pose.X, Is.EqualTo(5));
        Assert.That(history.TrySample(6, out pose), Is.True);
        Assert.That(pose.X, Is.EqualTo(100));
        Assert.That(history.TrySample(7, out _), Is.False);
    }
}

public class BudgetTests
{
    [Test]
    public void FullTransformsFitBudgetAndNearestSetEventuallyReceivesEveryBasis()
    {
        var server = new GameplayServer();
        var client = new GameplayClient();
        var endpoint = new System.Net.IPEndPoint(System.Net.IPAddress.Loopback, 8712);
        var rotation = Quaternion.CreateFromAxisAngle(Vector3.UnitY, 1);
        for (int i = 1; i <= 100; ++i)
        {
            var id = server.Spawn(Vector3.UnitX * i);
            server.SetTransform(id, Vector3.UnitX * i, rotation, new Vector3(2));
        }
        server.Send += (_, bytes) => {
            Assert.That(bytes.Length, Is.LessThanOrEqualTo(1200));
            Assert.That(client.Receive(bytes), Is.True);
        };
        for (int i = 0; i < 40; ++i) { server.Receive(endpoint, client.Outgoing()); server.Step(); }
        Assert.That(client.Entities, Has.Count.EqualTo(24));
        foreach (var e in client.Entities.Values.Where(e => e.Id != client.Avatar))
        {
            Assert.That(e.Position.X, Is.LessThanOrEqualTo(23));
            Assert.That(e.Scale, Is.EqualTo(new Vector3(2)));
            Assert.That(Quaternion.Dot(e.Rotation, rotation), Is.EqualTo(1).Within(1e-5));
        }
    }
}
