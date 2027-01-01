using System;

namespace GameEngine.Scripting;

/// <summary>
/// Opt into transferring gameplay between two paused editor instances. Both systems have
/// already run OnCreate and, when enabled, OnEnable. Changed enable flags run their transition hooks before payload restoration.
/// </summary>
public interface IGameSystemPreviewState
{
    /// <summary>
    /// Read up to 256 KiB of self-contained, versioned data without changing the running game.
    /// Use stable game IDs. Keep entity handles, UI objects and event subscriptions local.
    /// </summary>
    byte[] CapturePreviewState();

    /// <summary>
    /// Validate the complete record before applying it to the preview's existing objects.
    /// Return false on incompatibility. The host discards a failed preview.
    /// </summary>
    bool TryRestorePreviewState(ReadOnlySpan<byte> state);
}
