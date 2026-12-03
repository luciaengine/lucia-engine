using System.Numerics;
using System.Runtime.InteropServices;

namespace GameEngine.Scripting;

/// <summary>A collection asset in the current world, named by its path relative to the project asset root
/// without the .collection.glsl suffix. Writes take effect on the next render extraction.</summary>
public sealed class MaterialParameterCollection(string assetName)
{
    public bool SetScalar(string parameter, float value) => Set(assetName, parameter, 0, value, 0, 0, 0) == 0;
    public bool SetVector(string parameter, Vector4 value) =>
        Set(assetName, parameter, 1, value.X, value.Y, value.Z, value.W) == 0;

    [DllImport("GameEngine.Native", EntryPoint = "GE_MaterialCollection_Set", CallingConvention = CallingConvention.Cdecl)]
    private static extern int Set([MarshalAs(UnmanagedType.LPUTF8Str)] string collection,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string parameter, int vector, float x, float y, float z, float w);
}
