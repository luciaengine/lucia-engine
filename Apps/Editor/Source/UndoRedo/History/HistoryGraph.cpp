#include "UndoRedo/History/HistoryGraph.h"

#include <algorithm>
#include <cassert>
#include <queue>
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

void HistoryGraph::Trim(std::size_t maxCount, std::size_t maxBytes)
{
    size_t remaining = m_Nodes.size();
    const auto overBudget = [&] {
        return remaining > 1 && ((maxCount && remaining > maxCount) ||
                                 (maxBytes && m_TotalMemoryBytes > maxBytes));
    };
    if (!overBudget())
        return;

    const size_t rootSlot = remaining;
    struct Slot
    {
        size_t Parent = 0;
        size_t Children = 0;
        NodeId NewestChild = 0;
        bool OnPath = false;
        bool Removed = false;
    };
    std::vector<Slot> slots(remaining + 1);
    for (size_t i = 0; i < remaining; ++i)
    {
        const Node& node = m_Nodes[i];
        const size_t parent = node.Parent == m_Root ? rootSlot :
            static_cast<size_t>(Find(node.Parent) - m_Nodes.data());
        slots[i].Parent = parent;
        ++slots[parent].Children;
    }
    const size_t current = static_cast<size_t>(Find(m_Current) - m_Nodes.data());
    for (size_t i = current; i != rootSlot; i = slots[i].Parent)
        slots[i].OnPath = true;

    std::priority_queue<size_t, std::vector<size_t>, std::greater<>> leaves;
    for (size_t i = 0; i < remaining; ++i)
        if (!slots[i].OnPath && !slots[i].Children)
            leaves.push(i);

    size_t nextAncestor = 0;
    size_t newRootSlot = rootSlot;
    while (overBudget())
    {
        size_t index;
        if (!leaves.empty())
        {
            index = leaves.top();
            leaves.pop();
            const size_t parent = slots[index].Parent;
            if (--slots[parent].Children == 0 && parent != rootSlot && !slots[parent].OnPath)
                leaves.push(parent);
        }
        else
        {
            while (!slots[nextAncestor].OnPath)
                ++nextAncestor;
            index = nextAncestor++;
            newRootSlot = index;
        }
        slots[index].Removed = true;
        m_TotalMemoryBytes -= m_Nodes[index].MemoryBytes;
        --remaining;
    }

    for (size_t i = 0; i < m_Nodes.size(); ++i)
        if (!slots[i].Removed)
            slots[slots[i].Parent].NewestChild = m_Nodes[i].Id;

    if (newRootSlot != rootSlot)
    {
        m_Root = m_Nodes[newRootSlot].Id;
        m_RootPreferredChild = m_Nodes[newRootSlot].PreferredChild;
    }
    const auto repairPreferred = [&](NodeId& preferred, size_t index) {
        const Node* child = Find(preferred);
        if (child && slots[static_cast<size_t>(child - m_Nodes.data())].Removed)
            preferred = slots[index].NewestChild;
    };
    repairPreferred(m_RootPreferredChild, newRootSlot);
    for (size_t i = 0; i < m_Nodes.size(); ++i)
        if (!slots[i].Removed)
            repairPreferred(m_Nodes[i].PreferredChild, i);

    size_t write = 0;
    for (size_t read = 0; read < m_Nodes.size(); ++read)
    {
        if (slots[read].Removed)
            continue;
        if (write != read)
            m_Nodes[write] = std::move(m_Nodes[read]);
        ++write;
    }
    m_Nodes.resize(write);
}

} // namespace GameEngine::Editor
