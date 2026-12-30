#pragma once

namespace GameEngine::Memory
{

/// Returns the active mimalloc version (encoded as major * 10000 + minor * 100 + patch)
/// when mimalloc is linked into the current executable, or 0 when disabled.
int GetActiveMimallocVersion() noexcept;

/// Returns true when mimalloc's Windows CRT redirection DLL is active in this process,
/// or false on other platforms and when mimalloc is disabled.
bool IsMimallocRedirected() noexcept;

} // namespace GameEngine::Memory
