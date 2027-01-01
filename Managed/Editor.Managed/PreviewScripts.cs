using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using GameEngine.Scripting.Runtime;

namespace GameEngine.Editor.Managed;

/// <summary>On-demand transfer between paused Play sessions. The editor owns both buffers.</summary>
public static class PreviewScripts
{
    /// <summary>Return the UTF-8 byte count or a negative result on failure.</summary>
    [UnmanagedCallersOnly(CallConvs = new[] { typeof(CallConvCdecl) })]
    public static unsafe int Capture(byte* output, int capacity) =>
        output == null || capacity <= 0 ? -1 : PreviewState.Capture(new Span<byte>(output, capacity));

    /// <summary>Reject an incompatible system set before applying records.</summary>
    [UnmanagedCallersOnly(CallConvs = new[] { typeof(CallConvCdecl) })]
    public static unsafe int Restore(byte* input, int length) =>
        input == null || length <= 0 ? -1 : PreviewState.Restore(new ReadOnlySpan<byte>(input, length));
}
