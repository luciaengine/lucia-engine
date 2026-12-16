using System.Numerics;
using System.Runtime.InteropServices;
using System.Text;
using GameEngine.Interop;

namespace GameEngine.Scripting.Networking;

/// <summary>Managed wrapper over a native authoritative <c>NetworkSession</c>.</summary>
public sealed unsafe class NetworkSession : IDisposable
{
    [StructLayout(LayoutKind.Sequential)]
    private struct NativeEntityDesc
    {
        public ulong NetId;
        public uint OwnerPeerId;
        public uint ArchetypeHash;
        public byte AlwaysRelevant;
        public byte Reserved0;
        public byte Reserved1;
        public byte Reserved2;
        public uint StateVersion;
        public NetTransformState Transform;
    }

    private static readonly delegate* unmanaged[Cdecl]<ulong> s_CreateSession;
    private static readonly delegate* unmanaged[Cdecl]<ulong, void> s_DestroySession;
    private static readonly delegate* unmanaged[Cdecl]<ulong, byte, ushort, uint, uint, float, byte, ushort, int> s_StartHost;
    private static readonly delegate* unmanaged[Cdecl]<ulong, byte, byte*, ushort, uint, byte, ushort, int> s_Connect;
    private static readonly delegate* unmanaged[Cdecl]<ulong, byte*, void> s_Stop;
    private static readonly delegate* unmanaged[Cdecl]<ulong, float, void> s_Update;
    private static readonly delegate* unmanaged[Cdecl]<ulong, void> s_StepTick;
    private static readonly delegate* unmanaged[Cdecl]<ulong, byte> s_GetRole;
    private static readonly delegate* unmanaged[Cdecl]<ulong, int> s_IsRunning;
    private static readonly delegate* unmanaged[Cdecl]<ulong, uint> s_GetLocalPeerId;
    private static readonly delegate* unmanaged[Cdecl]<ulong, uint> s_GetCurrentTick;
    private static readonly delegate* unmanaged[Cdecl]<ulong, uint> s_GetPeerCount;
    private static readonly delegate* unmanaged[Cdecl]<ulong, NetworkSessionStats*, int> s_GetStats;
    private static readonly delegate* unmanaged[Cdecl]<ulong, NativeEntityDesc*, ulong> s_RegisterEntity;
    private static readonly delegate* unmanaged[Cdecl]<ulong, ulong, int> s_UnregisterEntity;
    private static readonly delegate* unmanaged[Cdecl]<ulong, ulong, NetTransformState*, int> s_UpdateEntityTransform;
    private static readonly delegate* unmanaged[Cdecl]<ulong, ulong, byte*, int, uint, int> s_SetEntityCustomState;
    private static readonly delegate* unmanaged[Cdecl]<ulong, ulong, NetTransformState*, uint*, uint*, int> s_GetEntityTransform;
    private static readonly delegate* unmanaged[Cdecl]<ulong, ulong, byte*, int, int*, uint*, int> s_GetEntityCustomState;
    private static readonly delegate* unmanaged[Cdecl]<ulong, float, void> s_SetInterestRadius;
    private static readonly delegate* unmanaged[Cdecl]<ulong, uint, float, float, float, void> s_SetPeerInterestOrigin;
    private static readonly delegate* unmanaged[Cdecl]<ulong, ulong, uint, byte*, int, uint, int> s_SendRpc;
    private static readonly delegate* unmanaged[Cdecl]<ulong, uint*, ulong*, uint*, byte*, int, int*, int> s_PollRpc;

    private ulong _handle;
    private bool _disposed;

    static NetworkSession()
    {
        nint library = NativeEngineLibrary.Load(null, out _);
        s_CreateSession = (delegate* unmanaged[Cdecl]<ulong>)NativeLibrary.GetExport(library, "GE_Net_CreateSession");
        s_DestroySession = (delegate* unmanaged[Cdecl]<ulong, void>)NativeLibrary.GetExport(library, "GE_Net_DestroySession");
        s_StartHost = (delegate* unmanaged[Cdecl]<ulong, byte, ushort, uint, uint, float, byte, ushort, int>)NativeLibrary.GetExport(library, "GE_Net_StartHost");
        s_Connect = (delegate* unmanaged[Cdecl]<ulong, byte, byte*, ushort, uint, byte, ushort, int>)NativeLibrary.GetExport(library, "GE_Net_Connect");
        s_Stop = (delegate* unmanaged[Cdecl]<ulong, byte*, void>)NativeLibrary.GetExport(library, "GE_Net_Stop");
        s_Update = (delegate* unmanaged[Cdecl]<ulong, float, void>)NativeLibrary.GetExport(library, "GE_Net_Update");
        s_StepTick = (delegate* unmanaged[Cdecl]<ulong, void>)NativeLibrary.GetExport(library, "GE_Net_StepTick");
        s_GetRole = (delegate* unmanaged[Cdecl]<ulong, byte>)NativeLibrary.GetExport(library, "GE_Net_GetRole");
        s_IsRunning = (delegate* unmanaged[Cdecl]<ulong, int>)NativeLibrary.GetExport(library, "GE_Net_IsRunning");
        s_GetLocalPeerId = (delegate* unmanaged[Cdecl]<ulong, uint>)NativeLibrary.GetExport(library, "GE_Net_GetLocalPeerId");
        s_GetCurrentTick = (delegate* unmanaged[Cdecl]<ulong, uint>)NativeLibrary.GetExport(library, "GE_Net_GetCurrentTick");
        s_GetPeerCount = (delegate* unmanaged[Cdecl]<ulong, uint>)NativeLibrary.GetExport(library, "GE_Net_GetPeerCount");
        s_GetStats = (delegate* unmanaged[Cdecl]<ulong, NetworkSessionStats*, int>)NativeLibrary.GetExport(library, "GE_Net_GetStats");
        s_RegisterEntity = (delegate* unmanaged[Cdecl]<ulong, NativeEntityDesc*, ulong>)NativeLibrary.GetExport(library, "GE_Net_RegisterEntity");
        s_UnregisterEntity = (delegate* unmanaged[Cdecl]<ulong, ulong, int>)NativeLibrary.GetExport(library, "GE_Net_UnregisterEntity");
        s_UpdateEntityTransform = (delegate* unmanaged[Cdecl]<ulong, ulong, NetTransformState*, int>)NativeLibrary.GetExport(library, "GE_Net_UpdateEntityTransform");
        s_SetEntityCustomState = (delegate* unmanaged[Cdecl]<ulong, ulong, byte*, int, uint, int>)NativeLibrary.GetExport(library, "GE_Net_SetEntityCustomState");
        s_GetEntityTransform = (delegate* unmanaged[Cdecl]<ulong, ulong, NetTransformState*, uint*, uint*, int>)NativeLibrary.GetExport(library, "GE_Net_GetEntityTransform");
        s_GetEntityCustomState = (delegate* unmanaged[Cdecl]<ulong, ulong, byte*, int, int*, uint*, int>)NativeLibrary.GetExport(library, "GE_Net_GetEntityCustomState");
        s_SetInterestRadius = (delegate* unmanaged[Cdecl]<ulong, float, void>)NativeLibrary.GetExport(library, "GE_Net_SetInterestRadius");
        s_SetPeerInterestOrigin = (delegate* unmanaged[Cdecl]<ulong, uint, float, float, float, void>)NativeLibrary.GetExport(library, "GE_Net_SetPeerInterestOrigin");
        s_SendRpc = (delegate* unmanaged[Cdecl]<ulong, ulong, uint, byte*, int, uint, int>)NativeLibrary.GetExport(library, "GE_Net_SendRpc");
        s_PollRpc = (delegate* unmanaged[Cdecl]<ulong, uint*, ulong*, uint*, byte*, int, int*, int>)NativeLibrary.GetExport(library, "GE_Net_PollRpc");
    }

    /// <summary>Allocates a native multiplayer session handle.</summary>
    public NetworkSession()
    {
        _handle = s_CreateSession();
        Steam = new SteamLobby(_handle);
    }

    /// <summary>Associated Steam lobby controller for this session.</summary>
    public SteamLobby Steam { get; }

    /// <summary>Current session role.</summary>
    public NetworkRole Role => _handle != 0 ? (NetworkRole)s_GetRole(_handle) : NetworkRole.None;

    /// <summary>Whether the underlying transport session is running.</summary>
    public bool IsRunning => _handle != 0 && s_IsRunning(_handle) != 0;

    /// <summary>Assigned local peer identifier (1 for Host/Server, 2+ for clients).</summary>
    public uint LocalPeerId => _handle != 0 ? s_GetLocalPeerId(_handle) : 0u;

    /// <summary>Current network simulation tick.</summary>
    public uint CurrentTick => _handle != 0 ? s_GetCurrentTick(_handle) : 0u;

    /// <summary>Current number of connected peers.</summary>
    public uint PeerCount => _handle != 0 ? s_GetPeerCount(_handle) : 0u;

    /// <summary>Starts hosting an authoritative server/host session.</summary>
    public bool StartHost(
        NetworkTransportKind transport = NetworkTransportKind.Loopback,
        ushort port = 27015,
        uint tickRateHz = 60,
        uint maxClients = 16,
        float interestRadius = 150.0f,
        NetConditionerPreset conditioner = NetConditionerPreset.None,
        ushort steamVirtualPort = 0)
    {
        ObjectDisposedException.ThrowIf(_disposed, this);
        return s_StartHost(_handle, (byte)transport, port, tickRateHz, maxClients, interestRadius, (byte)conditioner, steamVirtualPort) != 0;
    }

    /// <summary>Connects as a client to the given host address and port.</summary>
    public bool Connect(
        string address,
        NetworkTransportKind transport = NetworkTransportKind.Loopback,
        ushort port = 27015,
        uint tickRateHz = 60,
        NetConditionerPreset conditioner = NetConditionerPreset.None,
        ushort steamVirtualPort = 0)
    {
        ObjectDisposedException.ThrowIf(_disposed, this);
        ArgumentNullException.ThrowIfNull(address);
        byte[] utf8 = EncodeNullTerminatedUtf8(address);
        fixed (byte* ptr = utf8)
            return s_Connect(_handle, (byte)transport, ptr, port, tickRateHz, (byte)conditioner, steamVirtualPort) != 0;
    }

    /// <summary>Stops the session gracefully with an optional disconnect reason.</summary>
    public void Stop(string reason = "Session stopped")
    {
        if (_disposed || _handle == 0)
            return;
        byte[] utf8 = EncodeNullTerminatedUtf8(reason);
        fixed (byte* ptr = utf8)
            s_Stop(_handle, ptr);
    }

    /// <summary>Advances network polling and fixed-rate snapshot replication.</summary>
    public void Update(float deltaSeconds)
    {
        ObjectDisposedException.ThrowIf(_disposed, this);
        s_Update(_handle, deltaSeconds);
    }

    /// <summary>Executes one discrete network tick immediately.</summary>
    public void StepTick()
    {
        ObjectDisposedException.ThrowIf(_disposed, this);
        s_StepTick(_handle);
    }

    /// <summary>Registers a replicated entity with the session and returns its assigned NetId.</summary>
    public ulong RegisterEntity(NetTransformState initialTransform, uint ownerPeerId = 0, uint archetypeHash = 0, bool alwaysRelevant = false, ulong requestedNetId = 0)
    {
        ObjectDisposedException.ThrowIf(_disposed, this);
        var desc = new NativeEntityDesc
        {
            NetId = requestedNetId,
            OwnerPeerId = ownerPeerId,
            ArchetypeHash = archetypeHash,
            AlwaysRelevant = alwaysRelevant ? (byte)1 : (byte)0,
            StateVersion = 0u,
            Transform = initialTransform,
        };
        return s_RegisterEntity(_handle, &desc);
    }

    /// <summary>Unregisters a replicated entity and broadcasts despawn to connected clients.</summary>
    public bool UnregisterEntity(ulong netId)
    {
        ObjectDisposedException.ThrowIf(_disposed, this);
        return s_UnregisterEntity(_handle, netId) != 0;
    }

    /// <summary>Updates transform and velocity state for a replicated entity.</summary>
    public bool UpdateEntityTransform(ulong netId, NetTransformState transform)
    {
        ObjectDisposedException.ThrowIf(_disposed, this);
        return s_UpdateEntityTransform(_handle, netId, &transform) != 0;
    }

    /// <summary>Sets custom state bytes for a replicated entity.</summary>
    public bool SetEntityState(ulong netId, ReadOnlySpan<byte> stateBytes, uint stateVersion = 0)
    {
        ObjectDisposedException.ThrowIf(_disposed, this);
        if (stateBytes.IsEmpty)
            return s_SetEntityCustomState(_handle, netId, null, 0, stateVersion) != 0;
        fixed (byte* ptr = stateBytes)
            return s_SetEntityCustomState(_handle, netId, ptr, stateBytes.Length, stateVersion) != 0;
    }

    /// <summary>Serializes a managed state object's <see cref="NetworkedAttribute"/> members and attaches them to a replicated entity.</summary>
    public bool SetEntityNetworkedState(ulong netId, object networkedState, uint stateVersion = 0)
    {
        byte[] bytes = NetworkedStateSerializer.Serialize(networkedState);
        return SetEntityState(netId, bytes, stateVersion);
    }

    /// <summary>Reads the latest transform state known to the session for <paramref name="netId"/>.</summary>
    public bool TryGetEntityTransform(ulong netId, out NetTransformState transform, out uint ownerPeerId, out uint stateVersion)
    {
        ObjectDisposedException.ThrowIf(_disposed, this);
        NetTransformState tx = default;
        uint owner = 0;
        uint ver = 0;
        int ok = s_GetEntityTransform(_handle, netId, &tx, &owner, &ver);
        transform = tx;
        ownerPeerId = owner;
        stateVersion = ver;
        return ok != 0;
    }

    /// <summary>Reads the latest custom state payload known to the session for <paramref name="netId"/>.</summary>
    public bool TryGetEntityState(ulong netId, out byte[] stateBytes, out uint stateVersion)
    {
        ObjectDisposedException.ThrowIf(_disposed, this);
        byte[] buf = new byte[256];
        int len = 0;
        uint ver = 0;
        fixed (byte* ptr = buf)
        {
            if (s_GetEntityCustomState(_handle, netId, ptr, buf.Length, &len, &ver) == 0)
            {
                stateBytes = Array.Empty<byte>();
                stateVersion = 0u;
                return false;
            }
        }
        stateBytes = len > 0 ? buf[..Math.Min(len, buf.Length)] : Array.Empty<byte>();
        stateVersion = ver;
        return true;
    }

    /// <summary>Sets spatial interest culling radius in meters (non-positive disables culling).</summary>
    public void SetInterestRadius(float radiusMeters)
    {
        ObjectDisposedException.ThrowIf(_disposed, this);
        s_SetInterestRadius(_handle, radiusMeters);
    }

    /// <summary>Updates the spatial interest origin for a specific connected peer.</summary>
    public void SetPeerInterestOrigin(uint peerId, Vector3 origin)
    {
        ObjectDisposedException.ThrowIf(_disposed, this);
        s_SetPeerInterestOrigin(_handle, peerId, origin.X, origin.Y, origin.Z);
    }

    /// <summary>Sends a reliable RPC targeting an entity or all peers.</summary>
    public bool SendRpc(ulong targetNetId, uint methodHash, ReadOnlySpan<byte> payload, uint targetPeerId = 0)
    {
        ObjectDisposedException.ThrowIf(_disposed, this);
        if (payload.IsEmpty)
            return s_SendRpc(_handle, targetNetId, methodHash, null, 0, targetPeerId) != 0;
        fixed (byte* ptr = payload)
            return s_SendRpc(_handle, targetNetId, methodHash, ptr, payload.Length, targetPeerId) != 0;
    }

    /// <summary>Dequeues the next pending incoming RPC message, if available.</summary>
    public bool TryPollRpc(out NetRpcMessage message)
    {
        ObjectDisposedException.ThrowIf(_disposed, this);
        byte[] buf = new byte[1024];
        uint sender = 0;
        ulong target = 0;
        uint method = 0;
        int len = 0;
        fixed (byte* ptr = buf)
        {
            if (s_PollRpc(_handle, &sender, &target, &method, ptr, buf.Length, &len) == 0)
            {
                message = default;
                return false;
            }
        }
        byte[] payload = len > 0 ? buf[..Math.Min(len, buf.Length)] : Array.Empty<byte>();
        message = new NetRpcMessage(sender, target, method, payload);
        return true;
    }

    /// <summary>Reads current session diagnostics and culling counters.</summary>
    public NetworkSessionStats GetStats()
    {
        ObjectDisposedException.ThrowIf(_disposed, this);
        NetworkSessionStats stats = default;
        s_GetStats(_handle, &stats);
        return stats;
    }

    /// <summary>Disposes the native session handle.</summary>
    public void Dispose()
    {
        if (_disposed)
            return;
        _disposed = true;
        if (_handle != 0)
        {
            s_DestroySession(_handle);
            _handle = 0;
        }
    }

    internal static byte[] EncodeNullTerminatedUtf8(string value)
    {
        int byteCount = Encoding.UTF8.GetByteCount(value);
        byte[] buffer = new byte[byteCount + 1];
        Encoding.UTF8.GetBytes(value, buffer);
        buffer[byteCount] = 0;
        return buffer;
    }
}
