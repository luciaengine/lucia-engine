using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using System.Text;
using GameEngine.Interop;

namespace GameEngine.Scripting;

/// <summary>Synchronous gameplay messages in the current world. Call on the main thread.</summary>
public static unsafe class GameplayMessages
{
    [StructLayout(LayoutKind.Sequential)]
    private struct Message
    {
        public byte* Name;
        public uint Length;
        public EntityId Sender;
    }

    private static readonly delegate* unmanaged[Cdecl]<byte*, uint, EntityId, int> s_Publish;
    private static readonly delegate* unmanaged[Cdecl]<byte*, uint, uint, ScriptCallbackData*, int> s_Subscribe;
    private static readonly delegate* unmanaged[Cdecl]<ulong, int> s_Unsubscribe;

    static GameplayMessages()
    {
        nint library = NativeEngineLibrary.Load(null, out _);
        s_Publish = (delegate* unmanaged[Cdecl]<byte*, uint, EntityId, int>)NativeLibrary.GetExport(library, "GE_GameplayTags_Publish");
        s_Subscribe = (delegate* unmanaged[Cdecl]<byte*, uint, uint, ScriptCallbackData*, int>)NativeLibrary.GetExport(library, "GE_GameplayTags_Subscribe");
        s_Unsubscribe = (delegate* unmanaged[Cdecl]<ulong, int>)NativeLibrary.GetExport(library, "GE_GameplayTags_Unsubscribe");
    }

    /// <summary>Publishes a tag with an optional packed sender entity ID.</summary>
    public static void Publish(string tag, EntityId sender = 0)
    {
        Span<byte> bytes = stackalloc byte[255];
        int length = Encode(tag, bytes);
        fixed (byte* name = bytes)
            if (s_Publish(name, (uint)length, sender) != 0)
                throw new InvalidOperationException("The gameplay message requires a running world and a live sender on the main thread.");
    }

    /// <summary>Subscribes to a channel and its descendants. Set exact to receive only that channel.</summary>
    public static IDisposable Subscribe(string tag, Action<string, EntityId> handler, bool exact = false)
    {
        ArgumentNullException.ThrowIfNull(handler);
        Span<byte> bytes = stackalloc byte[255];
        int length = Encode(tag, bytes);
        nint token = ScriptSubscriptionRegistry.Add(nameof(GameplayMessages), 0, handler);
        ScriptCallbackData callback = new((delegate* unmanaged[Cdecl]<Message*, void*, void>)&Receive, token);
        fixed (byte* name = bytes)
        {
            if (s_Subscribe(name, (uint)length, exact ? 1u : 0u, &callback) != 0)
            {
                ScriptSubscriptionRegistry.Discard(token);
                throw new InvalidOperationException("Subscribe to gameplay messages on the main thread of a running world.");
            }
        }
        ScriptSubscriptionRegistry.Bind(token, (ulong)token, s_Unsubscribe);
        return new Subscription(token);
    }

    private static int Encode(string tag, Span<byte> bytes)
    {
        ArgumentNullException.ThrowIfNull(tag);
        GameplayTags check = default;
        if (!check.TryAdd(tag))
            throw new ArgumentException("Use a dotted tag of up to 255 ASCII letters, digits, underscores and separators.", nameof(tag));
        return Encoding.ASCII.GetBytes(tag, bytes);
    }

    [UnmanagedCallersOnly(CallConvs = new[] { typeof(CallConvCdecl) })]
    private static void Receive(Message* message, void* user)
    {
        if (ScriptSubscriptionRegistry.Handler((nint)user) is not Action<string, EntityId> handler)
            return;
        try
        {
            handler(Encoding.ASCII.GetString(message->Name, (int)message->Length), message->Sender);
        }
        catch (Exception error)
        {
            ScriptSubscriptionRegistry.Report(nameof(GameplayMessages), error);
        }
    }

    private sealed class Subscription(nint token) : IDisposable
    {
        public void Dispose()
        {
            if (ScriptSubscriptionRegistry.Handler(token) != null && s_Unsubscribe((ulong)token) != 0)
                throw new InvalidOperationException("Dispose the gameplay subscription on the main thread.");
        }
    }
}
