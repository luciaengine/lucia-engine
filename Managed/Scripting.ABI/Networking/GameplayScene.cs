namespace GameEngine.Scripting.Networking;

/// <summary>Maps replicated IDs to prefab instances in one ECS world. Use on the game thread while its scene is loaded.</summary>
public sealed class GameplayScene
{
    private readonly record struct Replica(EntityId Root, Transform Pose);
    private readonly Dictionary<uint, Replica> m_Roots = new();
    private readonly List<uint> m_Removed = new();
    private readonly EntityCommands m_Commands;
    private readonly Func<NetworkEntity, PrefabRef> m_Prefab;
    private double m_DisplayTick;
    private bool m_ClockStarted;

    public GameplayScene(EntityCommands commands, Func<NetworkEntity, PrefabRef> prefab)
    {
        m_Commands = commands;
        m_Prefab = prefab;
    }

    /// <summary>Local ECS root of a spawned network entity.</summary>
    public bool TryGetRoot(uint id, out Entity local)
    {
        if (m_Roots.TryGetValue(id, out var replica))
        {
            local = new Entity(replica.Root);
            return true;
        }
        local = Entity.None;
        return false;
    }

    public int Count => m_Roots.Count;

    /// <summary>Mirror the server's authoritative transforms after stepping the simulation.</summary>
    public void Synchronize(GameplayServer server)
    {
        foreach (var entity in server.Entities.Values)
            Present(entity, entity.Transform);
        RemoveMissing(server.Entities);
    }

    /// <summary>Present one rendered frame. The owner uses prediction and observers play a delayed, monotonic clock.</summary>
    public void Synchronize(GameplayClient client, double elapsedSeconds)
    {
        if (client.Avatar == 0) return;
        if (!double.IsFinite(elapsedSeconds) || elapsedSeconds < 0) throw new ArgumentOutOfRangeException(nameof(elapsedSeconds));
        const int delayTicks = 5;
        double target = Math.Max(0, (double)client.Tick - delayTicks);
        if (!m_ClockStarted)
        {
            m_DisplayTick = target;
            m_ClockStarted = true;
        }
        double rate = Math.Clamp(1 + (target - m_DisplayTick) * 0.1, 0.85, 1.15);
        m_DisplayTick = Math.Min(client.Tick, m_DisplayTick + Math.Clamp(elapsedSeconds, 0, 0.25) * GameplayServer.TickRate * rate);
        foreach (var entity in client.Entities.Values)
        {
            Transform at = entity.Transform;
            if (entity.Id == client.Avatar)
                at.Position = WorldPosition.FromVector3(client.PredictedPosition);
            else
                entity.History.TryDisplayTransform(m_DisplayTick, out at);
            Present(entity, at);
        }
        RemoveMissing(client.Entities);
    }

    private void Present(NetworkEntity entity, Transform at)
    {
        if (m_Roots.TryGetValue(entity.Id, out var replica))
        {
            var previous = replica.Pose;
            if (at.Position.X == previous.Position.X && at.Position.Y == previous.Position.Y && at.Position.Z == previous.Position.Z &&
                at.Basis.Column0 == previous.Basis.Column0 && at.Basis.Column1 == previous.Basis.Column1 &&
                at.Basis.Column2 == previous.Basis.Column2)
                return;
            m_Commands.SetComponent(replica.Root, at);
            m_Roots[entity.Id] = new(replica.Root, at);
        }
        else
        {
            var prefab = m_Prefab(entity);
            if (prefab.IsNone) return;
            EntityId local = m_Commands.Spawn(prefab, at);
            if (local != 0) m_Roots.Add(entity.Id, new(local, at));
        }
    }

    private void RemoveMissing(IReadOnlyDictionary<uint, NetworkEntity> live)
    {
        m_Removed.Clear();
        foreach (uint id in m_Roots.Keys)
            if (!live.ContainsKey(id)) m_Removed.Add(id);
        foreach (uint id in m_Removed)
        {
            m_Commands.Despawn(m_Roots[id].Root);
            m_Roots.Remove(id);
        }
    }

    /// <summary>Despawn every local replica before releasing this scene or reusing it for a new connection.</summary>
    public void Clear()
    {
        foreach (var replica in m_Roots.Values) m_Commands.Despawn(replica.Root);
        m_Roots.Clear();
        m_ClockStarted = false;
    }
}
