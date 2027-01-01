using System;
using System.Collections.Generic;
using GameEngine.HotReload;
using GameEngine.Scripting;
using GameEngine.Scripting.Runtime;
using NUnit.Framework;

namespace GameEngine.ManagedInteropTests
{
    /// <summary>Two collectible script domains transfer only the state the game opted into.</summary>
    public sealed class GameSystemReloadStateTests
    {
        /// <summary>The replacement sees the running inventory before OnEnable. A new Play starts clean.</summary>
        [TestCase("normal", true)]
        [TestCase("decline", false)]
        [TestCase("oversize", false)]
        [TestCase("throw", false)]
        [TestCase("otherAssembly", false)]
        public void ScriptReplacement_TransfersOnlyCompatibleState(string mode, bool inherited)
        {
            ScriptCompileHelper.EnsureHrmLoaded();
            string name = "Voyage" + Guid.NewGuid().ToString("N");
            var domains = new List<ulong>();
            void Load(int start, string assembly, string capture, bool accept)
            {
                string source = $$"""
                    using System;
                    using System.Runtime.CompilerServices;
                    using GameEngine.Scripting;
                    using GameEngine.Scripting.Runtime;
                    public sealed class {{name}} : GameSystem, IGameSystemReloadState
                    {
                        private byte[] inventory = new byte[1];
                        [ModuleInitializer]
                        public static void Register() =>
                            GameSystemRunner.RegisterGameSystem("{{name}}", () => new {{name}}(), 0);
                        public override void OnCreate() => inventory[0] = {{start}};
                        public override void OnEnable() => AppDomain.CurrentDomain.SetData("{{name}}", (int)inventory[0]);
                        public override void OnDestroy() => inventory[0] = 99;
                        public byte[] CaptureReloadState() => {{capture}};
                        public bool TryRestoreReloadState(ReadOnlySpan<byte> bytes)
                        {
                            if (!{{(accept ? "true" : "false")}}) return false;
                            inventory[0] = bytes[0];
                            return true;
                        }
                    }
                    """;
                var (bytes, _) = ScriptCompileHelper.CompileCustomSources(source, assembly, new[]
                {
                    typeof(GameSystem).Assembly.Location, typeof(GameSystemRunner).Assembly.Location
                });
                int domain = HotReloadManager.LoadCompiledAssembly(bytes);
                Assert.That(domain, Is.Positive);
                domains.Add((ulong)domain);
            }

            GameSystemRunner.Shutdown();
            try
            {
                Load(7, name, mode switch
                {
                    "oversize" => "new byte[262145]",
                    "throw" => "throw new InvalidOperationException()",
                    _ => "inventory"
                }, true);
                GameSystemRunner.Initialize(0);
                Assert.That(AppDomain.CurrentDomain.GetData(name), Is.EqualTo(7));
                Load(2, mode == "otherAssembly" ? name + "Other" : name, "inventory", mode != "decline");
                Assert.That(AppDomain.CurrentDomain.GetData(name), Is.EqualTo(inherited ? 7 : 2));
                GameSystemRunner.Shutdown();
                GameSystemRunner.Initialize(0);
                Assert.That(AppDomain.CurrentDomain.GetData(name), Is.EqualTo(2));
            }
            finally
            {
                GameSystemRunner.Shutdown();
                foreach (ulong domain in domains)
                    HotReloadManager.UnloadDomain(domain);
                AppDomain.CurrentDomain.SetData(name, null);
            }
        }
    }
}
