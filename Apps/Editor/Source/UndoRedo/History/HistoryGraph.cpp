#include "UndoRedo/History/HistoryGraph.h"

#include "Types/FlatSet.h"

#include <algorithm>
#include <cassert>
#include <utility>

namespace GameEngine::Editor
{

const char* HistoryGraph::Node::GetName() const
{
    return Command->GetName();
}

std::string HistoryGraph::Node::GetDescription() const
{
    return Command->GetDescription();
}

const char* HistoryGraph::Node::GetTypeName() const
{
    return Command->GetTypeName();
}

const HistoryGraph::Node* HistoryGraph::Find(NodeId id) const
{
    const auto found = std::lower_bound(m_Nodes.begin(), m_Nodes.end(), id,
                                        [](const Node& node, NodeId value) { return node.Id < value; });
    return found != m_Nodes.end() && found->Id == id ? &*found : nullptr;
}

std::vector<HistoryGraph::NodeId> HistoryGraph::GetAncestors() const
{
    std::vector<NodeId> result;
    for (NodeId id = m_Current; id != m_Root;)
    {
        const Node* node = Find(id);
        if (!node)
            break;
        result.push_back(id);
        id = node->Parent;
    }
    std::reverse(result.begin(), result.end());
    return result;
}

std::vector<HistoryGraph::NodeId> HistoryGraph::GetFuture() const
{
    std::vector<NodeId> result;
    NodeId id = PreferredChild(m_Current);
    while (const Node* node = Find(id))
    {
        result.push_back(id);
        id = node->PreferredChild;
    }
    return result;
}

void HistoryGraph::Append(NodeId id, std::unique_ptr<IEditorCommand> command, std::size_t maxCount,
                          std::size_t maxBytes)
{
    SetPreferredChild(m_Current, id);
    Node node;
    node.Id = id;
    node.Parent = m_Current;
    node.MemoryBytes = command ? command->EstimateMemoryBytes() : 0u;
    node.Timestamp = std::chrono::system_clock::now();
    node.Command = std::move(command);
    m_TotalMemoryBytes += node.MemoryBytes;
    m_Nodes.push_back(std::move(node));
    m_Current = id;
    Trim(maxCount, maxBytes);
}

bool HistoryGraph::Undo()
{
    const Node* node = Find(m_Current);
    return node && Checkout(node->Parent);
}

bool HistoryGraph::Redo()
{
    const NodeId child = PreferredChild(m_Current);
    return child != 0 && Checkout(child);
}

bool HistoryGraph::Checkout(NodeId destination)
{
    if (destination == m_Current)
        return true;
    if (destination != m_Root && !Find(destination))
        return false;

    std::vector<NodeId> backwards;
    std::vector<NodeId> forwards;
    NodeId left = m_Current;
    NodeId right = destination;
    // Parents precede their children because node IDs are never reused.
    while (left != right)
    {
        if (left > right)
        {
            backwards.push_back(left);
            left = Find(left)->Parent;
        }
        else
        {
            forwards.push_back(right);
            right = Find(right)->Parent;
        }
    }

    std::size_t undone = 0;
    for (NodeId id : backwards)
    {
        if (!Find(id)->Command->TryUndo())
        {
            RestoreUndone(backwards, undone);
            return false;
        }
        ++undone;
    }

    std::reverse(forwards.begin(), forwards.end());
    std::size_t redone = 0;
    for (NodeId id : forwards)
    {
        if (!Find(id)->Command->TryRedo())
        {
            while (redone > 0)
                Find(forwards[--redone])->Command->TryUndo();
            RestoreUndone(backwards, undone);
            return false;
        }
        ++redone;
    }

    for (NodeId id : backwards)
        SetPreferredChild(Find(id)->Parent, id);
    for (NodeId id : forwards)
        SetPreferredChild(Find(id)->Parent, id);
    m_Current = destination;
    for (NodeId id : backwards)
        Find(id)->Command->NotifyReplay();
    for (NodeId id : forwards)
        Find(id)->Command->NotifyReplay();
    return true;
}

std::vector<std::unique_ptr<IEditorCommand>> HistoryGraph::TakeActiveCommands()
{
    std::vector<std::unique_ptr<IEditorCommand>> commands;
    for (NodeId id : GetAncestors())
        commands.push_back(std::move(FindMutable(id)->Command));
    *this = {};
    return commands;
}

HistoryGraph::Node* HistoryGraph::FindMutable(NodeId id)
{
    return const_cast<Node*>(Find(id));
}

HistoryGraph::NodeId HistoryGraph::PreferredChild(NodeId id) const
{
    const Node* node = Find(id);
    return node ? node->PreferredChild : m_RootPreferredChild;
}

void HistoryGraph::SetPreferredChild(NodeId id, NodeId child)
{
    if (Node* node = FindMutable(id))
        node->PreferredChild = child;
    else
        m_RootPreferredChild = child;
}

void HistoryGraph::RestoreUndone(const std::vector<NodeId>& backwards, std::size_t count)
{
    while (count > 0)
        Find(backwards[--count])->Command->TryRedo();
}

bool HistoryGraph::ExceedsBudget(std::size_t maxCount, std::size_t maxBytes) const
{
    if (maxCount != 0 && m_Nodes.size() > maxCount)
        return true;
    return maxBytes != 0 && m_TotalMemoryBytes > maxBytes && m_Nodes.size() > 1;
}

void HistoryGraph::Trim(std::size_t maxCount, std::size_t maxBytes)
{
    while (ExceedsBudget(maxCount, maxBytes))
    {
        const auto path = GetAncestors();
        FlatSet<NodeId> onPath;
        FlatSet<NodeId> parents;
        for (NodeId id : path)
            onPath.Insert(id);
        for (const Node& node : m_Nodes)
            parents.Insert(node.Parent);
        const auto leaf = std::find_if(m_Nodes.begin(), m_Nodes.end(), [&onPath, &parents](const Node& node)
                                       { return !onPath.Contains(node.Id) && !parents.Contains(node.Id); });
        if (leaf != m_Nodes.end())
        {
            const NodeId parent = leaf->Parent;
            const bool preferred = PreferredChild(parent) == leaf->Id;
            m_TotalMemoryBytes -= leaf->MemoryBytes;
            m_Nodes.erase(leaf);
            if (preferred)
                SetPreferredChild(parent, NewestChild(parent));
            continue;
        }
        assert(path.size() > 1 && "ExceedsBudget guarantees at least two revisions when no off-path leaf remains");
        const NodeId newRoot = path.front();
        const Node* rootNode = Find(newRoot);
        m_RootPreferredChild = PreferredChild(newRoot);
        m_Root = newRoot;
        m_TotalMemoryBytes -= rootNode->MemoryBytes;
        std::erase_if(m_Nodes, [newRoot](const Node& node) { return node.Id == newRoot; });
    }
}

HistoryGraph::NodeId HistoryGraph::NewestChild(NodeId parent) const
{
    for (auto node = m_Nodes.rbegin(); node != m_Nodes.rend(); ++node)
        if (node->Parent == parent)
            return node->Id;
    return 0;
}

} // namespace GameEngine::Editor
