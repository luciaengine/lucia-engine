using System.Numerics;

namespace GameEngine.Scripting.Networking;

/// <summary>One replicated entity in session-local coordinates. Only the server writes its authoritative state.</summary>
public sealed class NetworkEntity
{
    public uint Id { get; internal init; }
    public uint Owner { get; internal init; }
    public Vector3 Position { get; internal set; }
    public Quaternion Rotation { get; internal set; } = Quaternion.Identity;
    public Vector3 Scale { get; internal set; } = Vector3.One;
    internal readonly int[] Properties = new int[4];
    public int GetProperty(int slot = 0) => Properties[slot];
    internal Transform Transform => Transform.FromTRS(WorldPosition.FromVector3(Position), Rotation, Scale);
    internal uint Epoch;
    internal readonly PoseHistory History = new(32);
}
