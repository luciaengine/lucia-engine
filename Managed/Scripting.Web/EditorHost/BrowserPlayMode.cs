using System.Runtime.InteropServices;
using System.Runtime.InteropServices.JavaScript;
using System.Runtime.Versioning;
using System.Text.Json;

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
