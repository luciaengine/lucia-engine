// dotnet run --project Tools/Web/ScriptCacheTests
using System.Reflection;
using System.Runtime.Loader;
using GameEngine.Scripting.Web;

static void Require(bool condition, string message)
{
    if (!condition)
        throw new InvalidOperationException(message);
}

using var session = new WebScriptSession();
string source = "public static class Script { public static int Value = 7; }";
var files = new Dictionary<string, string> { ["Script.cs"] = source, ["Other.cs"] = "// comment" };

(Guid Id, Assembly Assembly) Play(int expected = 7)
{
    var diagnostic = session.Compile(files);
    Require(diagnostic == null, diagnostic ?? "");
    session.Start(1);
    var context = AssemblyLoadContext.All.Single(c =>
        c.Name?.StartsWith("GameEngine.WebProject.", StringComparison.Ordinal) == true);
    var assembly = context.Assemblies.Single();
    var value = assembly.GetType("Script", throwOnError: true)!.GetField("Value")!;
    Require((int)value.GetValue(null)! == expected, "Unexpected script or stale static state");
    value.SetValue(null, -1);
    session.Dispose();
    return (assembly.ManifestModule.ModuleVersionId, assembly);
}

var first = Play();
var replay = Play();
Require(first.Id == replay.Id, "An unchanged Play compiled a different image");
Require(first.Assembly != replay.Assembly, "Play reused a loaded assembly");

files["Script.cs"] = source.Replace("7", "8");
var changed = Play(8);
Require(changed.Id != first.Id, "A changed source reused the old image");
files["Script.cs"] = "broken source";
Require(!string.IsNullOrEmpty(session.Compile(files)), "A syntax error launched the previous game");
files["Script.cs"] = source.Replace("7", "8");
Require(Play(8).Id == changed.Id, "An unsuccessful compilation displaced the last good image");

files.Remove("Other.cs");
files["Moved.cs"] = "// comment";
var moved = Play(8);
Require(moved.Id != changed.Id, "A renamed source reused the old image");
files = new Dictionary<string, string>(files.Reverse());
var reordered = Play(8);
Require(reordered.Id != moved.Id, "A reordered compilation reused the previous image");
files["Moved.cs"] = "//" + new string('x', 1024 * 1024);
Require(Play(8).Id != Play(8).Id, "A large source remained cached");
files.Clear();
Require(session.Compile(files) == null, "Removing all scripts should start a script-free session");
Require(!AssemblyLoadContext.All.Any(c => c.Name?.StartsWith("GameEngine.WebProject.", StringComparison.Ordinal) == true),
        "Removing all scripts loaded a cached image");
Console.WriteLine("PASS browser script reuse, fresh static state, invalidation and retention limits");
