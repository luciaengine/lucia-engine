using System.Numerics;
using System.Runtime.InteropServices;

namespace GameEngine.Scripting.Networking;

/// <summary>Authority role of a network session.</summary>
public enum NetworkRole : byte
{
    /// <summary>No active network role.</summary>
    None = 0,
    /// <summary>Authoritative host (server + local client).</summary>
    Host = 1,
    /// <summary>Remote client connected to a host.</summary>
    Client = 2,
    /// <summary>Headless authoritative server.</summary>
    DedicatedServer = 3,
}

/// <summary>Transport backend used by a network session.</summary>
public enum NetworkTransportKind : byte
{
    /// <summary>In-process deterministic loopback transport.</summary>
    Loopback = 0,
    /// <summary>UDP datagram socket transport.</summary>
    Udp = 1,
    /// <summary>SteamNetworkingSockets relay peer-to-peer transport.</summary>
    SteamP2P = 2,
    /// <summary>SteamNetworkingSockets IP transport.</summary>
    SteamIp = 3,
}

/// <summary>Simulated network impairment profile for loopback and Play-In-Editor testing.</summary>
public enum NetConditionerPreset : byte
{
    /// <summary>Unconditioned ideal link.</summary>
    None = 0,
    /// <summary>Low-latency LAN link.</summary>
    Lan = 1,
    /// <summary>Typical broadband internet link.</summary>
    Broadband = 2,
    /// <summary>Consumer Wi-Fi link with mild jitter.</summary>
    GoodWifi = 3,
    /// <summary>Packet loss and high jitter mobile link.</summary>
    LossyMobile = 4,
    /// <summary>High-latency overseas link.</summary>
    HighLatency = 5,
}

/// <summary>Visibility mode for a Steam matchmaking lobby.</summary>
public enum SteamLobbyVisibility : byte
{
    /// <summary>Invite-only private lobby.</summary>
    Private = 0,
    /// <summary>Joinable by Steam friends.</summary>
    FriendsOnly = 1,
    /// <summary>Discoverable in public Steam matchmaking queries.</summary>
    Public = 2,
    /// <summary>Invisible lobby joinable via ID or rich presence.</summary>
    Invisible = 3,
}

/// <summary>Replicated spatial and velocity state exchanged across the network ABI.</summary>
[StructLayout(LayoutKind.Sequential)]
public struct NetTransformState
{
    /// <summary>World position X in meters.</summary>
    public float PosX;
    /// <summary>World position Y in meters.</summary>
    public float PosY;
    /// <summary>World position Z in meters.</summary>
    public float PosZ;
    /// <summary>Rotation quaternion X.</summary>
    public float RotX;
    /// <summary>Rotation quaternion Y.</summary>
    public float RotY;
    /// <summary>Rotation quaternion Z.</summary>
    public float RotZ;
    /// <summary>Rotation quaternion W.</summary>
    public float RotW;
    /// <summary>Linear velocity X in meters per second.</summary>
    public float VelX;
    /// <summary>Linear velocity Y in meters per second.</summary>
    public float VelY;
    /// <summary>Linear velocity Z in meters per second.</summary>
    public float VelZ;
    /// <summary>Angular velocity X in radians per second.</summary>
    public float AngVelX;
    /// <summary>Angular velocity Y in radians per second.</summary>
    public float AngVelY;
    /// <summary>Angular velocity Z in radians per second.</summary>
    public float AngVelZ;

    /// <summary>Creates a state from a position and optional rotation.</summary>
    public static NetTransformState FromPositionRotation(Vector3 position, Quaternion? rotation = null)
    {
        Quaternion q = rotation ?? Quaternion.Identity;
        return new NetTransformState
        {
            PosX = position.X,
            PosY = position.Y,
            PosZ = position.Z,
            RotX = q.X,
            RotY = q.Y,
            RotZ = q.Z,
            RotW = q.W,
        };
    }

    /// <summary>Position vector helper.</summary>
    public readonly Vector3 Position => new(PosX, PosY, PosZ);

    /// <summary>Rotation quaternion helper.</summary>
    public readonly Quaternion Rotation => new(RotX, RotY, RotZ, RotW);
}

/// <summary>Metadata describing a replicated network entity.</summary>
public readonly record struct NetIdentityInfo(
    ulong NetId,
    uint OwnerPeerId,
    uint ArchetypeHash,
    bool AlwaysRelevant,
    uint StateVersion,
    NetTransformState Transform);

/// <summary>Decoded network RPC message.</summary>
public readonly record struct NetRpcMessage(
    uint SenderPeerId,
    ulong TargetNetId,
    uint MethodHash,
    byte[] Payload);

/// <summary>Live network traffic and delta/interest-culling counters.</summary>
[StructLayout(LayoutKind.Sequential)]
public struct NetworkSessionStats
{
    /// <summary>Current authoritative or interpolated simulation tick.</summary>
    public uint Tick;
    /// <summary>Connected peer count.</summary>
    public uint PeerCount;
    /// <summary>Replicated entity count.</summary>
    public uint ReplicatedEntityCount;
    /// <summary>Average peer round-trip time in milliseconds.</summary>
    public float AverageRttMs;
    /// <summary>Total snapshot datagrams sent.</summary>
    public ulong SnapshotPacketsSent;
    /// <summary>Total entity updates skipped by delta comparison.</summary>
    public ulong EntitiesDeltaCulled;
    /// <summary>Total entity updates culled by spatial interest radius.</summary>
    public ulong EntitiesInterestCulled;
    /// <summary>Total bytes sent.</summary>
    public ulong BytesSent;
    /// <summary>Total bytes received.</summary>
    public ulong BytesReceived;
}

/// <summary>Metadata snapshot of an active Steam lobby.</summary>
public readonly record struct SteamLobbyInfo(
    ulong LobbyId,
    ulong OwnerSteamId,
    uint MaxMembers,
    uint MemberCount,
    SteamLobbyVisibility Visibility,
    bool InLobby,
    bool IsOwner,
    string Name);
