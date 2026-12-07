#pragma once

#include "UndoRedo/IEditorCommand.h"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace GameEngine::Editor
{

/// Branch-preserving revisions. The root is the state before its children.
class HistoryGraph
{
public:
    using NodeId = std::uint64_t;

    struct Node
    {
        NodeId Id = 0;
        NodeId Parent = 0;
        NodeId PreferredChild = 0;
        std::chrono::system_clock::time_point Timestamp;
        const char* GetName() const;
        std::string GetDescription() const;
        const char* GetTypeName() const;

    private:
        friend class HistoryGraph;
        std::unique_ptr<IEditorCommand> Command;
        std::size_t MemoryBytes = 0;
    };

    NodeId GetCurrent() const { return m_Current; }
    NodeId GetRoot() const { return m_Root; }
    const std::vector<Node>& GetNodes() const { return m_Nodes; }

    const Node* Find(NodeId id) const;

    std::vector<NodeId> GetAncestors() const;
    std::vector<NodeId> GetFuture() const;

    void Append(NodeId id, std::unique_ptr<IEditorCommand> command, std::size_t maxCount, std::size_t maxBytes);

    bool Undo();
    bool Redo();

    /// Replay through the common ancestor. Failed traversal restores its starting revision.
    bool Checkout(NodeId destination);

    std::vector<std::unique_ptr<IEditorCommand>> TakeActiveCommands();

private:
    Node* FindMutable(NodeId id);
    NodeId PreferredChild(NodeId id) const;
    void SetPreferredChild(NodeId id, NodeId child);
    void RestoreUndone(const std::vector<NodeId>& backwards, std::size_t count);
    bool ExceedsBudget(std::size_t maxCount, std::size_t maxBytes) const;
    // Removes the oldest revisions off the current path first, then the root end of the path, until
    // both `maxCount` and `maxBytes` are met (keeping at least the newest revision on the current path).
    void Trim(std::size_t maxCount, std::size_t maxBytes);
    NodeId NewestChild(NodeId parent) const;

    std::vector<Node> m_Nodes;
    NodeId m_Current = 0;
    NodeId m_Root = 0;
    NodeId m_RootPreferredChild = 0;
    std::size_t m_TotalMemoryBytes = 0;
};

} // namespace GameEngine::Editor
