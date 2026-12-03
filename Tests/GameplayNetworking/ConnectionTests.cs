using GameEngine.Scripting.Networking;
using System.Net;
using System.Numerics;
using NUnit.Framework;

namespace GameplayNetworkingTests;

public class ConnectionTests
{
    [Test]
    public void DelayedJoinCannotRecreateDisconnectedAvatar()
    {
        var server = new GameplayServer();
        var client = new GameplayClient();
        var address = new IPEndPoint(IPAddress.Loopback, 8040);
        server.Send += (_, bytes) => client.Receive(bytes);
        var originalJoin = client.Outgoing();
        server.Receive(address, originalJoin);
        server.Step();
        server.Receive(address, client.Outgoing());
        server.Step();
        Assert.That(client.Avatar, Is.Not.Zero);
        server.Receive(address, client.Outgoing(true));
        Assert.That(server.Entities, Is.Empty);
        server.Receive(address, originalJoin);
        server.Step();
        Assert.That(server.Entities, Is.Empty);
    }

    [Test]
    public void OwnerTeleportReplaysPendingInputFromCorrectedPose()
    {
        var server = new GameplayServer();
        var client = new GameplayClient();
        var address = new IPEndPoint(IPAddress.Loopback, 8041);
        server.Send += (_, bytes) => client.Receive(bytes);
        for (int i = 0; i < 2; ++i) { server.Receive(address, client.Outgoing()); server.Step(); }
        client.Move(Vector3.UnitX);
        server.Teleport(client.Avatar, Vector3.UnitZ * 5);
        server.Step();
        Assert.That(client.PredictedPosition, Is.EqualTo(new Vector3(0.3f, 0, 5)));
        Assert.That(client.CorrectionDistance, Is.EqualTo(5));
    }
}

public class CapacityTests
{
    [Test]
    public void PendingInputsStayBoundedThroughAnOutageAndAReusedEndpointDropsOldInputs()
    {
        static Vector3 Move(Vector3 position, Vector3 direction) => position + direction * 0.125f;
        var host = new GameplayServer(Move);
        var client = new GameplayClient(Move);
        var address = new IPEndPoint(IPAddress.Loopback, 8047);
        host.Send += (_, bytes) => client.Receive(bytes);
        void Step()
        {
            host.Receive(address, client.Outgoing());
            host.Step();
        }
        Step();
        Step();
        int accepted = 0;
        for (int i = 0; i < 100; ++i) if (client.Move(Vector3.UnitX)) ++accepted;
        Assert.That(accepted, Is.EqualTo(32));
        var delayed = client.Outgoing();
        for (int i = 0; i < accepted; ++i) Step();
        Assert.That(client.PredictedPosition.X, Is.EqualTo(4));
        Assert.That(host.Entities[client.Avatar].Position, Is.EqualTo(client.PredictedPosition));
        uint oldId = client.Avatar;
        for (int i = 0; i <= 5 * GameplayServer.TickRate; ++i) host.Step();
        Assert.That(host.Entities, Is.Empty);
        client = new GameplayClient(Move);
        Step();
        Step();
        Assert.That(client.Avatar, Is.Not.EqualTo(oldId));
        host.Receive(address, delayed);
        host.Step();
        Assert.That(client.Acknowledged, Is.Zero);
        Assert.That(client.Entities[client.Avatar].Position, Is.EqualTo(Vector3.Zero));
    }
}
