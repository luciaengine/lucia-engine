#pragma once

#include <cstddef>
#include <cstdint>
#include <thread>

namespace GameEngine::Platform
{

/// Scheduling role applied to the calling OS thread.
enum class ThreadRole : std::uint8_t
{
    Main,
    Render,
    Worker,
    BackgroundIo,
};

/// Outcome of a thread QoS or memory placement hint request.
enum class QosApplyResult : std::uint8_t
{
    Applied,
    Partial,
    Unsupported,
    InvalidArgument,
    Failed,
};

/// Platform-specific tuning options for ScopedThreadQos::Apply().
struct ThreadQosOptions
{
    /// Linux/Android PR_SET_TIMERSLACK target in nanoseconds for Main and Render threads.
    /// Zero leaves the current slack unchanged (avoids kernel reset-to-default semantics).
    std::uint64_t LinuxTimerSlackNs = 1000u;

    /// Opts Main, Render, and Worker threads out of Windows EcoQoS execution-speed throttling.
    bool DisableWindowsPowerThrottling = true;

    /// Keeps Windows timer resolution requests honored across focus/occlusion changes.
    bool EnableWindowsHighResTimer = true;

    /// Registers Main and Render threads with the Windows MMCSS "Games" task via System32 avrt.dll.
    bool EnableWindowsMmcss = true;
};

/// RAII handle that applies OS scheduling/QoS hints to the calling thread and reverts them on release.
/// Move-only. Must be created and released on the same thread; releasing on another thread skips
/// thread-local restoration and logs a warning while still releasing any process-wide refcount.
class ScopedThreadQos
{
  public:
    ScopedThreadQos() noexcept = default;
    ~ScopedThreadQos() noexcept;

    ScopedThreadQos(const ScopedThreadQos&) = delete;
    ScopedThreadQos& operator=(const ScopedThreadQos&) = delete;

    ScopedThreadQos(ScopedThreadQos&& other) noexcept;
    ScopedThreadQos& operator=(ScopedThreadQos&& other) noexcept;

    /// Applies scheduling hints for `role` to the calling thread and returns a scoped restoration handle.
    [[nodiscard]] static ScopedThreadQos Apply(ThreadRole role,
                                                 const ThreadQosOptions& options = {}) noexcept;

    /// Reverts any OS state owned by this handle. Safe to call more than once.
    void Release() noexcept;

    /// Outcome returned when Apply() ran on this handle.
    [[nodiscard]] QosApplyResult GetResult() const noexcept { return m_Result; }

    /// Role passed to Apply(), or ThreadRole::Worker for a default-constructed handle.
    [[nodiscard]] ThreadRole GetRole() const noexcept { return m_Role; }

    /// True when this handle owns OS state that Release() will revert.
    [[nodiscard]] bool IsActive() const noexcept { return m_Active; }

  private:
    std::thread::id m_OwnerThreadId{};
    ThreadRole m_Role = ThreadRole::Worker;
    QosApplyResult m_Result = QosApplyResult::Unsupported;
    bool m_Active = false;

    bool m_HasPreviousAppleQos = false;
    int m_PreviousAppleQosClass = 0;
    int m_PreviousAppleRelativePriority = 0;

    bool m_HasPreviousLinuxTimerSlack = false;
    std::uint64_t m_PreviousLinuxTimerSlackNs = 0u;

    bool m_HasPreviousWindowsThrottling = false;
    std::uint32_t m_PreviousWindowsControlMask = 0u;
    std::uint32_t m_PreviousWindowsStateMask = 0u;
    bool m_AcquiredWindowsHighResTimer = false;
    void* m_WindowsMmcssHandle = nullptr;
};

/// Returns the operating system virtual-memory page size in bytes (falls back to 4096 if unavailable).
[[nodiscard]] std::size_t GetSystemPageSize() noexcept;

/// True when `addr` and `size` are non-empty and aligned to a power-of-two `pageSize`.
[[nodiscard]] bool IsAlignedForHugePages(const void* addr,
                                         std::size_t size,
                                         std::size_t pageSize) noexcept;

/// Advises the kernel to back a page-aligned memory slab with transparent huge pages when supported.
/// Returns InvalidArgument for null, zero-size, or misaligned slabs on every platform.
/// Returns Unsupported on platforms or kernels without transparent huge page support.
[[nodiscard]] QosApplyResult RequestTransparentHugePages(void* addr, std::size_t size) noexcept;

} // namespace GameEngine::Platform
