using System;
using System.IO;
using System.Runtime.InteropServices;
using System.Runtime.Loader;
using GameEngine.Scripting;
using NUnit.Framework;

namespace GameEngine.ManagedInteropTests
{
    /// <summary>Exercises the reverse P/Invoke and collectible script lifetime.</summary>
    public class TimelineMethodListenerTests
    {
        [DllImport("GameEngine.Native", CallingConvention = CallingConvention.Cdecl)]
        private static extern int GE_TestTimeline_DispatchMethodEvent();

        /// <summary>Releases whichever listener a test registered.</summary>
        [TearDown]
        public void ClearListener() => TimelineApi.SetMethodListener(null);

        /// <summary>A script exception stays behind the native callback boundary.</summary>
        [Test]
        public void ScriptExceptionDoesNotEscapeTheNativeCallback()
        {
            int calls = 0;
            TimelineApi.SetMethodListener((entity, name, args) =>
            {
                if (entity == Entity.FromBits(42) && name == "OnMarker" && args == "payload")
                    ++calls;
                throw new InvalidOperationException("test marker exception");
            });
            Assert.That(GE_TestTimeline_DispatchMethodEvent(), Is.EqualTo(1));
            Assert.That(calls, Is.EqualTo(1));
        }

        /// <summary>Unloading a script revokes its callback and retains other listeners.</summary>
        [Test]
        public void UnloadRemovesOnlyTheUnloadingContextsCallbacks()
        {
            const string Source = @"using GameEngine;
            public static class Listener {
                public static int Calls;
                public static void OnMarker(Entity entity, string name, string args) { ++Calls; }
            }";
            var (bytes, _) = ScriptCompileHelper.CompileCustomSources(Source);
            var context = new AssemblyLoadContext("Timeline listener test", isCollectible: true);
            using var stream = new MemoryStream(bytes);
            var type = context.LoadFromStream(stream).GetType("Listener")!;
            var scripted = type.GetMethod("OnMarker")!.CreateDelegate<Action<Entity, string, string>>();
            int otherCalls = 0;
            Action<Entity, string, string> other = (_, _, _) => ++otherCalls;
            TimelineApi.SetMethodListener(scripted + other);

            Assert.That(GE_TestTimeline_DispatchMethodEvent(), Is.EqualTo(1));
            Assert.That(type.GetField("Calls")!.GetValue(null), Is.EqualTo(1));
            context.Unload();
            Assert.That(GE_TestTimeline_DispatchMethodEvent(), Is.EqualTo(1));
            Assert.That(type.GetField("Calls")!.GetValue(null), Is.EqualTo(1));
            Assert.That(otherCalls, Is.EqualTo(2));
        }
    }
}
