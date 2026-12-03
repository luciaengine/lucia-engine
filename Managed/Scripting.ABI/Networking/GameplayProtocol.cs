using System.Numerics;

namespace GameEngine.Scripting.Networking;

// All integers are little endian. One datagram contains one complete message.
internal enum Message : byte { Join = 1, Input, Snapshot, Leave, Challenge, Confirm }
internal enum Command : byte { Move, Spawn, Call }
internal readonly record struct InputFrame(uint Sequence, Vector3 Direction, Command Command, uint Target, byte Method, int Argument);

internal static class GameplayProtocol
{
    internal const uint Magic = 0x014e4547; // GEN, version 1
    internal const int DatagramLimit = 1200;
    internal const int EntityLimit = 24;
    internal const int PendingLimit = 32;
    internal const int BatchLimit = 8;
    public const int TickRate = 30;

    internal static BinaryWriter Writer(Message type, ulong nonce)
    {
        var writer = new BinaryWriter(new MemoryStream(DatagramLimit));
        writer.Write(Magic);
        writer.Write((byte)type);
        writer.Write(nonce);
        return writer;
    }

    internal static byte[] Finish(BinaryWriter writer)
    {
        var stream = (MemoryStream)writer.BaseStream;
        if (stream.Length > DatagramLimit)
            throw new InvalidOperationException("Gameplay packet exceeds its datagram budget.");
        return stream.ToArray();
    }

    internal static void WriteVector(BinaryWriter writer, Vector3 vector)
    {
        writer.Write(vector.X);
        writer.Write(vector.Y);
        writer.Write(vector.Z);
    }

    internal static Vector3 ReadVector(BinaryReader reader)
    {
        var v = new Vector3(reader.ReadSingle(), reader.ReadSingle(), reader.ReadSingle());
        if (!float.IsFinite(v.X) || !float.IsFinite(v.Y) || !float.IsFinite(v.Z))
            throw new InvalidDataException();
        return v;
    }

    internal static Vector3 Move(Vector3 position, Vector3 direction)
        => position + direction * (GameplayServer.MovementSpeed / TickRate);
}
