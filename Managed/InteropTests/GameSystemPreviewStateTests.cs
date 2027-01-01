using System;
using System.Text.Json;
using System.Text.Json.Nodes;
using GameEngine.Editor.Managed;
using GameEngine.HotReload;
using GameEngine.Scripting;
using GameEngine.Scripting.Runtime;
using NUnit.Framework;

namespace GameEngine.ManagedInteropTests;

/// <summary>Exercise the editor's native ABI with a collectible game assembly.</summary>
[NonParallelizable]
public sealed class GameSystemPreviewStateTests
{
    private static unsafe int Capture(byte[] output)
    {
        delegate* unmanaged[Cdecl]<byte*, int, int> capture = &PreviewScripts.Capture;
        fixed (byte* bytes = output)
            return capture(bytes, output.Length);
    }

    private static unsafe int Restore(JsonNode state)
    {
        delegate* unmanaged[Cdecl]<byte*, int, int> restore = &PreviewScripts.Restore;
        byte[] input = JsonSerializer.SerializeToUtf8Bytes(state);
        fixed (byte* bytes = input)
            return restore(bytes, input.Length);
    }

    /// <summary>A world without a managed runner is explicit and cannot receive a nonempty payload.</summary>
    [Test]
    public void InactiveRunnerRejectsForeignScripts()
    {
        GameSystemRunner.Shutdown();
        var buffer = new byte[1024];
        int length = Capture(buffer);
        Assert.That(length, Is.Positive);
        var state = JsonNode.Parse(buffer.AsSpan(0, length))!;
        Assert.That((bool)state["available"]!, Is.False);
        Assert.That(state["systems"]!.AsArray().Count, Is.Zero);
        Assert.That((int)state["skipped"]!, Is.Zero);
        Assert.That(Restore(state), Is.Zero);
        state["systems"]!.AsArray().Add(new JsonObject());
        Assert.That(Restore(state), Is.LessThan(0));
    }

    /// <summary>A paused receiver keeps its own objects and receives only the selected game data.</summary>
    [Test]
    public void TransferRequiresMatchingSystemsAndValidVersionedState()
    {
        string name = "Run" + Guid.NewGuid().ToString("N");
        string source = $$"""
            using System;
            using GameEngine.Scripting;
            public sealed class {{name}} : GameSystem, IGameSystemPreviewState
            {
                private byte keys;
                private object runner = new object();
                public override void OnEnable()
                {
                    keys = (byte)(int)AppDomain.CurrentDomain.GetData("{{name}}")!;
                    AppDomain.CurrentDomain.SetData("{{name}}runner", runner);
                }
                public byte[] CapturePreviewState() => keys switch {
                    98 => throw new InvalidOperationException(),
                    99 => new byte[262145],
                    _ => new byte[] { 1, keys }
                };
                public bool TryRestorePreviewState(ReadOnlySpan<byte> data)
                {
                    if (data.Length != 2 || data[0] != 1) return false;
                    if (data[1] == 98) throw new InvalidOperationException();
                    keys = data[1];
                    AppDomain.CurrentDomain.SetData("{{name}}", (int)keys);
                    AppDomain.CurrentDomain.SetData("{{name}}runner", runner);
                    return true;
                }
            }
            public sealed class Omitted{{name}} : GameSystem {}
            """;
        ScriptCompileHelper.EnsureHrmLoaded();
        var (assembly, _) = ScriptCompileHelper.CompileCustomSources(source, name, new[] { typeof(GameSystem).Assembly.Location });
        int domain = HotReloadManager.LoadCompiledAssembly(assembly);
        Assert.That(domain, Is.Positive);
        var buffer = new byte[1024 * 1024];
        var app = AppDomain.CurrentDomain;
        void Start(int keys)
        {
            GameSystemRunner.Shutdown();
            app.SetData(name, keys);
            GameSystemRunner.Initialize(0);
        }
        try
        {
            Start(7);
            Assert.That(Capture(new byte[8]), Is.LessThan(0));
            int length = Capture(buffer);
            Assert.That(length, Is.Positive);
            var state = JsonNode.Parse(buffer.AsSpan(0, length))!;
            Assert.That((int)state["skipped"]!, Is.GreaterThanOrEqualTo(1));
            Assert.That(state["systems"]!.AsArray().Count, Is.EqualTo(1));
            object? original = app.GetData(name + "runner");
            Start(2);
            object? runner = app.GetData(name + "runner");
            Assert.That(runner, Is.Not.Null.And.Not.SameAs(original));
            foreach (string key in new[] { "type", "assembly", "data" })
            {
                var invalid = state.DeepClone();
                invalid["systems"]![0]![key] = "unknown";
                Assert.That(Restore(invalid), Is.LessThan(0));
            }
            var missing = state.DeepClone();
            missing["systems"]!.AsArray().Clear();
            Assert.That(Restore(missing), Is.LessThan(0));
            var duplicate = state.DeepClone();
            duplicate["systems"]!.AsArray().Add(state["systems"]![0]!.DeepClone());
            Assert.That(Restore(duplicate), Is.LessThan(0));
            var mismatch = state.DeepClone();
            mismatch["version"] = 99;
            Assert.That(Restore(mismatch), Is.LessThan(0));
            foreach (byte[] bytes in new[] { new byte[] { 2, 1 }, new byte[] { 1, 98 }, new byte[262145] })
            {
                var invalid = state.DeepClone();
                invalid["systems"]![0]!["data"] = Convert.ToBase64String(bytes);
                Assert.That(Restore(invalid), Is.LessThan(0));
            }
            Assert.That(app.GetData(name), Is.EqualTo(2));
            Assert.That(Restore(state), Is.Zero);
            Assert.That(app.GetData(name), Is.EqualTo(7));
            Assert.That(app.GetData(name + "runner"), Is.SameAs(runner));
            Start(98);
            Assert.That(Capture(buffer), Is.LessThan(0));
            Start(99);
            Assert.That(Capture(buffer), Is.LessThan(0));
        }
        finally
        {
            GameSystemRunner.Shutdown();
            HotReloadManager.UnloadDomain((ulong)domain);
            app.SetData(name, null);
            app.SetData(name + "runner", null);
        }
    }
}
