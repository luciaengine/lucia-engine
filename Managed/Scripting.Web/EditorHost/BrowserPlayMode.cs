using System.Runtime.InteropServices;
using System.Runtime.InteropServices.JavaScript;
using System.Runtime.Versioning;
using System.Text.Json;
using System.Text;
using GameEngine.Scripting.Runtime;

using GameEngine.Scripting.Web;

namespace Lucia.Web.Editor;

[SupportedOSPlatform("browser")]
public static partial class BrowserPlayMode
{
    [DllImport("GameEngine.Native", CallingConvention = CallingConvention.Cdecl)]
    private static extern int GE_WebEnterScriptDispatch(int ticket);

    [DllImport("GameEngine.Native", CallingConvention = CallingConvention.Cdecl)]
    private static extern void GE_WebLeaveScriptDispatch();

    // JSExport uses a managed worker in the threaded runtime. The scope ends synchronously,
    // before returning a Task to JavaScript. It cannot follow a continuation or a Task.Run.
    private readonly ref struct Dispatch
    {
        public Dispatch(int ticket)
        {
            if (GE_WebEnterScriptDispatch(ticket) == 0)
                throw new InvalidOperationException("The web editor script dispatch has expired.");
        }

        public void Dispose() => GE_WebLeaveScriptDispatch();
    }

    // The browser host can load this type before the script compiler assembly.
    private static IDisposable? s_Session;

    [JSExport]
    public static Task<string?> Compile(string sourcesJson, int ticket)
    {
        try
        {
            using var dispatch = new Dispatch(ticket);
            var sources = JsonSerializer.Deserialize<Dictionary<string, string>>(sourcesJson)
                ?? throw new InvalidDataException("Invalid project script sources.");
            var session = (WebScriptSession)(s_Session ??= new WebScriptSession());
            return Task.FromResult(session.Compile(sources));
        }
        catch (Exception error)
        {
            return Task.FromException<string?>(error);
        }
    }

    [JSExport]
    public static Task Start(int worldAddress, int ticket)
    {
        try
        {
            using var dispatch = new Dispatch(ticket);
            (s_Session as WebScriptSession)?.Start(unchecked((uint)worldAddress));
            return Task.CompletedTask;
        }
        catch (Exception error)
        {
            return Task.FromException(error);
        }
    }

    [JSExport]
    public static Task Tick(float seconds, int ticket)
    {
        try
        {
            using var dispatch = new Dispatch(ticket);
            (s_Session as WebScriptSession)?.Tick(seconds);
            return Task.CompletedTask;
        }
        catch (Exception error)
        {
            return Task.FromException(error);
        }
    }

    // Called at the JS frame boundary, after both the native and managed ticks return.
    [JSExport]
    public static Task<string?> CapturePreview(int ticket)
    {
        using var dispatch = new Dispatch(ticket);
        var buffer = new byte[PreviewState.MaxEnvelopeBytes];
        int length = PreviewState.Capture(buffer, web: true);
        return Task.FromResult(length > 0 ? Encoding.UTF8.GetString(buffer, 0, length) : null);
    }

    [JSExport]
    public static Task<bool> RestorePreview(string record, int ticket)
    {
        using var dispatch = new Dispatch(ticket);
        if (string.IsNullOrEmpty(record) || record.Length > PreviewState.MaxEnvelopeBytes)
            return Task.FromResult(false);
        return Task.FromResult(PreviewState.Restore(Encoding.UTF8.GetBytes(record), web: true) == 0);
    }

    [JSExport]
    public static Task Stop(int ticket)
    {
        try
        {
            using var dispatch = new Dispatch(ticket);
            s_Session?.Dispose();
            return Task.CompletedTask;
        }
        catch (Exception error)
        {
            return Task.FromException(error);
        }
    }
}
