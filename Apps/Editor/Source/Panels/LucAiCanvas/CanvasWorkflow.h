#pragma once

#include "Graph/GraphModel.h"

#include <filesystem>
#include <string>
#include <vector>

namespace GameEngine::Editor::LucAi
{
inline constexpr char kGraphKind[] = "lucai_canvas";
inline constexpr char kPrompt[] = "Prompt";
inline constexpr char kReference[] = "ReferenceImage";
inline constexpr char kGenerate[] = "GenerateImage";
inline constexpr char kPromptPort[] = "prompt";
inline constexpr char kReferencePort[] = "reference";
inline constexpr char kImagePort[] = "image";
inline constexpr char kText[] = "text";
inline constexpr char kFile[] = "file";
inline constexpr char kRatio[] = "ratio";
inline constexpr char kResult[] = "result";
inline constexpr char kTakes[] = "takes";
inline constexpr char kDefaultRatio[] = "1:1";

struct ImageTask
{
    std::string NodeId;
    std::string Prompt;
    std::filesystem::path Reference;
    std::string UpstreamImageId;
    std::string AspectRatio;
};

struct CanvasRun
{
    std::vector<ImageTask> Tasks;
    std::string Error;
};

std::string Parameter(const Graph::Node& node, std::string_view key);
std::string ImageParameter(const Graph::Node& node);
/// Historical takes in chronological order, followed by the current result.
std::vector<std::string> ImageTakes(const Graph::Node& node);
void RecordImageTake(Graph::Node& node, const std::string& file);
/// A selected run uses its upstream node’s saved result as a reference.
CanvasRun PlanRun(const Graph::Model& graph, const std::string& selectedOutput = {});
} // namespace GameEngine::Editor::LucAi
