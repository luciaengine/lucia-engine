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

    /// <summary>Marked fields and system switches follow a preview. Unmarked objects stay local.</summary>
    [Test]
    public void TransfersDeclaredScalarsAndSystemActivation()
    {
        string name = "Fields" + Guid.NewGuid().ToString("N");
        string source = $$"""
            using System;
            using GameEngine.Scripting;
            public sealed class {{name}} : GameSystem
            {
                [PreviewField] private long score;
                [PreviewField] private string title = "";
                [PreviewField] private double time;
                [PreviewField] public bool complete;
                [PreviewField] private System.Numerics.Vector3 offset;
                [PreviewField] private System.Numerics.Quaternion heading;
                [PreviewField] public int[] inventory;
                [PreviewField] public System.Numerics.Vector2[] path;
                [PreviewField] public string[] names;
                private object local = new object();
                public override void OnEnable()
                {
                    score = (long)AppDomain.CurrentDomain.GetData("{{name}}")!;
                    title = "港 " + score;
                    time = score / 8.0;
                    complete = score > 10;
                    offset = new System.Numerics.Vector3(score, -1.5f, 0);
                    heading = new System.Numerics.Quaternion(0, 0, 0, score > 10 ? -1 : 1);
                    inventory = new[] { (int)score, 3 };
                    path = new[] { new System.Numerics.Vector2(2, score) };
                    names = new string[] { title, null };
                    AppDomain.CurrentDomain.SetData("{{name}}instance", this);
                }
            }
            public sealed class Pause{{name}} : GameSystem
            {
                public override void OnDisable() => AppDomain.CurrentDomain.SetData("{{name}}disabled", true);
            }
            """;
        ScriptCompileHelper.EnsureHrmLoaded();
        var (assembly, _) = ScriptCompileHelper.CompileCustomSources(source, name, new[] { typeof(GameSystem).Assembly.Location });
        int domain = HotReloadManager.LoadCompiledAssembly(assembly);
        Assert.That(domain, Is.Positive);
        var app = AppDomain.CurrentDomain;
        void Start(long score)
        {
            GameSystemRunner.Shutdown();
            app.SetData(name, score);
            app.SetData(name + "disabled", false);
            GameSystemRunner.Initialize(0);
        }
        try
        {
            Start(81);
            Assert.That(GameSystemRunner.SetSystemEnabled("Pause" + name, false), Is.True);
            var buffer = new byte[1024 * 1024];
            int length = Capture(buffer);
            Assert.That(length, Is.Positive);
            var state = JsonNode.Parse(buffer.AsSpan(0, length))!;
            Start(2);
            var instance = app.GetData(name + "instance")!;
            object? Read(string field) => instance.GetType().GetField(field,
                System.Reflection.BindingFlags.Instance | System.Reflection.BindingFlags.NonPublic |
                System.Reflection.BindingFlags.Public)!.GetValue(instance);
            var invalid = state.DeepClone();
            invalid["enabled"]!["unknown"] = false;
            Assert.That(Restore(invalid), Is.LessThan(0));
            Assert.That(app.GetData(name + "disabled"), Is.False);
            invalid = state.DeepClone();
            invalid["systems"]![0]!["data"] = Convert.ToBase64String("{}"u8);
            Assert.That(Restore(invalid), Is.LessThan(0));
            foreach (string malformed in new[] { "[2,3]", "[0,0,1e99]", "null" })
            {
                invalid = state.DeepClone();
                var record = invalid["systems"]![0]!;
                var data = JsonNode.Parse(Convert.FromBase64String(record["data"]!.GetValue<string>()))!;
                data[name + ".offset:Vector3"] = JsonNode.Parse(malformed);
                record["data"] = Convert.ToBase64String(System.Text.Encoding.UTF8.GetBytes(data.ToJsonString()));
                Assert.That(Restore(invalid), Is.LessThan(0));
            }
            Assert.That(Read("score"), Is.EqualTo(2L));
            Assert.That(app.GetData(name + "disabled"), Is.False);
            Start(2);
            instance = app.GetData(name + "instance")!;
            var local = Read("local");
            Assert.That(Restore(state), Is.Zero);
            Assert.That(Read("score"), Is.EqualTo(81L));
            Assert.That(Read("title"), Is.EqualTo("港 81"));
            Assert.That(Read("time"), Is.EqualTo(10.125));
            Assert.That(Read("complete"), Is.True);
            Assert.That(Read("offset"), Is.EqualTo(new System.Numerics.Vector3(81, -1.5f, 0)));
            Assert.That(Read("heading"), Is.EqualTo(new System.Numerics.Quaternion(0, 0, 0, -1)));
            Assert.That(Read("inventory"), Is.EqualTo(new[] { 81, 3 }));
            Assert.That(Read("path"), Is.EqualTo(new[] { new System.Numerics.Vector2(2, 81) }));
            Assert.That(Read("names"), Is.EqualTo(new string?[] { "港 81", null }));
            Assert.That(Read("local"), Is.SameAs(local));
            instance.GetType().GetField("inventory")!.SetValue(instance, new int[1025]);
            Assert.That(Capture(buffer), Is.LessThan(0));
            Assert.That(app.GetData(name + "disabled"), Is.True);
        }
        finally
        {
            GameSystemRunner.Shutdown();
            app.SetData(name, null);
            app.SetData(name + "instance", null);
            app.SetData(name + "disabled", null);
            HotReloadManager.UnloadDomain((ulong)domain);
        }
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
