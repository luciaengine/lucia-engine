using System;

namespace GameEngine.Scripting
{
    /// <summary>
    /// Opt a registered partial GameSystem into an in-memory handoff when its code is replaced
    /// during Play. The replacement must come from the same assembly name and have the same
    /// full type name. A new play session always starts without a handoff.
    /// </summary>
    public interface IGameSystemReloadState
    {
        /// <summary>
        /// Return up to 256 KiB of versioned, self-contained game data before OnDisable and
        /// OnDestroy. Use stable game IDs. Reacquire engine objects and subscriptions in OnCreate.
        /// </summary>
        byte[] CaptureReloadState();

        /// <summary>
        /// Called after OnCreate and before OnEnable. Validate the entire record before applying
        /// it. Return false to keep the state initialized by OnCreate and report a rejected handoff.
        /// </summary>
        bool TryRestoreReloadState(ReadOnlySpan<byte> state);
    }
}
