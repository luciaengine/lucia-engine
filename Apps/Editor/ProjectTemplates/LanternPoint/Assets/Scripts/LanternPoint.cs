using System;
using System.Numerics;
using GameEngine;
using GameEngine.ECS;
using GameEngine.Scripting;

public sealed partial class LanternPoint : GameSystem, IGameSystemReloadState
{
    private const string Slot = "LanternPoint";
    private const string SaveFile = "voyage.bin";
    private bool m_OwnsSaves;
    private bool m_ReadError;
    private Voyage m_Voyage = null!;
    private Ui.Button? m_Wreck, m_Tower, m_Interact, m_Replay;
    private Ui.Label? m_Goal, m_Keys, m_Dock, m_Message;
    private bool? m_Victory;
    private int m_KeysFound, m_DoorsFound, m_RoomsFound;
    private bool m_Reachable;
    private float m_Time;
    private float m_Rocking = 1;

    internal void SetHandling(BoatHandling settings)
    {
        if (float.IsFinite(settings.CruiseSpeed))
            m_Voyage.Speed = Math.Clamp(settings.CruiseSpeed, 1, 8);
        if (float.IsFinite(settings.Rocking))
            m_Rocking = Math.Clamp(settings.Rocking, 0, 3);
    }

    internal static LanternPoint? Current { get; private set; }

    public override int Order => 10;

    public override void OnCreate()
    {
        if (!PlatformServices.IsInitialized)
            m_OwnsSaves = PlatformServices.Initialize("LanternPoint") == PlatformServices.Result.Ok;
        var result = PlatformServices.ReadSaveFile(Slot, SaveFile, out byte[] data);
        Progress stage = Progress.Searching;
        if (result == PlatformServices.Result.Ok && data.Length == 3 && data[0] == 1
            && data[1] <= (byte)Progress.Lit && data[2] == (byte)~data[1])
            stage = (Progress)data[1];
        else if (result != PlatformServices.Result.NotFound)
            m_ReadError = true;
        m_Voyage = new Voyage(stage, Save);
        Current = this;
    }

    public byte[] CaptureReloadState() => m_Voyage.Capture(m_Time);
    public bool TryRestoreReloadState(ReadOnlySpan<byte> state) => m_Voyage.Restore(state, ref m_Time);

    private bool Save(Progress stage)
    {
        byte[] record = { 1, (byte)stage, (byte)~(byte)stage };
        return !m_ReadError && PlatformServices.WriteSaveFile(Slot, SaveFile, record) == PlatformServices.Result.Ok
            && PlatformServices.CommitSave(Slot) == PlatformServices.Result.Ok;
    }

    private void ToWreck(Ui.ClickArgs _) => m_Voyage.Sail(Harbor.Wreck);
    private void ToTower(Ui.ClickArgs _) => m_Voyage.Sail(Harbor.Lighthouse);
    private void Use(Ui.ClickArgs _) => m_Voyage.Interact(m_Reachable);
    private void Retry(Ui.ClickArgs _) => m_Voyage.Replay();

    private void BindHud()
    {
        if (m_Wreck != null && m_Wreck.IsAlive && m_Tower != null && m_Tower.IsAlive &&
            m_Interact != null && m_Interact.IsAlive && m_Replay != null && m_Replay.IsAlive &&
            m_Goal != null && m_Goal.IsAlive && m_Message != null && m_Message.IsAlive &&
            m_Keys != null && m_Keys.IsAlive && m_Dock != null && m_Dock.IsAlive)
            return;
        UnbindHud();
        m_Wreck = Ui.FindElement("sail-wreck") as Ui.Button;
        m_Tower = Ui.FindElement("sail-tower") as Ui.Button;
        m_Interact = Ui.FindElement("interact") as Ui.Button;
        m_Replay = Ui.FindElement("play-again") as Ui.Button;
        m_Goal = Ui.FindElement("objective") as Ui.Label;
        m_Message = Ui.FindElement("message") as Ui.Label;
        m_Dock = Ui.FindElement("logbook") as Ui.Label;
        m_Keys = Ui.FindElement("inventory") as Ui.Label;
        if (m_Wreck != null) m_Wreck.Clicked += ToWreck;
        if (m_Tower != null) m_Tower.Clicked += ToTower;
        if (m_Interact != null) m_Interact.Clicked += Use;
        if (m_Replay != null) m_Replay.Clicked += Retry;
        m_Victory = null;
    }

    private void UnbindHud()
    {
        if (m_Wreck != null) m_Wreck.Clicked -= ToWreck;
        if (m_Tower != null) m_Tower.Clicked -= ToTower;
        if (m_Interact != null) m_Interact.Clicked -= Use;
        if (m_Replay != null) m_Replay.Clicked -= Retry;
    }

    public override void OnDestroy()
    {
        Current = null;
        UnbindHud();
        if (m_OwnsSaves)
            PlatformServices.Shutdown();
    }

    // Everyone steers the same boat. Each controller has its own rising edges,
    // so the crew can pass an action to the next player without releasing first.
    private readonly int[] m_Buttons = new int[4];

    private bool Pressed(GamepadButton button)
    {
        int mask = 1 << (int)button;
        bool pressed = false;
        for (int player = 0; player < m_Buttons.Length; ++player)
        {
            if (Input.IsGamepadButtonDown(player, button))
            {
                pressed |= (m_Buttons[player] & mask) == 0;
                m_Buttons[player] |= mask;
            }
            else
                m_Buttons[player] &= ~mask;
        }
        return pressed;
    }

    public override void OnUpdate(float deltaTime)
    {
        BindHud();
        // The entity pass visits the objects tagged on this scene. A missing, duplicated or
        // unreachable quest object must not issue a key or consume the one on board.
        m_Reachable = m_KeysFound == 1 && m_DoorsFound == 1 && m_RoomsFound == 1;
        m_KeysFound = m_DoorsFound = m_RoomsFound = 0;
        if (deltaTime > 0)
        {
            if (Pressed(GamepadButton.DpadLeft) || Input.WasKeyPressed(Key.Digit1)) ToWreck(default);
            if (Pressed(GamepadButton.DpadRight) || Input.WasKeyPressed(Key.Digit2)) ToTower(default);
            if (Pressed(GamepadButton.A) || Input.WasKeyPressed(Key.E)) Use(default);
            if (Pressed(GamepadButton.Y) || Input.WasKeyPressed(Key.R)) Retry(default);
            m_Time += deltaTime;
            m_Voyage.Advance(deltaTime);
        }

        bool lit = m_Voyage.Stage == Progress.Lit;
        bool carrying = m_Voyage.Stage == Progress.Carrying;
        m_Goal?.SetText(lit ? "Light restored" : carrying ? "Unlock the lighthouse" : "Find the brass key");
        m_Keys?.SetText(carrying ? "1 key" : "0 keys");
        m_Message?.SetText(m_ReadError ? "Cannot read the save. Progress is protected." : m_Voyage.Message);
        m_Dock?.SetText(m_Voyage.Underway ? "At sea" : m_Voyage.Location switch
        {
            Harbor.Lighthouse => "Lighthouse",
            Harbor.Wreck => "Shipwreck",
            _ => "At anchor"
        });
        if (lit != m_Victory)
        {
            if (lit)
                m_Replay?.RemoveClass("hidden");
            else
                m_Replay?.AddClass("hidden");
            m_Victory = lit;
        }
    }

    private static bool At(Vector3 landmark, in Transform pose)
    {
        double x = pose.Position.X - landmark.X;
        double z = pose.Position.Z - landmark.Z;
        return x * x + z * z <= 2.25;
    }

    internal void Animate(ref Transform pose, in GameplayTags tags)
    {
        float t = m_Time;
        bool lit = m_Voyage.Stage == Progress.Lit;
        if (tags.Contains("Lantern.Key", true))
        {
            m_KeysFound += At(new Vector3(-4.718f, 0, .753f), pose) ? 1 : 2;
            pose.Position.Y = m_Voyage.Stage == Progress.Searching ? 1.813f + .124f * MathF.Sin(t * 2.4f) : -12;
        }
        else if (tags.Contains("Lantern.Door", true))
        {
            m_DoorsFound += At(new Vector3(4.77f, 0, 1.543f), pose) ? 1 : 2;
            pose.Position.Y = lit ? -12 : 1.425;
        }
        else if (tags.Contains("Lantern.Room", true))
        {
            m_RoomsFound += At(new Vector3(4.77f, 0, 2.98f), pose) ? 1 : 2;
            pose.Position.Y = lit ? 1.31 : -12;
        }
        else if (tags.Contains("Lantern.Boat", true) || tags.Contains("Lantern.Wake", true))
        {
            bool boat = tags.Contains("Lantern.Boat", true);
            var position = m_Voyage.Position;
            position.Y = boat ? .047f + .046f * m_Rocking * MathF.Sin(3.21f * t) : m_Voyage.Underway ? 0 : -12;
            var rotation = Quaternion.CreateFromYawPitchRoll(m_Voyage.Heading,
                boat ? .045f * m_Rocking * MathF.Sin(t * 2.12f) : 0, boat ? .047f * m_Rocking * MathF.Sin(t * 2.51f) : 0);
            pose = Transform.FromTRS(WorldPosition.FromVector3(position), rotation, Vector3.One);
        }
        else if (tags.Contains("Lantern.Birds", true))
        {
            pose.Position.X = 3.527f * MathF.Sin(t * .332f);
            pose.Position.Y = 4.852f + .362f * MathF.Cos(t * .81f);
            pose.Position.Z = 5.799f + 2.334f * MathF.Cos(t * .332f);
        }
        else if (tags.Contains("Lantern.Buoys", true))
            pose.Position.Y = .034f + .053f * MathF.Sin(3.08f * t);
        else if (tags.Contains("Lantern.Sparkle", true))
        {
            pose.Position.X = .323f * MathF.Sin(t * .61f);
            pose.Position.Y = .057f * MathF.Cos(t * 1.75f);
        }
    }
}

public partial struct HarborActors : IEntitySystem
{
    public void Execute(ref Transform pose, in GameplayTags tags, float deltaTime)
    {
        LanternPoint.Current?.Animate(ref pose, in tags);
    }
}
