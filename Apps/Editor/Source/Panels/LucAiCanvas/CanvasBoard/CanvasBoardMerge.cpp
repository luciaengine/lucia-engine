#include "CanvasBoardMerge.h"

#include "Panels/LucAiCanvas/CanvasWorkflow/CanvasWorkflow.h"
#include "Types/FlatSet.h"

#include <algorithm>
#include <iterator>
#include <optional>
#include <string_view>
#include <nlohmann/json.hpp>

namespace GameEngine::Editor::LucAi
{
namespace
{
using Json = nlohmann::json;
using MaybeValue = std::optional<Json>;

MaybeValue Find(const Json& object, const std::string& key)
{
    const auto value = object.find(key);
    return value == object.end() ? MaybeValue{} : MaybeValue(*value);
}

Json Merge(const Json& base, const Json& local, const Json& remote, bool& conflict, bool records = false)
{
    auto merged = remote;
    FlatSet<std::string> keys;
    for (const auto& entry : base.items())
        keys.Insert(entry.key());
    for (const auto& entry : local.items())
        keys.Insert(entry.key());

    for (const auto& key : keys)
    {
        const auto before = Find(base, key);
        const auto mine = Find(local, key);
        if (mine == before)
            continue;
        const auto theirs = Find(remote, key);
        if (theirs != before)
        {
            if (mine == theirs)
                continue;
            if (mine && theirs && mine->is_object() && theirs->is_object() &&
                (!before || before->is_object()))
                merged[key] = Merge(before.value_or(Json::object()), *mine, *theirs, conflict);
            else if (!records && !mine && before && before->is_object() && theirs && theirs->is_object())
            {
                auto remaining = Merge(*before, Json::object(), *theirs, conflict);
                if (remaining.empty())
                    merged.erase(key);
                else
                    merged[key] = std::move(remaining);
            }
            else if (!records && !theirs && before && before->is_object() && mine && mine->is_object())
            {
                auto remaining = Merge(*before, *mine, Json::object(), conflict);
                if (remaining.empty())
                    merged.erase(key);
                else
                    merged[key] = std::move(remaining);
            }
            else
                conflict = true;
        }
        else if (mine)
            merged[key] = *mine;
        else
            merged.erase(key);
    }
    return merged;
}

Json Indexed(const Json& items)
{
    Json result = Json::object();
    for (const auto& item : items)
        result[item.at("id").get_ref<const std::string&>()] = item;
    return result;
}

Json MergeRecords(const Json& base, const Json& local, const Json& remote, bool& conflict)
{
    auto indexed = Merge(Indexed(base), Indexed(local), Indexed(remote), conflict, true);
    Json ordered = Json::array();
    const auto append = [&indexed, &ordered](const Json& order) {
        for (const auto& item : order)
        {
            const auto id = item.at("id").get_ref<const std::string&>();
            const auto value = indexed.find(id);
            if (value != indexed.end())
            {
                ordered.push_back(std::move(*value));
                indexed.erase(value);
            }
        }
    };
    append(remote);
    append(local);
    return ordered;
}
void MergeOutputHistories(const Graph::Model& base, Graph::Model& local, Graph::Model& remote)
{
    const auto contains = [](const std::vector<std::string>& takes, const std::string& take) {
        return std::ranges::find(takes, take) != takes.end();
    };
    for (auto& localNode : local.Nodes)
    {
        if (!IsGenerator(localNode))
            continue;
        const auto* baseNode = base.FindNode(localNode.Id);
        auto* remoteNode = remote.FindNode(localNode.Id);
        if (!baseNode || !remoteNode || baseNode->TypeId != localNode.TypeId ||
            remoteNode->TypeId != localNode.TypeId)
            continue;

        const auto before = OutputTakes(*baseNode);
        const auto mine = OutputTakes(localNode);
        const auto theirs = OutputTakes(*remoteNode);
        if (mine == before || theirs == before || mine == theirs)
            continue;

        // A take present in the base is removed when either edit removes it.
        auto merged = theirs;
        std::erase_if(merged, [&before, &mine, &contains](const std::string& take) {
            return contains(before, take) && !contains(mine, take);
        });
        // Keep the published take current while retaining new local alternatives.
        auto insertAt = merged.empty() ? merged.end() : std::prev(merged.end());
        for (const auto& take : mine)
        {
            if (!contains(before, take) && !contains(merged, take))
                insertAt = std::next(merged.insert(insertAt, take));
        }

        for (auto* node : {&localNode, remoteNode})
        {
            node->Parameters.erase(kTakes);
            node->Parameters.erase(kResult);
            if (!merged.empty())
            {
                if (merged.size() > 1)
                {
                    auto& history = node->Parameters[kTakes].AsList();
                    for (auto take = merged.begin(); take != std::prev(merged.end()); ++take)
                        history.emplace_back(*take);
                }
                node->Parameters[kResult] = merged.back();
            }
            if (!contains(merged, Parameter(*node, kActiveTake)))
                node->Parameters.erase(kActiveTake);
        }
    }
}
} // namespace

bool IsValidSharedBoard(const Graph::Model& graph)
{
    if (graph.KindId != kGraphKind || !graph.Validate())
        return false;
    FlatSet<std::string> ids;
    for (const auto& node : graph.Nodes)
    {
        if (node.Id.empty() || !ids.Insert(node.Id) ||
            !(IsGenerator(node) || node.TypeId == kPrompt || node.TypeId == kReference ||
              node.TypeId == kAsset || node.TypeId == kNote))
            return false;
    }
    ids.Clear();
    FlatSet<std::pair<std::string, std::string>> inputs;
    for (const auto& edge : graph.Links)
    {
        const auto* source = graph.FindNode(edge.SourceNodeId);
        const auto* target = graph.FindNode(edge.TargetNodeId);
        if (!ids.Insert(edge.Id) || !inputs.Insert({edge.TargetNodeId, edge.TargetPortId}) ||
            !source || !target || !IsGenerator(*target) || source == target)
            return false;
        const bool prompt = edge.TargetPortId == kPromptPort && edge.SourcePortId == kPromptPort && source->TypeId == kPrompt;
        const bool image = edge.TargetPortId == kReferencePort && edge.SourcePortId == kImagePort &&
                           (source->TypeId == kReference || source->TypeId == kGenerate);
        if (!prompt && !image)
            return false;
    }
    return true;
}

Graph::Model MergeBoardChanges(const Graph::Model& base, const Graph::Model& local,
                              const Graph::Model& remote, bool& conflict)
{
    Json before = Json::parse(Graph::ToJson(base));
    auto localBoard = local;
    auto remoteBoard = remote;
    MergeOutputHistories(base, localBoard, remoteBoard);
    Json mine = Json::parse(Graph::ToJson(localBoard));
    Json theirs = Json::parse(Graph::ToJson(remoteBoard));
    auto nodes = MergeRecords(before.at("nodes"), mine.at("nodes"), theirs.at("nodes"), conflict);
    auto links = MergeRecords(before.at("links"), mine.at("links"), theirs.at("links"), conflict);
    for (auto* snapshot : {&before, &mine, &theirs})
    {
        snapshot->erase("nodes");
        snapshot->erase("links");
        snapshot->erase("viewport");
    }
    auto merged = Merge(before, mine, theirs, conflict);
    merged["nodes"] = std::move(nodes);
    merged["links"] = std::move(links);
    Graph::Model result;
    if (!Graph::FromJson(merged.dump(), result) || !IsValidSharedBoard(result))
    {
        conflict = true;
        return remote;
    }
    result.Viewport = local.Viewport;
    return result;
}
} // namespace GameEngine::Editor::LucAi
