using System;
using System.IO;
using GameEngine;
using GameEngine.ECS;
using GameEngine.Scripting;

public sealed class PlaytestProbe : GameSystem
{
    // The test and the game synchronize at two checkpoints, independent of the inspection channel.
    private readonly string m_Directory = Environment.GetEnvironmentVariable("GE_PLAYTEST_PROBE");
    private SceneLoadOperation m_Cave;
    private Entity m_Player;
    private int m_Tick;

    public override void OnUpdate(float deltaTime)
    {
        if (File.Exists(Path.Combine(m_Directory, "stop")))
        {
            Application.RequestExit();
            return;
        }

        if (SceneLoader.IsLoading())
            return;
        if (++m_Tick == 5)
        {
            bool accepted = Playtest.Set("country", "Chile");
            Console.WriteLine($"PROBE_READY enabled={Playtest.IsEnabled()} accepted={accepted}");
        }
        if (!Playtest.IsEnabled())
            return;
        if (m_Cave.Id == 0 && File.Exists(Path.Combine(m_Directory, "enter")))
        {
            m_Cave = SceneLoader.Load("Cave.scene");
            return;
        }

        if (!m_Player.IsValid || !World.IsEntityValid(m_Player))
            m_Player = World.CreateEmptyEntity("Player");
        Transform player = ComponentType<Transform>.Get(World, m_Player);
        player.Position.X += 0.125;
        ComponentType<Transform>.Set(World, m_Player, player);
        Playtest.Set("character", "Lúa");
        Playtest.Set("position", FormattableString.Invariant($"{player.Position.X:F3},0,0"));
        if (m_Cave.Id == 0)
        {
            Playtest.Set("room", "Pier");
            Playtest.Set("boat", "Skiff");
        }
        else if (SceneLoader.IsReadyToShow(m_Cave))
        {
            Playtest.Set("room", "Pool");
            Playtest.Set("cave", "Crystal");
            Playtest.Remove("boat");
        }
    }
}
