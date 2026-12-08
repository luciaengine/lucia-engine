using System.Numerics;
using System.Security.Cryptography;

namespace GameEngine.Scripting.Networking;

/// <summary>One connection. Use a fresh instance when joining again.</summary>
public sealed class GameplayClient
{
    private readonly ulong m_Nonce = BitConverter.ToUInt64(RandomNumberGenerator.GetBytes(8)) | 1;
    private readonly Queue<InputFrame> m_Pending = new();
    private readonly Dictionary<uint, NetworkEntity> m_Entities = new();
    private readonly HashSet<uint> m_Visible = new();
    private readonly Func<Vector3, Vector3, Vector3> m_Move;
    private ulong m_Token, m_Cookie;

    /// <summary>Use the server's one-tick movement function for both prediction and replay.</summary>
    public GameplayClient(Func<Vector3, Vector3, Vector3>? move = null) => m_Move = move ?? GameplayProtocol.Move;

    private uint m_Sequence;
    private uint m_SpawnSequence;
    public uint Avatar { get; private set; }
    public uint Tick { get; private set; }
    public uint Acknowledged { get; private set; }
    public Vector3 PredictedPosition { get; private set; }
    public Vector3? PredictedSpawn { get; private set; }
    public event Action<uint>? SpawnResolved;
    public float CorrectionDistance { get; private set; }
    public IReadOnlyDictionary<uint, NetworkEntity> Entities => m_Entities;

    public bool Move(Vector3 direction) => Queue(direction, Command.Move, 0, 0, 0);

    public bool RequestSpawn()
    {
        if (PredictedSpawn.HasValue || !Queue(default, Command.Spawn, 0, 0, 0))
            return false;
        PredictedSpawn = PredictedPosition;
        m_SpawnSequence = m_Sequence;
        return true;
    }

    public bool Call(EntityId entity, int argument, byte method = 0) => Queue(default, Command.Call, entity, method, argument);

    private bool Queue(Vector3 direction, Command command, uint target, byte method, int argument)
    {
        if (Avatar == 0 || m_Pending.Count == GameplayProtocol.PendingLimit ||
            !(direction.LengthSquared() <= 1.00001f))
            return false;
        m_Pending.Enqueue(new(checked(++m_Sequence), direction, command, target, method, argument));
        PredictedPosition = m_Move(PredictedPosition, direction);
        return true;
    }

    public byte[] Outgoing(bool disconnect = false)
    {
        using var writer = GameplayProtocol.Writer(Avatar == 0 ? (m_Cookie == 0 ? Message.Join : Message.Confirm) : disconnect ? Message.Leave : Message.Input, m_Nonce);
        if (Avatar == 0 && m_Cookie != 0) writer.Write(m_Cookie);
        if (Avatar != 0)
        {
            writer.Write(m_Token);
            if (!disconnect)
            {
                int count = Math.Min(GameplayProtocol.BatchLimit, m_Pending.Count);
                writer.Write((byte)count);
                foreach (var input in m_Pending.Take(count))
                {
                    writer.Write(input.Sequence);
                    GameplayProtocol.WriteVector(writer, input.Direction);
                    writer.Write((byte)input.Command);
                    writer.Write(input.Target);
                    writer.Write(input.Method);
                    writer.Write(input.Argument);
                }
            }
        }
        return GameplayProtocol.Finish(writer);
    }

    private readonly record struct Update(uint Id, byte Precision, uint Owner, uint Epoch, Vector3 Position, Quaternion Rotation, Vector3 Scale);

    public bool Receive(byte[] packet)
    {
        if (packet.Length is < 13 or > GameplayProtocol.DatagramLimit)
            return false;
        using var reader = new BinaryReader(new MemoryStream(packet, false));
        if (reader.ReadUInt32() != GameplayProtocol.Magic) return false;
        var type = (Message)reader.ReadByte();
        if (reader.ReadUInt64() != m_Nonce) return false;
        if (type == Message.Challenge && Avatar == 0 && packet.Length == 21)
        {
            m_Cookie = reader.ReadUInt64();
            return true;
        }
        if (type != Message.Snapshot || packet.Length < 42)
            return false;
        ulong token = reader.ReadUInt64();
        uint tick = reader.ReadUInt32(), avatar = reader.ReadUInt32(), ack = reader.ReadUInt32();
        uint spawnSequence = reader.ReadUInt32(), spawnId = reader.ReadUInt32();
        int count = reader.ReadByte();
        if (tick <= Tick || avatar == 0 || ack < Acknowledged || ack > m_Sequence || count > GameplayProtocol.EntityLimit ||
            (Avatar != 0 && (avatar != Avatar || token != m_Token)))
            return false;
        Span<Update> updates = stackalloc Update[GameplayProtocol.EntityLimit];
        Span<int> properties = stackalloc int[GameplayProtocol.EntityLimit * 4];
        m_Visible.Clear();
        bool foundAvatar = false;
        try
        {
            for (int i = 0; i < count; ++i)
            {
                uint id = reader.ReadUInt32();
                byte flags = reader.ReadByte();
                bool basis = (flags & 4) != 0;
                byte precision = (byte)(flags & ~4);
                if (precision == 0 && basis) return false;
                if (id == 0 || !m_Visible.Add(id) || precision > 2)
                    return false;
                uint owner = 0, epoch = 0;
                Vector3 position = default;
                Quaternion rotation = Quaternion.Identity;
                Vector3 scale = Vector3.One;
                if (basis)
                {
                    rotation = new Quaternion(GameplayProtocol.ReadVector(reader), reader.ReadSingle());
                    if (Math.Abs(rotation.LengthSquared() - 1) > 0.001f || !float.IsFinite(rotation.W)) return false;
                    scale = GameplayProtocol.ReadVector(reader);
                }
                if (precision != 0)
                {
                    owner = reader.ReadUInt32();
                    epoch = reader.ReadUInt32();
                    for (int slot = 0; slot < 4; ++slot) properties[4 * i + slot] = reader.ReadInt32();
                    position = precision == 2 ? GameplayProtocol.ReadVector(reader) :
                        new Vector3(ReadCentimeters(reader), ReadCentimeters(reader), ReadCentimeters(reader));
                    foundAvatar |= id == avatar && owner == avatar && precision == 2;
                }
                updates[i] = new(id, precision, owner, epoch, position, rotation, scale);
            }
        }
        catch (EndOfStreamException) { return false; }
        catch (InvalidDataException) { return false; }
        if (!foundAvatar || reader.BaseStream.Position != packet.Length)
            return false;

        m_Token = token;
        Tick = tick;
        Avatar = avatar;
        Acknowledged = ack;
        for (int i = 0; i < count; ++i)
        {
            var update = updates[i];
            if (update.Precision == 0)
                continue;
            if (!m_Entities.TryGetValue(update.Id, out var entity))
                m_Entities.Add(update.Id, entity = new NetworkEntity { Id = update.Id, Owner = update.Owner });
            entity.Position = update.Position;
            entity.Rotation = update.Rotation;
            entity.Scale = update.Scale;
            properties.Slice(4 * i, 4).CopyTo(entity.Properties);
            entity.History.Record(tick, update.Position, update.Rotation, update.Scale, update.Epoch);
        }
        foreach (uint id in m_Entities.Keys.Where(id => !m_Visible.Contains(id)).ToArray())
            m_Entities.Remove(id);
        while (m_Pending.TryPeek(out var head) && head.Sequence <= ack)
            m_Pending.Dequeue();
        var prediction = m_Entities[avatar].Position;
        foreach (var input in m_Pending)
            prediction = m_Move(prediction, input.Direction);
        CorrectionDistance = Vector3.Distance(PredictedPosition, prediction);
        PredictedPosition = prediction;
        if (PredictedSpawn.HasValue && spawnSequence == m_SpawnSequence)
        {
            PredictedSpawn = null;
            SpawnResolved?.Invoke(spawnId);
        }
        return true;
    }

    private static float ReadCentimeters(BinaryReader reader)
        => (reader.ReadUInt16() + (reader.ReadSByte() << 16)) * 0.01f;

    public bool TryObserverTransform(EntityId entity, double tick, out Transform transform)
    {
        transform = default;
        return m_Entities.TryGetValue(entity, out var state) && state.History.TryTransform(tick, out transform);
    }

    public bool TryObserverPose(EntityId entity, double tick, out Vector3 position)
    {
        position = default;
        return m_Entities.TryGetValue(entity, out var state) && state.History.TrySample(tick, out position);
    }
}
