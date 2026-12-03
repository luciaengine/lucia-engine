using GameEngine.Scripting.Networking;
using System.Net;
using System.Numerics;
using NUnit.Framework;

namespace GameplayNetworkingTests;

public class PacketTests
{
    [Test]
    public void IncompleteDatagramsLeaveTheLastCompleteTickIntact()
    {
        var host = new GameplayServer();
        var client = new GameplayClient();
        var address = new IPEndPoint(IPAddress.Loopback, 8043);
        byte[] response = [];
        host.Send += (_, bytes) => response = bytes;
        for (int i = 0; i < 2; ++i)
        {
            host.Receive(address, client.Outgoing());
            host.Step();
            Assert.That(client.Receive(response), Is.True);
        }
        uint previous = client.Tick;
        client.Move(Vector3.UnitX);
        byte[] input = client.Outgoing();
        for (int size = 0; size < input.Length; ++size)
            host.Receive(address, input[..size]);
        host.Step();
        Assert.That(host.Entities[client.Avatar].Position, Is.EqualTo(Vector3.Zero));
        host.Receive(address, input);
        host.Step();
        for (int size = 0; size < response.Length; ++size)
            Assert.That(client.Receive(response[..size]), Is.False);
        Assert.That(client.Tick, Is.EqualTo(previous));
        Assert.That(client.Acknowledged, Is.Zero);
        Assert.That(client.Receive(response), Is.True);
        Assert.That(client.Acknowledged, Is.EqualTo(1));
    }
}
