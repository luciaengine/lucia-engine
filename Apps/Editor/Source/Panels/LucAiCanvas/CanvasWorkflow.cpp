#include "CanvasWorkflow.h"

#include "Types/FlatMap.h"
#include "Types/PathUtils.h"
#include "Types/StringUtils.h"

#include <algorithm>
#include <utility>

namespace GameEngine::Editor::LucAi
{
namespace
{
struct Inputs
{
    const Graph::Node* Prompt = nullptr;
    const Graph::Node* Image = nullptr;
};

bool CollectInputs(const Graph::Model& graph, FlatMap<std::string, Inputs>& inputs)
{
    for (const auto& link : graph.Links)
    {
        const auto* source = graph.FindNode(link.SourceNodeId);
        const auto* target = graph.FindNode(link.TargetNodeId);
        if (!source || !target || target->TypeId != kGenerate || source == target)
            return false;

        auto& entry = inputs.GetOrInsert(target->Id);
        if (link.TargetPortId == kPromptPort && link.SourcePortId == kPromptPort &&
            source->TypeId == kPrompt && !entry.Prompt)
            entry.Prompt = source;
        else if (link.TargetPortId == kReferencePort && link.SourcePortId == kImagePort &&
                 (source->TypeId == kReference || source->TypeId == kGenerate) && !entry.Image)
            entry.Image = source;
        else
            return false;
    }
    return true;
}
} // namespace

std::string Parameter(const Graph::Node& node, std::string_view key)
{
    const auto value = node.Parameters.find(key);
    if (value != node.Parameters.end() && value->second.IsString())
        return value->second.ToString();
    return {};
}

std::string ImageParameter(const Graph::Node& node)
{
    if (node.TypeId == kReference)
        return Parameter(node, kFile);
    if (node.TypeId == kGenerate)
        return Parameter(node, kResult);
    return {};
}

CanvasRun PlanRun(const Graph::Model& graph)
{
    FlatMap<std::string, Inputs> inputs;
    if (graph.KindId != kGraphKind || !CollectInputs(graph, inputs))
        return {{}, "Check the prompt and reference connections. Each input accepts one wire."};

    std::vector<ImageTask> pending;
    for (const auto& node : graph.Nodes)
    {
        if (node.TypeId != kGenerate)
            continue;

        const auto& sources = inputs.GetOrInsert(node.Id);
        ImageTask task;
        task.NodeId = node.Id;
        if (sources.Prompt)
            task.Prompt = Parameter(*sources.Prompt, kText);
        if (TrimWhitespaceView(task.Prompt).empty())
            return {{}, "Connect a prompt with text to every Generate Image task."};

        task.AspectRatio = Parameter(node, kRatio);
        if (task.AspectRatio.empty())
            task.AspectRatio = kDefaultRatio;
        if (sources.Image && sources.Image->TypeId == kGenerate)
            task.UpstreamImageId = sources.Image->Id;
        if (sources.Image && sources.Image->TypeId == kReference)
        {
            task.Reference = PathFromUtf8(Parameter(*sources.Image, kFile));
            if (task.Reference.empty())
                return {{}, "Choose a project image for each connected Reference Image task."};
        }
        pending.push_back(std::move(task));
    }

    CanvasRun run;
    if (pending.empty())
        return {{}, "Add a Generate Image task to run the workflow."};

    while (!pending.empty())
    {
        const auto ready = std::ranges::find_if(pending, [&run](const ImageTask& task) {
            return task.UpstreamImageId.empty() ||
                std::ranges::any_of(run.Tasks, [&task](const ImageTask& predecessor) {
                    return task.UpstreamImageId == predecessor.NodeId;
                });
        });
        if (ready == pending.end())
            return {{}, "Break the loop between Generate Image tasks before running."};
        run.Tasks.push_back(std::move(*ready));
        pending.erase(ready);
    }
    return run;
}
} // namespace GameEngine::Editor::LucAi
