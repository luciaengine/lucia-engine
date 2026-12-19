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

bool CollectInputs(const Graph::Model& graph, const std::string& selectedOutput, FlatMap<std::string, Inputs>& inputs)
{
    for (const auto& link : graph.Links)
    {
        if (!selectedOutput.empty() && link.TargetNodeId != selectedOutput)
            continue;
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

std::vector<std::string> ImageTakes(const Graph::Node& node)
{
    std::vector<std::string> takes;
    if (node.TypeId != kGenerate)
        return takes;

    if (const auto it = node.Parameters.find(kTakes); it != node.Parameters.end())
    {
        if (const auto* history = it->second.TryList())
        {
            for (const auto& take : *history)
            {
                if (const auto* file = take.TryString(); file && !file->empty())
                    takes.push_back(*file);
            }
        }
    }
    const auto current = Parameter(node, kResult);
    if (!current.empty())
        takes.push_back(current);
    return takes;
}

void RecordImageTake(Graph::Node& node, const std::string& file)
{
    const auto previous = Parameter(node, kResult);
    if (file.empty() || file == previous)
        return;
    if (!previous.empty())
        node.Parameters[kTakes].AsList().emplace_back(previous);
    node.Parameters[kResult] = file;
}

CanvasRun PlanRun(const Graph::Model& graph, const std::string& selectedOutput)
{
    FlatMap<std::string, Inputs> inputs;
    if (graph.KindId != kGraphKind || !CollectInputs(graph, selectedOutput, inputs))
        return {{}, "Check the prompt and reference connections. Each input accepts one wire."};

    std::vector<ImageTask> pending;
    for (const auto& node : graph.Nodes)
    {
        if (node.TypeId != kGenerate || (!selectedOutput.empty() && node.Id != selectedOutput))
            continue;

        const auto& sources = inputs.GetOrInsert(node.Id);
        ImageTask task;
        task.NodeId = node.Id;
        if (sources.Prompt)
            task.Prompt = Parameter(*sources.Prompt, kText);
        if (TrimWhitespaceView(task.Prompt).empty())
            return {{}, selectedOutput.empty() ? "Connect a prompt with text to every Generate Image task." :
                                                  "Connect a prompt with text to the selected image task."};

        task.AspectRatio = Parameter(node, kRatio);
        if (task.AspectRatio.empty())
            task.AspectRatio = kDefaultRatio;
        if (sources.Image && sources.Image->TypeId == kGenerate)
        {
            if (selectedOutput.empty())
                task.UpstreamImageId = sources.Image->Id;
            else
            {
                task.Reference = PathFromUtf8(Parameter(*sources.Image, kResult));
                if (task.Reference.empty())
                    return {{}, "Run the upstream image task first, then rerun the selected output."};
            }
        }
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
        return {{}, selectedOutput.empty() ? "Add a Generate Image task to run the workflow." :
                                             "Select a Generate Image task to rerun it."};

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
