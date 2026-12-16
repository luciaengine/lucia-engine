using System.Runtime.InteropServices;
using System.Text;
using GameEngine.Interop;

namespace GameEngine.Scripting.Networking;

/// <summary>Managed wrapper over a native <c>SteamLobbyManager</c> bound to a <see cref="NetworkSession"/>.</summary>
public sealed unsafe class SteamLobby
{
    [StructLayout(LayoutKind.Sequential)]
    private struct NativeLobbyInfo
    {
        public ulong LobbyId;
        public ulong OwnerSteamId;
        public uint MaxMembers;
        public uint MemberCount;
        public byte Visibility;
        public byte InLobby;
        public byte IsOwner;
        public byte Reserved;
    }

    private static readonly delegate* unmanaged[Cdecl]<ulong, byte*, uint, byte, ushort, int> s_Create;
    private static readonly delegate* unmanaged[Cdecl]<ulong, ulong, int> s_Join;
    private static readonly delegate* unmanaged[Cdecl]<ulong, void> s_Leave;
    private static readonly delegate* unmanaged[Cdecl]<ulong, ulong, int> s_InviteFriend;
    private static readonly delegate* unmanaged[Cdecl]<ulong, int> s_OpenInviteOverlay;
    private static readonly delegate* unmanaged[Cdecl]<ulong, byte*, byte*, int> s_SetData;
    private static readonly delegate* unmanaged[Cdecl]<ulong, byte*, byte*, int, int*, int> s_GetData;
    private static readonly delegate* unmanaged[Cdecl]<ulong, NativeLobbyInfo*, byte*, int, int*, int> s_GetInfo;
    private static readonly delegate* unmanaged[Cdecl]<ulong, byte*, int, int*, int> s_ResolveHostAddress;

    private readonly ulong _sessionHandle;

    static SteamLobby()
    {
        nint library = NativeEngineLibrary.Load(null, out _);
        s_Create = (delegate* unmanaged[Cdecl]<ulong, byte*, uint, byte, ushort, int>)NativeLibrary.GetExport(library, "GE_SteamLobby_Create");
        s_Join = (delegate* unmanaged[Cdecl]<ulong, ulong, int>)NativeLibrary.GetExport(library, "GE_SteamLobby_Join");
        s_Leave = (delegate* unmanaged[Cdecl]<ulong, void>)NativeLibrary.GetExport(library, "GE_SteamLobby_Leave");
        s_InviteFriend = (delegate* unmanaged[Cdecl]<ulong, ulong, int>)NativeLibrary.GetExport(library, "GE_SteamLobby_InviteFriend");
        s_OpenInviteOverlay = (delegate* unmanaged[Cdecl]<ulong, int>)NativeLibrary.GetExport(library, "GE_SteamLobby_OpenInviteOverlay");
        s_SetData = (delegate* unmanaged[Cdecl]<ulong, byte*, byte*, int>)NativeLibrary.GetExport(library, "GE_SteamLobby_SetData");
        s_GetData = (delegate* unmanaged[Cdecl]<ulong, byte*, byte*, int, int*, int>)NativeLibrary.GetExport(library, "GE_SteamLobby_GetData");
        s_GetInfo = (delegate* unmanaged[Cdecl]<ulong, NativeLobbyInfo*, byte*, int, int*, int>)NativeLibrary.GetExport(library, "GE_SteamLobby_GetInfo");
        s_ResolveHostAddress = (delegate* unmanaged[Cdecl]<ulong, byte*, int, int*, int>)NativeLibrary.GetExport(library, "GE_SteamLobby_ResolveHostAddress");
    }

    internal SteamLobby(ulong sessionHandle)
    {
        _sessionHandle = sessionHandle;
    }

    /// <summary>Creates a Steam lobby with optional virtual P2P port metadata.</summary>
    public bool Create(string name, uint maxMembers = 4, SteamLobbyVisibility visibility = SteamLobbyVisibility.FriendsOnly, ushort virtualPort = 0)
    {
        ArgumentNullException.ThrowIfNull(name);
        byte[] nameUtf8 = NetworkSession.EncodeNullTerminatedUtf8(name);
        fixed (byte* ptr = nameUtf8)
            return s_Create(_sessionHandle, ptr, maxMembers, (byte)visibility, virtualPort) != 0;
    }

    /// <summary>Joins an existing Steam lobby by its 64-bit Steam ID.</summary>
    public bool Join(ulong lobbyId) => s_Join(_sessionHandle, lobbyId) != 0;

    /// <summary>Leaves the currently joined Steam lobby, if any.</summary>
    public void Leave() => s_Leave(_sessionHandle);

    /// <summary>Sends a Steam lobby invite directly to a friend SteamID64.</summary>
    public bool InviteFriend(ulong friendSteamId64) => s_InviteFriend(_sessionHandle, friendSteamId64) != 0;

    /// <summary>Opens the Steam overlay friend-invite dialog for the active lobby.</summary>
    public bool OpenInviteOverlay() => s_OpenInviteOverlay(_sessionHandle) != 0;

    /// <summary>Sets a lobby metadata key/value pair (owner only).</summary>
    public bool SetData(string key, string value)
    {
        ArgumentNullException.ThrowIfNull(key);
        ArgumentNullException.ThrowIfNull(value);
        byte[] keyUtf8 = NetworkSession.EncodeNullTerminatedUtf8(key);
        byte[] valUtf8 = NetworkSession.EncodeNullTerminatedUtf8(value);
        fixed (byte* kPtr = keyUtf8)
        fixed (byte* vPtr = valUtf8)
            return s_SetData(_sessionHandle, kPtr, vPtr) != 0;
    }

    /// <summary>Reads a lobby metadata value by key.</summary>
    public string GetData(string key)
    {
        ArgumentNullException.ThrowIfNull(key);
        byte[] keyUtf8 = NetworkSession.EncodeNullTerminatedUtf8(key);
        byte[] buf = new byte[512];
        int len = 0;
        fixed (byte* kPtr = keyUtf8)
        fixed (byte* bPtr = buf)
        {
            if (s_GetData(_sessionHandle, kPtr, bPtr, buf.Length, &len) == 0 || len <= 0)
                return string.Empty;
        }
        return Encoding.UTF8.GetString(buf, 0, Math.Min(len, buf.Length));
    }

    /// <summary>Returns current Steam lobby state and member counts.</summary>
    public SteamLobbyInfo GetInfo()
    {
        NativeLobbyInfo info = default;
        byte[] nameBuf = new byte[256];
        int nameLen = 0;
        fixed (byte* ptr = nameBuf)
        {
            if (s_GetInfo(_sessionHandle, &info, ptr, nameBuf.Length, &nameLen) == 0)
                return new SteamLobbyInfo(0, 0, 0, 0, SteamLobbyVisibility.FriendsOnly, false, false, string.Empty);
        }
        string name = nameLen > 0 ? Encoding.UTF8.GetString(nameBuf, 0, Math.Min(nameLen, nameBuf.Length)) : string.Empty;
        return new SteamLobbyInfo(
            info.LobbyId,
            info.OwnerSteamId,
            info.MaxMembers,
            info.MemberCount,
            (SteamLobbyVisibility)info.Visibility,
            info.InLobby != 0,
            info.IsOwner != 0,
            name);
    }

    /// <summary>Resolves the host's <c>steam://&lt;ownerSteamId64&gt;:&lt;virtualPort&gt;</c> connect address.</summary>
    public string ResolveHostAddress()
    {
        byte[] buf = new byte[128];
        int len = 0;
        fixed (byte* ptr = buf)
        {
            if (s_ResolveHostAddress(_sessionHandle, ptr, buf.Length, &len) == 0 || len <= 0)
                return string.Empty;
        }
        return Encoding.UTF8.GetString(buf, 0, Math.Min(len, buf.Length));
    }
}
