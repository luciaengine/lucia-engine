namespace GameEngine.UnrealConverter;

public static class Program
{
    public static int Main(string[] args)
    {
        using var cts = new CancellationTokenSource();
        Console.CancelKeyPress += (_, e) =>
        {
            e.Cancel = true;
            cts.Cancel();
        };

        return UnrealConversionPipeline.Execute(
            args,
            Console.Out.WriteLine,
            Console.Error.WriteLine,
            () => cts.IsCancellationRequested);
    }
}
