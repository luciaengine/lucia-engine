using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Net;
using System.Numerics;
using System.Threading;
using GameEngine.ECS;
using GameEngine.Scripting;
using GameEngine.Scripting.Networking;

/// <summary>A deterministic input route driven by the ordinary packaged game-system lifecycle.</summary>
public sealed partial class NetworkRoute : GameSystem
{
    private GameplayScene m_Scene = null!;
    private readonly RouteScore m_Score = new();
    private ReplicatedScript m_Calls = null!;
    private ReplicatedComponent<RouteStats> m_Fields = null!;
    private int m_AppliedScore;
    private readonly List<uint> m_DirtyScores = new();
    private readonly Stopwatch m_Clock = Stopwatch.StartNew();
    private GameplayServer? m_Server;
    private GameplayClient? m_Client;
    private GameplaySocket m_Socket = null!;
    private IPEndPoint m_Destination = null!;
    private StreamWriter m_Trace = null!;
    private string m_Path = "";
    private int m_Direction = 1, m_Inputs, m_RouteLength;
    private double m_Next, m_PreviousFrame;
    private float m_Correction;
    private int m_Bytes;
    private static readonly PrefabRef s_Marker = new(AssetGuid.Parse("779ec969-6a1e-4e16-bbbc-38800fd76b3b"));

    public override void OnCreate()
    {
        m_Path = Environment.GetEnvironmentVariable("GE_ROUTE_LOG")!;
        if (string.IsNullOrEmpty(m_Path)) { Enabled = false; return; }
        m_Scene = new GameplayScene(Commands, _ => s_Marker);
        m_Calls = ReplicatedScript.Bind(m_Score);
        m_Fields = new ReplicatedComponent<RouteStats>(nameof(RouteStats.Points));
        m_Trace = new StreamWriter(m_Path) { AutoFlush = true };
        int port = int.Parse(Environment.GetEnvironmentVariable("GE_ROUTE_PORT")!);
        m_Destination = new IPEndPoint(IPAddress.Loopback, port);
        if (Environment.GetEnvironmentVariable("GE_ROUTE_ROLE") == "server")
        {
            m_Socket = new GameplaySocket(m_Destination);
            m_Server = new GameplayServer { Tiered = Environment.GetEnvironmentVariable("GE_ROUTE_UNIFORM") != "1" };
            for (int i = 0; i < 10; ++i) m_Server.Spawn(new Vector3(35 + i, 0, 0));
            m_Server.Send += (endpoint, data) => { m_Bytes += data.Length; m_Socket.Send(endpoint, data); };
            m_Server.AllowPredictedSpawn = _ => true;
            m_Server.RemoteCall = ApplyOwnerCall;
        }
        else
        {
            m_Socket = new GameplaySocket(new IPEndPoint(IPAddress.Loopback, 0));
            m_Client = new GameplayClient();
            m_Direction = Environment.GetEnvironmentVariable("GE_ROUTE_DIRECTION") == "-1" ? -1 : 1;
        }
        m_Next = m_Clock.Elapsed.TotalSeconds;
    }

    public override void OnUpdate(float deltaTime)
    {
        if (m_Trace == null) return;
        if (File.Exists(m_Path + ".stop"))
        {
            if (m_Client != null) m_Socket.Send(m_Destination, m_Client.Outgoing(true));
            Application.RequestExit();
            return;
        }
        double now = m_Clock.Elapsed.TotalSeconds;
        double elapsed = now - m_PreviousFrame;
        m_PreviousFrame = now;
        if (now < m_Next)
        {
            if (m_Client != null) m_Scene.Synchronize(m_Client, elapsed);
            Thread.Sleep(1);
            return;
        }
        m_Next = Math.Max(m_Next + 1.0 / GameplayServer.TickRate, now);

        m_Bytes = 0;
        if (m_Server != null)
        {
            long start = Stopwatch.GetTimestamp();
            foreach (uint id in m_DirtyScores)
            {
                if (m_Scene.TryGetRoot(id, out var root) && m_Server.Entities.ContainsKey(id))
                {
                    var stored = ComponentType<RouteStats>.Get(World, root.Id);
                    m_Fields.Capture(m_Server, id, stored);
                }
            }
            m_DirtyScores.Clear();
            m_Socket.Pump(m_Server.Receive);
            m_Server.Step();
            m_Scene.Synchronize(m_Server);
            double us = Stopwatch.GetElapsedTime(start).TotalMicroseconds;
            m_Trace.WriteLine(FormattableString.Invariant($"S {m_Server.Tick} {us:F2} {m_Bytes} {m_Server.NearRecords} {m_Server.FarRecords} {State(m_Server.Entities)} {m_Scene.Count} {now:R}"));
        }
        else
        {
            var client = m_Client!;
            m_Socket.Pump((source, data) => {
                if (!source.Equals(m_Destination)) return;
                m_Bytes += data.Length;
                if (client.Receive(data))
                {
                    m_Correction = Math.Max(m_Correction, client.CorrectionDistance);
                }
            });
            if (m_Inputs < 60 && client.Move(Vector3.UnitX * (m_Inputs < 40 ? m_Direction : -m_Direction))) ++m_Inputs;
            else if (m_Inputs == 60 && client.RequestSpawn()) ++m_Inputs;
            else if (m_Inputs == 61 && client.Call(client.Avatar, 27, method: 1)) ++m_Inputs;
            else if (m_Inputs >= 62)
            {
                if (m_RouteLength == 0 && File.Exists(m_Path + ".measure"))
                    int.TryParse(File.ReadAllText(m_Path + ".measure"), out m_RouteLength);
                int step = m_Inputs - 62;
                if (step < m_RouteLength && client.Move(Vector3.UnitX * (step % 200 < 100 ? m_Direction : -m_Direction)))
                    ++m_Inputs;
            }
            byte[] outbound = client.Outgoing();
            m_Socket.Send(m_Destination, outbound);
            m_Scene.Synchronize(client, elapsed);
            if (client.Entities.TryGetValue(client.Avatar, out var avatar) && avatar.GetProperty() != m_AppliedScore &&
                m_Scene.TryGetRoot(avatar.Id, out var root))
            {
                if (World.HasComponent(root.Id, ComponentType<RouteStats>.CachedId))
                    m_AppliedScore = ComponentType<RouteStats>.Get(World, root.Id).Points;
                if (m_AppliedScore != avatar.GetProperty())
                {
                    RouteStats stats = default;
                    m_Fields.Apply(avatar, ref stats);
                    Commands.SetComponent(root.Id, stats);
                }
            }
            m_Trace.WriteLine(FormattableString.Invariant($"C {client.Tick} {client.Avatar} {client.Acknowledged} {m_Correction:F6} {m_Bytes} {State(client.Entities)} {outbound.Length} {m_Scene.Count} {m_AppliedScore}"));
        }
    }

    private void ApplyOwnerCall(NetworkEntity entity, byte method, int value)
    {
        if (!m_Scene.TryGetRoot(entity.Id, out var root)) return;
        m_Score.Stats = new RouteStats { Points = entity.GetProperty() };
        if (!m_Calls.Invoke(method, value)) return;
        Commands.SetComponent(root.Id, m_Score.Stats);
        m_DirtyScores.Add(entity.Id);
    }

    private static string State(IReadOnlyDictionary<uint, NetworkEntity> entities)
        => string.Join(";", entities.Values.OrderBy(e => e.Id).Select(e => FormattableString.Invariant(
            $"{e.Id},{e.Owner},{e.Position.X:R},{e.Position.Y:R},{e.Position.Z:R},{e.GetProperty()}")));

    public override void OnDestroy()
    {
        m_Trace?.Dispose();
        m_Socket?.Dispose();
    }
}
