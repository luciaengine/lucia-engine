using GameEngine.Scripting;

public sealed partial class BrowserTick : GameSystem
{
    private int frames;

    public override void OnUpdate(float deltaTime)
    {
        if (++frames != 3)
            return;
        uint entity = Commands.CreateEntity();
        if (entity != 0 && deltaTime > 0)
            System.Console.WriteLine($"WebPlayer C# tick 3 created entity {entity}");
    }
}
