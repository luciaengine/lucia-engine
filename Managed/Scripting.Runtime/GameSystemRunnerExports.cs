using System;
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;

namespace GameEngine.Scripting.Runtime
{
    /// <summary>
    /// Native-callable exports for standalone builds.
    ///
    /// Under CoreCLR: ManagedSystemBridge resolves these via
    /// CoreCLRHost::GetManagedFunction() (by .NET type+method name).
    /// The EntryPoint strings are ignored.
    ///
    /// Under NativeAOT: The desktop Player resolves the native exports by
    /// EntryPoint name. The mobile Player links the exports when it builds.
    ///
    /// In editor builds, PlayModeDriver calls GameSystemRunner directly instead.
    /// </summary>
    public static class GameSystemRunnerExports
    {
        [UnmanagedCallersOnly(EntryPoint = "ge_scripts_register_ui", CallConvs = new[] { typeof(CallConvCdecl) })]
        public static int NativeRegisterUI()
        {
            try
            {
                UiElementTypes.RegisterNativeAotTypes();
                return 0;
            }
            catch (Exception ex)
            {
                Console.Error.WriteLine($"[GameSystemRunner] NativeRegisterUI failed: {ex}");
                return -1;
            }
        }

        [UnmanagedCallersOnly(EntryPoint = "ge_scripts_initialize", CallConvs = new[] { typeof(CallConvCdecl) })]
        public static int NativeInitialize(ulong worldHandle)
        {
            try
            {
                GameSystemRunner.Initialize(worldHandle);
                return 0;
            }
            catch (Exception ex)
            {
                Console.Error.WriteLine($"[GameSystemRunner] NativeInitialize failed: {ex}");
                return -1;
            }
        }

        [UnmanagedCallersOnly(EntryPoint = "ge_scripts_tick", CallConvs = new[] { typeof(CallConvCdecl) })]
        public static int NativeTick(float deltaTime)
        {
            try
            {
                GameSystemRunner.Tick(deltaTime);
                return 0;
            }
            catch (Exception ex)
            {
                Console.Error.WriteLine($"[GameSystemRunner] NativeTick failed: {ex}");
                return -1;
            }
        }

        [UnmanagedCallersOnly(EntryPoint = "ge_scripts_shutdown", CallConvs = new[] { typeof(CallConvCdecl) })]
        public static int NativeShutdown()
        {
            try
            {
                GameSystemRunner.Shutdown();
                return 0;
            }
            catch (Exception ex)
            {
                Console.Error.WriteLine($"[GameSystemRunner] NativeShutdown failed: {ex}");
                return -1;
            }
        }
    }
}
