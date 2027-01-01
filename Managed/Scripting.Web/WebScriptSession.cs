using System.IO.Compression;
using System.Reflection;
using System.Runtime.CompilerServices;
using System.Runtime.Loader;
using GameEngine.Scripting.Runtime;
using GameEngine.SourceGenerators;
using Microsoft.CodeAnalysis;
using Microsoft.CodeAnalysis.CSharp;

[assembly: InternalsVisibleTo("ScriptCacheTests")]

namespace GameEngine.Scripting.Web;

/// <summary>Compiles a project's C# sources and runs its systems for a browser play session.</summary>
internal sealed class WebScriptSession : IDisposable
{
    private readonly MetadataReference[] m_References;
    private AssemblyLoadContext? m_Context;
    private Assembly? m_Prepared;

    // BrowserPlayMode keeps this host between Play cycles. Retain one small compiler result,
    // never a loaded assembly, world, user instance or collectible context.
    private sealed record Build(string Name, KeyValuePair<string, string>[] Sources, ArraySegment<byte> Image);
    private Build? m_LastBuild;

    public WebScriptSession()
    {
        m_References = ReadReferences().Select(image => MetadataReference.CreateFromImage(image)).ToArray();
    }

    /// <summary>Returns compiler diagnostics when the project cannot start.</summary>
    public string? Compile(IReadOnlyDictionary<string, string> sources)
    {
        Dispose();
        if (sources.Count == 0)
        {
            m_LastBuild = null;
            return null;
        }

        // Parsing and generator output can depend on path and source enumeration order.
        if (m_LastBuild is { } cached && cached.Sources.Length == sources.Count &&
            sources.SequenceEqual(cached.Sources))
        {
            using var replay = new MemoryStream(cached.Image.Array!, cached.Image.Offset, cached.Image.Count, writable: false);
            Load(cached.Name, replay);
            return null;
        }

        var parseOptions = new CSharpParseOptions(LanguageVersion.Latest);
        var syntax = sources.Select(source => CSharpSyntaxTree.ParseText(source.Value, parseOptions, source.Key));
        var name = "GameEngine.WebProject." + Guid.NewGuid().ToString("N");
        // The editor and OPFS already occupy the browser thread pool. An emit waiting for
        // parallel compiler jobs can exhaust the remaining workers and stall the frame.
        var compilation = CSharpCompilation.Create(name, syntax, m_References,
            new CSharpCompilationOptions(OutputKind.DynamicallyLinkedLibrary, allowUnsafe: true, concurrentBuild: false));
        var generator = new EntitySystemGenerator().AsSourceGenerator();
        CSharpGeneratorDriver.Create(new[] { generator }, parseOptions: parseOptions)
            .RunGeneratorsAndUpdateCompilation(compilation, out var generated, out var generatorDiagnostics);

        using var image = new MemoryStream();
        var result = generated.Emit(image);
        if (!result.Success || generatorDiagnostics.Any(diagnostic => diagnostic.Severity == DiagnosticSeverity.Error))
        {
            return string.Join(Environment.NewLine, generatorDiagnostics.Concat(result.Diagnostics)
                .Where(diagnostic => diagnostic.Severity == DiagnosticSeverity.Error));
        }

        Load(name, image);
        m_LastBuild = sources.Count <= 1024 && image.Capacity <= 2 * 1024 * 1024 &&
            sources.Sum(pair => (long)pair.Key.Length + pair.Value.Length) <= 1024 * 1024 &&
            image.TryGetBuffer(out var bytes) ? new Build(name, sources.ToArray(), bytes) : null;
        return null;
    }

    private void Load(string name, MemoryStream image)
    {
        var context = new AssemblyLoadContext(name, isCollectible: true);
        try
        {
            image.Position = 0;
            var assembly = context.LoadFromStream(image);
            RuntimeHelpers.RunModuleConstructor(assembly.ManifestModule.ModuleHandle);
            m_Prepared = assembly;
            m_Context = context;
        }
        catch
        {
            GameSystemRunner.Shutdown();
            context.Unload();
            throw;
        }
    }

    /// <summary>Start only after the editor has applied the scene data for the registered types.</summary>
    public void Start(ulong world)
    {
        if (m_Prepared == null)
            return;
        GameSystemRunner.Initialize(world, m_Prepared);
        m_Prepared = null;
    }

    public void Tick(float seconds)
    {
        if (m_Context != null && m_Prepared == null)
            GameSystemRunner.Tick(seconds);
    }

    public void Dispose()
    {
        var context = m_Context;
        if (context == null)
            return;
        m_Context = null;
        m_Prepared = null;
        try
        {
            GameSystemRunner.Shutdown();
        }
        finally
        {
            context.Unload();
        }
    }

    private static IEnumerable<byte[]> ReadReferences()
    {
        using var references = typeof(WebScriptSession).Assembly.GetManifestResourceStream("Lucia.ScriptReferences")
            ?? throw new InvalidOperationException("The browser script references are missing.");
        using var archive = new ZipArchive(references);
        foreach (var entry in archive.Entries)
        {
            using var stream = entry.Open();
            using var image = new MemoryStream();
            stream.CopyTo(image);
            yield return image.ToArray();
        }
    }
}
