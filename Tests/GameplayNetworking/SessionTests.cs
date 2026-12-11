using GameEngine.Scripting.Networking;
using System.Net;
using System.Numerics;
using NUnit.Framework;

namespace GameplayNetworkingTests;

[FixtureLifeCycle(LifeCycle.InstancePerTestCase)]
public class SessionTests
{
    private readonly GameplayServer m_Server = new();
    private readonly GameplayClient m_Client = new();
    private readonly IPEndPoint m_Address = new(IPAddress.Loopback, 8000);
    private byte[] m_Last = [];

    [SetUp]
    public void Connect()
    {
        m_Server.Send += (_, data) => m_Last = data;
        Exchange();
        Exchange();
    }

    private void Exchange()
    {
        m_Server.Receive(m_Address, m_Client.Outgoing());
        m_Server.Step();
        Assert.That(m_Client.Receive(m_Last), Is.True);
    }

    [Test]
    public void DroppedAndReorderedMovementReplaysOnlyUnacknowledgedInputs()
    {
        m_Client.Move(Vector3.UnitX);
        byte[] first = m_Client.Outgoing();
        m_Client.Move(Vector3.UnitX);
        m_Server.Receive(m_Address, m_Client.Outgoing());
        m_Server.Receive(m_Address, first);
        m_Server.Step();
        var stale = m_Last;
        Assert.That(m_Client.Receive(stale), Is.True);
        Assert.That(m_Client.Acknowledged, Is.EqualTo(1));
        Assert.That(m_Client.PredictedPosition.X, Is.EqualTo(0.6f).Within(1e-5));
        Exchange();
        Assert.That(m_Client.Receive(stale), Is.False);
        Assert.That(m_Client.PredictedPosition, Is.EqualTo(m_Server.Entities[m_Client.Avatar].Position));
        Assert.That(m_Client.CorrectionDistance, Is.Zero);
    }

    [Test]
    public void RefusedSpawnClearsPredictionAndAcceptedSpawnGetsAuthoritativeId()
    {
        uint result = uint.MaxValue;
        m_Client.SpawnResolved += id => result = id;
        Assert.That(m_Client.RequestSpawn(), Is.True);
        Assert.That(m_Client.PredictedSpawn.HasValue, Is.True);
        Exchange();
        Assert.That(result, Is.Zero);
        Assert.That(m_Client.PredictedSpawn.HasValue, Is.False);
        m_Server.AllowPredictedSpawn = _ => true;
        m_Client.RequestSpawn();
        Exchange();
        Assert.That(m_Client.Entities[result].Owner, Is.EqualTo(m_Client.Avatar));
    }

    [Test]
    public void RemoteCallsRequireOwnershipAndDoNotRepeat()
    {
        int count = 0;
        m_Server.RemoteCall = (entity, _, value) => { ++count; m_Server.SetProperty(entity.Id, value); };
        m_Client.Call(m_Server.Spawn(default), 7);
        Exchange();
        Assert.That(count, Is.Zero);
        m_Client.Call(m_Client.Avatar, 23);
        var duplicate = m_Client.Outgoing();
        Exchange();
        m_Server.Receive(m_Address, duplicate);
        Exchange();
        Assert.That(count, Is.EqualTo(1));
        Assert.That(m_Client.Entities[m_Client.Avatar].GetProperty(), Is.EqualTo(23));
    }

    [Test]
    public void LifetimeAndRelevancyRecoverAfterLostMessages()
    {
        uint entity = m_Server.Spawn(new Vector3(40, 0, 0));
        for (int i = 0; i < 4; ++i) Exchange();
        Assert.That(m_Client.Entities[entity].Position.X, Is.EqualTo(40));
        byte[] old = m_Last;
        m_Server.Teleport(entity, new Vector3(200, 0, 0));
        m_Server.Step();
        Exchange();
        Assert.That(m_Client.Entities.ContainsKey(entity), Is.False);
        m_Server.Teleport(entity, Vector3.One);
        Exchange();
        Assert.That(m_Client.Entities[entity].Position, Is.EqualTo(Vector3.One));
        m_Server.Despawn(entity);
        uint replacement = m_Server.Spawn(Vector3.UnitY);
        Exchange();
        Assert.That(m_Client.Receive(old), Is.False);
        Assert.That(m_Client.Entities.ContainsKey(entity), Is.False);
        Assert.That(m_Client.Entities.ContainsKey(replacement), Is.True);
        Assert.That(replacement & 31u, Is.EqualTo(entity & 31u));
        Assert.That(replacement, Is.Not.EqualTo(entity));
    }
}
