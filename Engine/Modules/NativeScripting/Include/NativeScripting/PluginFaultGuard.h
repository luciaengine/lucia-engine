#pragma once

#include "Types/Types.h"

#include <functional>
#include <memory>
#include <span>
#include <string>
#include <type_traits>
#include <utility>

namespace GameEngine::NativeScripting
{

/// Classification of a fault caught around a guest plugin invocation.
enum class FaultKind : uint8
{
    None = 0,
    AccessViolation = 1,
    BusError = 2,
    FloatingPointError = 3,
    IllegalInstruction = 4,
    CppException = 5,
    UnknownFault = 6
};

/// Result returned by a guarded guest plugin call.
struct FaultGuardResult
{
    bool Ok = true;
    FaultKind Kind = FaultKind::None;
    uint32 FallbackVersion = 0;
};

/// Converts a `FaultKind` value into a readable diagnostic name.
const char* FaultKindToString(FaultKind kind);

using FaultGuardThunk = void (*)(void* context);

/// Low-level crash-isolation trampoline. Returns `true` when `thunk(context)` completed without
/// raising a fatal hardware fault, or `false` with `outKind` populated if a fault was trapped.
/// Uses SEH on Windows and thread-safe `sigsetjmp`/`siglongjmp` with saved `sigaction` handlers
/// on POSIX systems for `SIGSEGV`, `SIGBUS`, `SIGFPE`, and `SIGILL`.
bool InvokeWithFaultGuardRaw(FaultGuardThunk thunk, void* context, FaultKind& outKind) noexcept;

/// Invokes `fn` inside the cross-platform fault guard.
/// C++ exceptions thrown by `fn` are caught inside the callable frame and reported as
/// `FaultKind::CppException` so C++ stack unwinding completes cleanly before returning.
template <class Fn>
FaultGuardResult InvokeWithFaultGuard(Fn&& fn) noexcept
{
    struct InvocationState
    {
        std::remove_reference_t<Fn>* Callable = nullptr;
        bool ThrewCppException = false;
    };

    InvocationState state{std::addressof(fn), false};
    FaultGuardThunk thunk = [](void* context)
    {
        auto* invocation = static_cast<InvocationState*>(context);
        try
        {
            (*invocation->Callable)();
        }
        catch (...)
        {
            invocation->ThrewCppException = true;
        }
    };

    FaultKind faultKind = FaultKind::None;
    const bool completed = InvokeWithFaultGuardRaw(thunk, &state, faultKind);
    if (!completed)
    {
        return {false, faultKind, 0};
    }
    if (state.ThrewCppException)
    {
        return {false, FaultKind::CppException, 0};
    }
    return {true, FaultKind::None, 0};
}

/// Coordinates hot-reloaded plugin versions, checkpointed state snapshots, and automatic rollback
/// to the previous working version when a guarded guest invocation faults.
class PluginRollbackManager
{
public:
    using ReloadCallback = std::function<bool(uint32 version, const String& binaryPath)>;
    using RestoreStateCallback = std::function<bool(uint32 version, std::span<const uint8> state)>;

    void SetReloadCallback(ReloadCallback callback);
    void SetRestoreStateCallback(RestoreStateCallback callback);

    /// Registers an initial known-good plugin version without populating the rollback slot.
    void RegisterKnownGoodVersion(uint32 version, String binaryPath, std::span<const uint8> stateSnapshot = {});

    /// Promotes `newVersion` as the active binary, shifting the currently active version and its
    /// checkpointed state into the previous fallback slot.
    void PromoteVersion(uint32 newVersion, String newBinaryPath, std::span<const uint8> checkpointedState = {});

    /// Updates the checkpointed state bytes associated with the currently active version.
    void CheckpointActiveState(std::span<const uint8> stateSnapshot);

    /// Manually triggers rollback to the previous known-good version if one is recorded.
    bool TriggerRollback(uint32& outFallbackVersion);

    /// Runs `fn` inside the cross-platform fault guard and automatically triggers rollback to the
    /// previous working version on fault.
    template <class Fn>
    FaultGuardResult InvokeGuarded(Fn&& fn)
    {
        FaultGuardResult result = InvokeWithFaultGuard(std::forward<Fn>(fn));
        if (result.Ok)
        {
            return result;
        }
        HandleFault(result);
        return result;
    }

    uint32 ActiveVersion() const { return m_ActiveVersion; }
    uint32 PreviousVersion() const { return m_PreviousVersion; }
    bool HasActiveVersion() const { return m_HasActive; }
    bool HasPreviousVersion() const { return m_HasPrevious; }
    const String& ActiveBinaryPath() const { return m_ActiveBinaryPath; }
    const String& PreviousBinaryPath() const { return m_PreviousBinaryPath; }
    std::span<const uint8> ActiveState() const { return m_ActiveState; }
    std::span<const uint8> PreviousState() const { return m_PreviousState; }
    uint32 FaultCount() const { return m_FaultCount; }
    uint32 RollbackCount() const { return m_RollbackCount; }
    FaultKind LastFault() const { return m_LastFault; }

private:
    void HandleFault(FaultGuardResult& result);

    uint32 m_ActiveVersion = 0;
    uint32 m_PreviousVersion = 0;
    bool m_HasActive = false;
    bool m_HasPrevious = false;
    String m_ActiveBinaryPath;
    String m_PreviousBinaryPath;
    Vector<uint8> m_ActiveState;
    Vector<uint8> m_PreviousState;
    uint32 m_FaultCount = 0;
    uint32 m_RollbackCount = 0;
    FaultKind m_LastFault = FaultKind::None;
    ReloadCallback m_ReloadCallback;
    RestoreStateCallback m_RestoreStateCallback;
};

} // namespace GameEngine::NativeScripting
