using System;
using System.Reflection;
using System.Runtime.Loader;

namespace GameEngine.Scripting
{
    internal static class CollectibleDelegate
    {
        // An invocation can belong to a collectible method or a collectible bound target.
        internal static AssemblyLoadContext? GetOwner(Delegate invocation)
        {
            try
            {
                return GetCollectibleContext(invocation.Target?.GetType().Assembly)
                    ?? GetCollectibleContext(invocation.Method.Module.Assembly);
            }
            catch (Exception)
            {
                return null;
            }
        }

        private static AssemblyLoadContext? GetCollectibleContext(Assembly? assembly)
        {
            if (assembly == null)
                return null;
            var context = AssemblyLoadContext.GetLoadContext(assembly);
            return context is { IsCollectible: true } ? context : null;
        }
    }
}
