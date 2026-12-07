using System.Runtime.InteropServices;
using GameEngine.Scripting.Runtime;

namespace Lucia.Web.Player;

internal static unsafe class Program
{
    [DllImport("Lucia.Web.Player.Native", EntryPoint = "GeRegisterPlayerScripts")]
    private static extern void Register(delegate* unmanaged[Cdecl]<ulong, int> initialize,
                                        delegate* unmanaged[Cdecl]<float, int> tick,
                                        delegate* unmanaged[Cdecl]<int> shutdown);

    public static void Main()
    {
        Register(&GameSystemRunnerExports.NativeInitialize, &GameSystemRunnerExports.NativeTick,
                 &GameSystemRunnerExports.NativeShutdown);
    }
}
