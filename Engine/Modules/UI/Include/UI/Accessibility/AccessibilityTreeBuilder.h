#pragma once

#include "UI/Accessibility/AccessibilityTypes.h"

#include <cstdint>
#include <mutex>
#include <vector>

namespace GameEngine
{
class UIElement;
} // namespace GameEngine

namespace GameEngine::UI
{

/// Projects a retained `UIElement` hierarchy into a flat accessibility snapshot,
/// computes monotonic incremental tree updates, and provides a thread-safe action
/// queue for dispatching bridge requests on the UI thread.
///
/// Thread affinity:
/// - `BuildSnapshot`, `BuildIncrementalUpdate`, `GetLastSnapshot`, `GetRevision`,
///   `Reset`, `ComputeNodeId`, and `DispatchAction` run on the UI thread.
/// - `QueueAction` and `DrainActions` are thread-safe and may be called from any thread.
class AccessibilityTreeBuilder
{
  public:
    AccessibilityTreeBuilder() = default;
    ~AccessibilityTreeBuilder() = default;

    AccessibilityTreeBuilder(const AccessibilityTreeBuilder&) = delete;
    AccessibilityTreeBuilder& operator=(const AccessibilityTreeBuilder&) = delete;
    AccessibilityTreeBuilder(AccessibilityTreeBuilder&&) = delete;
    AccessibilityTreeBuilder& operator=(AccessibilityTreeBuilder&&) = delete;

    /// Computes the deterministic accessibility node ID for `element` using its
    /// explicit element ID (when non-empty) or its structural path from the nearest
    /// identified ancestor or tree root.
    static AccessibilityNodeId ComputeNodeId(const UIElement& element);

    /// Walks `root` and produces a complete flat snapshot without modifying cached state.
    /// When `focusedId` is `kInvalidAccessibilityNodeId`, focus falls back to
    /// `UIElement::IsPseudoFocused()`.
    AccessibilitySnapshot BuildSnapshot(const UIElement* root,
                                        AccessibilityNodeId focusedId = kInvalidAccessibilityNodeId) const;

    /// Walks `root`, diffs against the previous snapshot, stores the new snapshot, and
    /// returns only added, updated, and removed nodes. `Revision` increments monotonically
    /// whenever the snapshot, focus target, or root changes.
    AccessibilityTreeUpdate BuildIncrementalUpdate(const UIElement* root,
                                                   AccessibilityNodeId focusedId = kInvalidAccessibilityNodeId);

    /// Most recent snapshot recorded by `BuildIncrementalUpdate`.
    const AccessibilitySnapshot& GetLastSnapshot() const noexcept { return m_LastSnapshot; }

    /// Current monotonic revision number (0 before the first update).
    std::uint64_t GetRevision() const noexcept { return m_Revision; }

    /// Clears the cached snapshot and resets the revision counter to 0.
    void Reset();

    /// Enqueues an action request for deferred UI-thread dispatch. Safe from any thread.
    void QueueAction(const AccessibilityActionRequest& request);

    /// Moves all pending action requests out of the queue in FIFO order. Safe from any thread.
    std::vector<AccessibilityActionRequest> DrainActions();

    /// Resolves `request.TargetId` within `root` and dispatches the action through
    /// the target element's public control APIs. Returns false when the target is
    /// missing, disabled, or does not support the requested action.
    static bool DispatchAction(UIElement* root, const AccessibilityActionRequest& request);

  private:
    AccessibilitySnapshot m_LastSnapshot;
    std::uint64_t m_Revision = 0;
    bool m_HasSnapshot = false;

    std::mutex m_ActionMutex;
    std::vector<AccessibilityActionRequest> m_PendingActions;
};

} // namespace GameEngine::UI
