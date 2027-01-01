using System.Runtime.InteropServices;
using GameEngine.ECS;
using GameEngine.Scripting;

[StructLayout(LayoutKind.Sequential)]
public struct BoatHandling : IComponent
{
    public float CruiseSpeed;
    public float Rocking;
}

public partial struct ApplyBoatHandling : IEntitySystem
{
    public void Execute(in BoatHandling settings, in GameplayTags tags, float deltaTime)
    {
        if (tags.Contains("Lantern.Boat", true))
            LanternPoint.Current?.SetHandling(settings);
    }
}
