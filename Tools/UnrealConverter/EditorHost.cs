using System.Reflection;
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using System.Runtime.Loader;
using System.Text;

namespace GameEngine.UnrealConverter;

/// <summary>
/// In-editor CoreCLR hosting entry point matching Lucia's EditorSDK RunHostedManagedConverter ABI.
/// Keep this class's Run() signature limited to BCL types so JITting Run() installs the
/// AssemblyDependencyResolver before any third-party NuGet assembly (UAssetAPI / CUE4Parse /
/// SharpGLTF / BCnEncoder) is touched.
/// </summary>
public static class EditorHost
{
    public const int ExitCancelled = 130;
    private const int StreamStdout = 1;
    private const int StreamStderr = 2;

    private static int _resolverInstalled;
    private static AssemblyDependencyResolver? _resolver;

    [UnmanagedCallersOnly]
    public static unsafe int Run(byte* argvUtf8, int argvByteLen, IntPtr writeFn, IntPtr user)
    {
        EnsureDependencyResolverInstalled();
        return RunCore(argvUtf8, argvByteLen, writeFn, user);
    }

    private static void EnsureDependencyResolverInstalled()
    {
        if (Interlocked.Exchange(ref _resolverInstalled, 1) != 0)
            return;

        string asmPath = typeof(EditorHost).Assembly.Location;
        if (string.IsNullOrEmpty(asmPath))
            return;

        _resolver = new AssemblyDependencyResolver(asmPath);
        string baseDir = Path.GetDirectoryName(asmPath) ?? "";

        AssemblyLoadContext.Default.Resolving += (alc, name) =>
        {
            string? resolved = _resolver?.ResolveAssemblyToPath(name);
            if (!string.IsNullOrEmpty(resolved) && File.Exists(resolved))
                return alc.LoadFromAssemblyPath(resolved);

            if (!string.IsNullOrEmpty(baseDir) && !string.IsNullOrEmpty(name.Name))
            {
                string sibling = Path.Combine(baseDir, name.Name + ".dll");
                if (File.Exists(sibling))
                    return alc.LoadFromAssemblyPath(sibling);
            }
            return null;
        };
    }

    [MethodImpl(MethodImplOptions.NoInlining)]
    private static unsafe int RunCore(byte* argvUtf8, int argvByteLen, IntPtr writeFn, IntPtr user)
    {
        string[] args = DecodeArgv(argvUtf8, argvByteLen);
        var callback = writeFn != IntPtr.Zero
            ? (delegate* unmanaged<IntPtr, int, byte*, int, int>)writeFn
            : null;

        bool cancelled = false;

        void Emit(int stream, string line)
        {
            if (callback == null)
                return;
            byte[] utf8 = Encoding.UTF8.GetBytes(line + "\n");
            fixed (byte* p = utf8)
            {
                int rc = callback(user, stream, p, utf8.Length);
                if (rc != 0)
                    cancelled = true;
            }
        }

        return UnrealConversionPipeline.Execute(
            args,
            line => Emit(StreamStdout, line),
            line => Emit(StreamStderr, line),
            () => cancelled);
    }

    private static unsafe string[] DecodeArgv(byte* argvUtf8, int argvByteLen)
    {
        if (argvUtf8 == null || argvByteLen <= 0)
            return [];

        string block = Encoding.UTF8.GetString(argvUtf8, argvByteLen);
        return block.Split('\0', StringSplitOptions.RemoveEmptyEntries);
    }
}
