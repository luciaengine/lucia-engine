using System;
using System.Runtime.InteropServices;
using GameEngine.Scripting;
using GameEngine.Scripting.Networking;

[StructLayout(LayoutKind.Sequential)]
public struct RouteStats : IComponent
{
    public int Points;
}

public sealed class RouteScore
{
    public RouteStats Stats;
    [OwnerCall(1)]
    public void Award(int value) => Stats.Points += Math.Clamp(value, 0, 27);
}
