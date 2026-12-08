using System.Net;
using System.Numerics;
using System.Security.Cryptography;

namespace GameEngine.Scripting.Networking;

/// <summary>Authoritative world. Receive datagrams and advance once per fixed simulation tick on the game thread.</summary>
public sealed class GameplayServer
{
    private const int SlotBits = 10;
    private const int SlotMask = (1 << SlotBits) - 1;
    private const int OwnedLimit = GameplayProtocol.EntityLimit;

    private sealed class Peer
    {
        public required ulong Nonce;
        public required ulong Token;
        public required ulong Cookie;
        public required uint Avatar;
        public uint Seen, Ack, SpawnSequence, SpawnId;
        public readonly SortedDictionary<uint, InputFrame> Pending = new();
    }

    private readonly record struct Candidate(NetworkEntity Entity, int Priority, float Distance);
    private readonly List<Candidate> m_Candidates = new();
    private readonly Dictionary<IPEndPoint, Peer> m_Peers = new();
    private readonly Dictionary<uint, NetworkEntity> m_Entities = new();
    // A sorted X-axis sweep gives all peers one shared broad phase per server tick.
    private readonly List<NetworkEntity> m_Spatial = new(GameplayProtocol.EntityLimit);
    private const uint ChallengeTicks = 5 * TickRate;
    private readonly HashSet<ulong> m_Retired = new();
    private byte[] m_Secret = RandomNumberGenerator.GetBytes(32);
    private readonly uint[] m_Generations = new uint[SlotMask];
    private readonly Stack<int> m_Free = new(Enumerable.Range(0, SlotMask).Reverse());

    private ulong Cookie(IPEndPoint source, ulong nonce, uint bucket)
    {
        using var buffer = new MemoryStream(40);
        using var writer = new BinaryWriter(buffer);
        writer.Write(source.Address.GetAddressBytes());
        writer.Write((ushort)source.Port);
        writer.Write(nonce);
        writer.Write(bucket);
        return BitConverter.ToUInt64(HMACSHA256.HashData(m_Secret, buffer.ToArray())) | 1;
    }
    private readonly Func<Vector3, Vector3, Vector3> m_Move;

    /// <summary>Supply the same deterministic, one-tick character movement on the server and its predicting clients.</summary>
    public GameplayServer(Func<Vector3, Vector3, Vector3>? move = null) => m_Move = move ?? GameplayProtocol.Move;

    public uint Tick { get; private set; }
    public const int TickRate = GameplayProtocol.TickRate;
    public const float MovementSpeed = 9;
    public bool Tiered { get; set; } = true;
    public IReadOnlyDictionary<uint, NetworkEntity> Entities => m_Entities;
    public event Action<IPEndPoint, byte[]>? Send;
    public Func<uint, bool>? AllowPredictedSpawn { get; set; }
    public Action<NetworkEntity, byte, int>? RemoteCall { get; set; }
    public int NearRecords { get; private set; }
    public int FarRecords { get; private set; }

    public uint Spawn(Vector3 position, uint owner = 0)
    {
        ValidatePosition(position);
        if (owner != 0 && (!m_Entities.TryGetValue(owner, out var avatar) || avatar.Owner != owner ||
            m_Entities.Values.Count(entity => entity.Owner == owner) >= OwnedLimit))
            return 0;
        if (!m_Free.TryPop(out int slot))
            return 0;
        uint id = (m_Generations[slot] << SlotBits) | (uint)(slot + 1);
        m_Entities.Add(id, new NetworkEntity { Id = id, Owner = owner, Position = position });
        return id;
    }

    public bool Despawn(uint id)
    {
        // Avatars outlive every other entity owned by the connection.
        if (m_Peers.Values.Any(peer => peer.Avatar == id))
            return false;
        return Release(id);
    }

    private bool Release(uint id)
    {
        if (!m_Entities.Remove(id)) return false;
        int slot = (int)(id & SlotMask) - 1;
        if (++m_Generations[slot] < (1u << (32 - SlotBits)))
            m_Free.Push(slot);
        return true;
    }

    private static void ValidatePosition(Vector3 position)
    {
        if (!float.IsFinite(position.X) || !float.IsFinite(position.Y) || !float.IsFinite(position.Z))
            throw new ArgumentOutOfRangeException(nameof(position));
    }

    /// <summary>Set a continuous transform. Teleport starts a new interpolation interval.</summary>
    public void SetTransform(uint id, Vector3 position, Quaternion rotation, Vector3 scale)
    {
        ValidatePosition(position);
        ValidatePosition(scale);
        float norm = rotation.LengthSquared();
        if (!float.IsFinite(norm) || norm < 1e-8f)
            throw new ArgumentOutOfRangeException(nameof(rotation));
        var entity = m_Entities[id];
        entity.Position = position;
        entity.Rotation = Quaternion.Normalize(rotation);
        entity.Scale = scale;
    }

    public void SetProperty(uint id, int value, int slot = 0) => m_Entities[id].Properties[slot] = value;

    public void Teleport(uint id, Vector3 position)
    {
        ValidatePosition(position);
        var entity = m_Entities[id];
        entity.Position = position;
        ++entity.Epoch;
    }

    public bool TryRewind(EntityId entity, double tick, out Vector3 position)
    {
        position = default;
        return m_Entities.TryGetValue(entity, out var state) && state.History.TrySample(tick, out position);
    }

    public void Receive(IPEndPoint source, byte[] packet)
    {
        if (packet.Length is < 13 or > GameplayProtocol.DatagramLimit)
            return;
        using var reader = new BinaryReader(new MemoryStream(packet, false));
        if (reader.ReadUInt32() != GameplayProtocol.Magic)
            return;
        var type = (Message)reader.ReadByte();
        ulong nonce = reader.ReadUInt64();
        m_Peers.TryGetValue(source, out var peer);
        if (peer == null && nonce != 0 && type == Message.Join && packet.Length == 13)
        {
            Challenge(source, nonce);
            return;
        }
        if (peer == null && type == Message.Confirm && packet.Length == 21 && nonce != 0)
        {
            ulong cookie = reader.ReadUInt64();
            uint bucket = Tick / ChallengeTicks;
            if (m_Retired.Contains(cookie)) return;
            if (cookie != Cookie(source, nonce, bucket) && (bucket == 0 || cookie != Cookie(source, nonce, bucket - 1)))
            {
                Challenge(source, nonce);
                return;
            }
            uint avatar = Spawn(Vector3.Zero);
            if (avatar == 0) return;
            m_Entities[avatar] = new NetworkEntity { Id = avatar, Owner = avatar };
            m_Peers.Add(source, new Peer { Nonce = nonce, Cookie = cookie,
                Token = BitConverter.ToUInt64(RandomNumberGenerator.GetBytes(8)), Avatar = avatar, Seen = Tick });
            return;
        }
        if (peer == null || peer.Nonce != nonce || packet.Length < 21 || reader.ReadUInt64() != peer.Token)
            return;
        if (type == Message.Leave && packet.Length == 21)
        {
            Disconnect(source, peer);
            return;
        }
        if (type != Message.Input || packet.Length < 22)
            return;
        int count = reader.ReadByte();
        if (count > GameplayProtocol.BatchLimit || packet.Length != 22 + 26 * count)
            return;
        Span<InputFrame> frames = stackalloc InputFrame[GameplayProtocol.BatchLimit];
        try
        {
            for (int i = 0; i < count; ++i)
            {
                var frame = new InputFrame(reader.ReadUInt32(), GameplayProtocol.ReadVector(reader),
                    (Command)reader.ReadByte(), reader.ReadUInt32(), reader.ReadByte(), reader.ReadInt32());
                if (frame.Direction.LengthSquared() > 1.00001f || frame.Command > Command.Call)
                    return;
                frames[i] = frame;
            }
        }
        catch (InvalidDataException) { return; }
        peer.Seen = Tick;
        foreach (var frame in frames[..count])
            if (frame.Sequence > peer.Ack && frame.Sequence - peer.Ack <= GameplayProtocol.PendingLimit)
                peer.Pending.TryAdd(frame.Sequence, frame);
    }

    private void Challenge(IPEndPoint source, ulong nonce)
    {
        using var challenge = GameplayProtocol.Writer(Message.Challenge, nonce);
        challenge.Write(Cookie(source, nonce, Tick / ChallengeTicks));
        Send?.Invoke(source, GameplayProtocol.Finish(challenge));
    }

    public bool TryRewindTransform(EntityId entity, double tick, out Transform transform)
    {
        transform = default;
        return m_Entities.TryGetValue(entity, out var state) && state.History.TryTransform(tick, out transform);
    }

    private void Disconnect(IPEndPoint endpoint, Peer peer)
    {
        m_Peers.Remove(endpoint);
        if (m_Retired.Count >= 128)
        {
            m_Secret = RandomNumberGenerator.GetBytes(32);
            m_Retired.Clear();
        }
        m_Retired.Add(peer.Cookie);
        foreach (uint id in m_Entities.Values.Where(e => e.Owner == peer.Avatar).Select(e => e.Id).ToArray())
            Release(id);
    }

    public void Step()
    {
        Tick = checked(Tick + 1);
        foreach (var (endpoint, peer) in m_Peers.ToArray())
        {
            if (Tick - peer.Seen > 5 * TickRate)
            {
                Disconnect(endpoint, peer);
                continue;
            }
            if (!peer.Pending.Remove(peer.Ack + 1, out var input))
                continue;
            peer.Ack = input.Sequence;
            var avatar = m_Entities[peer.Avatar];
            avatar.Position = m_Move(avatar.Position, input.Direction);
            if (input.Command == Command.Spawn)
            {
                peer.SpawnSequence = input.Sequence;
                peer.SpawnId = AllowPredictedSpawn?.Invoke(peer.Avatar) == true ? Spawn(avatar.Position, peer.Avatar) : 0;
            }
            if (input.Command == Command.Call && m_Entities.TryGetValue(input.Target, out var target) && target.Owner == peer.Avatar)
                RemoteCall?.Invoke(target, input.Method, input.Argument);
        }
        m_Spatial.Clear();
        m_Spatial.AddRange(m_Entities.Values);
        m_Spatial.Sort(static (a, b) => a.Position.X.CompareTo(b.Position.X));
        foreach (var entity in m_Spatial)
            entity.History.Record(Tick, entity.Position, entity.Rotation, entity.Scale, entity.Epoch);
        NearRecords = FarRecords = 0;
        foreach (var (endpoint, peer) in m_Peers)
            Snapshot(endpoint, peer);
    }

    private void Snapshot(IPEndPoint endpoint, Peer peer)
    {
        using var writer = GameplayProtocol.Writer(Message.Snapshot, peer.Nonce);
        writer.Write(peer.Token);
        writer.Write(Tick);
        writer.Write(peer.Avatar);
        writer.Write(peer.Ack);
        writer.Write(peer.SpawnSequence);
        writer.Write(peer.SpawnId);
        var center = m_Entities[peer.Avatar].Position;
        m_Candidates.Clear();
        int first = LowerBound(center.X - 128);
        for (int i = first; i < m_Spatial.Count && m_Spatial[i].Position.X <= center.X + 128; ++i)
            Consider(m_Spatial[i]);
        foreach (var owned in m_Entities.Values)
            if (owned.Owner == peer.Avatar && Math.Abs(owned.Position.X - center.X) > 128)
                Consider(owned);
        m_Candidates.Sort(static (a, b) =>
        {
            int order = a.Priority.CompareTo(b.Priority);
            if (order == 0) order = a.Distance.CompareTo(b.Distance);
            return order != 0 ? order : a.Entity.Id.CompareTo(b.Entity.Id);
        });
        int count = Math.Min(GameplayProtocol.EntityLimit, m_Candidates.Count);
        writer.Write((byte)count);
        WriteEntity(m_Candidates[0], count - 1);
        // Keep the avatar current, then rotate the first observer when full transforms exhaust the budget.
        for (int i = 0; i < count - 1; ++i)
        {
            int next = 1 + (int)((Tick + (uint)i) % (uint)(count - 1));
            WriteEntity(m_Candidates[next], count - 2 - i);
        }
        Send?.Invoke(endpoint, GameplayProtocol.Finish(writer));

        void Consider(NetworkEntity entity)
        {
            float distance = Vector3.DistanceSquared(center, entity.Position);
            if (distance <= 128 * 128 || entity.Owner == peer.Avatar)
            {
                int priority = entity.Id == peer.Avatar ? 0 : entity.Owner == peer.Avatar ? 1 : 2;
                m_Candidates.Add(new(entity, priority, distance));
            }
        }

        void WriteEntity(Candidate candidate, int remaining)
        {
            var entity = candidate.Entity;
            float distance = candidate.Distance;
            bool far = distance > 24 * 24 && entity.Owner != peer.Avatar;
            if (far) ++FarRecords; else ++NearRecords;
            byte precision = !Tiered || !far ? (byte)2 : (Tick + entity.Id) % 4 == 0 ? (byte)1 : (byte)0;
            if (precision == 1 && Vector3.Abs(entity.Position) != Vector3.Min(Vector3.Abs(entity.Position), new Vector3(83000)))
                precision = 2;
            bool basis = entity.Rotation != Quaternion.Identity || entity.Scale != Vector3.One;
            int recordBytes = 29 + (precision == 1 ? 9 : 12) + (basis ? 28 : 0);
            if (writer.BaseStream.Position + recordBytes + 5 * remaining > GameplayProtocol.DatagramLimit)
                precision = 0;
            writer.Write(entity.Id);
            writer.Write((byte)(precision != 0 && basis ? precision | 4 : precision));
            if (precision == 0)
                return;
            if (basis)
            {
                GameplayProtocol.WriteVector(writer, new Vector3(entity.Rotation.X, entity.Rotation.Y, entity.Rotation.Z));
                writer.Write(entity.Rotation.W);
                GameplayProtocol.WriteVector(writer, entity.Scale);
            }
            writer.Write(entity.Owner);
            writer.Write(entity.Epoch);
            foreach (int property in entity.Properties) writer.Write(property);
            if (precision == 2)
                GameplayProtocol.WriteVector(writer, entity.Position);
            else
            {
                WriteCentimeters(writer, entity.Position.X);
                WriteCentimeters(writer, entity.Position.Y);
                WriteCentimeters(writer, entity.Position.Z);
            }
        }
    }

    private int LowerBound(float x)
    {
        int begin = 0, end = m_Spatial.Count;
        while (begin < end)
        {
            int middle = begin + (end - begin) / 2;
            if (m_Spatial[middle].Position.X < x) begin = middle + 1;
            else end = middle;
        }
        return begin;
    }

    private static void WriteCentimeters(BinaryWriter writer, float axis)
    {
        int value = (int)MathF.Round(axis * 100);
        writer.Write((ushort)value);
        writer.Write((byte)(value >> 16));
    }
}
