#include "CanvasWorkflow.h"
#include "Graph/GraphNode/GraphNodeMetrics.h"
#include "Mathematics/Vector3.h"

#include "Panels/LucAiCanvas/Generation/CanvasImageGenerator.h"

#include "Types/FlatMap.h"
#include "Types/ParseNumber.h"
#include "Types/PathUtils.h"
#include "Types/StringUtils.h"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <utility>

namespace GameEngine::Editor::LucAi
{
namespace
{
struct VideoPreset
{
    std::string_view Ratio;
    int RatioWidth;
    int RatioHeight;
    int Width480;
    int Height480;
    int Width768;
    int Height768;
};

constexpr std::array<VideoPreset, 6> kLocalVideoPresets{{
    {"16:9", 16, 9, 832, 480, 1344, 768}, {"21:9", 21, 9, 1120, 480, 1344, 576},
    {"4:3", 4, 3, 640, 480, 1024, 768}, {"1:1", 1, 1, 480, 480, 768, 768},
    {"3:4", 3, 4, 480, 640, 768, 1024}, {"9:16", 9, 16, 480, 832, 768, 1344}}};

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
        if (!source || !target || !IsGenerator(*target) || source == target)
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

void ArrangeFrames(Graph::Model& graph, bool restoring)
{
    auto& data = graph.Extensions;
    const auto entry = data.find(kFrames);
    const auto* frames = entry == data.end() ? nullptr : entry->second.TryObject();
    if (!frames || (restoring && !data.contains(kBoardLayout)))
        return;

    // Arranged rows can be much wider than the original frame. Restore the
    // Custom rectangle together with the nodes, including an empty frame.
    for (const auto& [id, name] : *frames)
    {
        const auto origin = "frameOrigin:" + id;
        const auto custom = "customFrameBounds:" + id;
        const std::array keys{origin, "frameWidth:" + id, "frameHeight:" + id};
        const bool occupied = std::ranges::any_of(graph.Nodes, [&id](const Graph::Node& node) {
            return Parameter(node, kFrame) == id;
        });
        if (restoring && data.contains(custom))
        {
            auto saved = std::move(data[custom]);
            data.erase(custom);
            auto& bounds = saved.AsObject();
            if (!occupied && !bounds.contains(origin))
                continue;
            for (const auto& key : keys)
            {
                if (bounds.contains(key))
                    data[key] = std::move(bounds[key]);
                else
                    data.erase(key);
            }
            continue;
        }
        if (!restoring && !data.contains(kBoardLayout))
        {
            auto& bounds = data[custom].AsObject();
            for (const auto& key : keys)
                if (data.contains(key))
                    bounds[key] = data[key];
        }
        if (occupied)
            data.erase(origin);
    }
}
} // namespace

std::string Parameter(const Graph::Node& node, std::string_view key)
{
    const auto value = node.Parameters.find(key);
    if (value != node.Parameters.end() && value->second.IsString())
        return value->second.ToString();
    return {};
}

LocalVideoFraming PlanLocalVideoFraming(const GenerationTask& task, int sourceWidth, int sourceHeight)
{
    auto preset = std::ranges::find(kLocalVideoPresets, task.AspectRatio, &VideoPreset::Ratio);
    if (preset == kLocalVideoPresets.end())
        preset = kLocalVideoPresets.begin();
    if (sourceWidth > 0 && sourceHeight > 0)
    {
        const double ratio = static_cast<double>(sourceWidth) / sourceHeight;
        preset = std::ranges::min_element(kLocalVideoPresets, {}, [ratio](const VideoPreset& candidate) {
            return std::abs(std::log((static_cast<double>(candidate.RatioWidth) / candidate.RatioHeight) / ratio));
        });
    }
    else
    {
        sourceWidth = preset->RatioWidth;
        sourceHeight = preset->RatioHeight;
    }
    const bool low = task.Resolution == "480P";
    int width = low ? preset->Width480 : preset->Width768;
    int height = low ? preset->Height480 : preset->Height768;
    // MLX Serve sends one RGB response, including all frames on the H3 temporal grid.
    constexpr int pixelBudget = 768 * 1024 * 1024 / 3;
    const int frames = 5 + ((std::clamp(task.Duration, 4, 48) * 24 - 5 + 16) / 17) * 17;
    if (task.Resolution == "Max")
    {
        const double ratio = static_cast<double>(preset->RatioWidth) / preset->RatioHeight;
        const int tiles = pixelBudget / frames / (32 * 32);
        const int rows = std::max(1, static_cast<int>(std::round(std::sqrt(tiles / ratio))));
        const int columns = std::max(1, static_cast<int>(std::round(std::sqrt(tiles * ratio))));
        height = 32 * std::min(rows, tiles / columns);
        width = 32 * std::min(columns, tiles / rows);
        if (width * height < (columns * (tiles / columns)) * 1024)
        {
            width = columns * 32;
            height = (tiles / columns) * 32;
        }
    }
    const int divisor = std::gcd(sourceWidth, sourceHeight);
    const int unitWidth = sourceWidth / divisor;
    const int unitHeight = sourceHeight / divisor;

    // H.264 4:2:0 needs even dimensions and chroma-aligned crop offsets.
    const int multiple = std::min(width / unitWidth, height / unitHeight) & ~1;
    const int exactWidth = unitWidth * multiple;
    const int exactHeight = unitHeight * multiple;
    const auto fit = std::min(static_cast<double>(width) / sourceWidth, static_cast<double>(height) / sourceHeight);
    const auto even = [](double pixels) { return std::max(2, static_cast<int>(std::lround(pixels / 2.0)) * 2); };
    const int fittedWidth = std::min(width, even(sourceWidth * fit));
    const int fittedHeight = std::min(height, even(sourceHeight * fit));

    // Round to the nearest even size when an exact ratio costs too much resolution.
    const bool useFitted = exactWidth * exactHeight * 10 < fittedWidth * fittedHeight * 9;
    const int contentWidth = useFitted ? fittedWidth : exactWidth;
    const int contentHeight = useFitted ? fittedHeight : exactHeight;
    return {width, height, contentWidth, contentHeight,
            ((width - contentWidth) / 2) & ~1, ((height - contentHeight) / 2) & ~1, frames};
}

float VideoPreviewAspect(const Graph::Node& node)
{
    const auto ratio = Parameter(node, kRatio);
    const auto it = std::ranges::find(kLocalVideoPresets, ratio, &VideoPreset::Ratio);
    const auto& preset = it == kLocalVideoPresets.end() ? kLocalVideoPresets.front() : *it;
    return static_cast<float>(preset.RatioWidth) / preset.RatioHeight;
}

bool IsGenerator(const Graph::Node& node)
{
    return node.TypeId == kGenerate || node.TypeId == kGenerateVideo || node.TypeId == kGenerate3D;
}

int LocalDurationLimit(const GenerationTask& task, int sourceWidth, int sourceHeight)
{
    auto probe = task;
    if (probe.Resolution == "Max")
        probe.Resolution = "480P";
    const auto canvas = PlanLocalVideoFraming(probe, sourceWidth, sourceHeight);
    const int capacity = (768 * 1024 * 1024 / 3) / (canvas.CanvasWidth * canvas.CanvasHeight);
    const int frames = 5 + ((capacity - 5) / 17) * 17;
    return frames / 24;
}

LocalImageSize PlanLocalImageSize(std::string_view aspectRatio, std::string_view resolution)
{
    constexpr std::array<std::pair<std::string_view, LocalImageSize>, 7> kCompactSizes{{
        {"1:1", {768, 768}}, {"3:2", {864, 576}}, {"2:3", {576, 864}},
        {"4:3", {864, 640}}, {"3:4", {640, 864}}, {"16:9", {960, 544}},
        {"9:16", {544, 960}},
    }};
    constexpr std::array<std::pair<std::string_view, LocalImageSize>, 7> kStandardSizes{{
        {"1:1", {1024, 1024}}, {"3:2", {1152, 768}}, {"2:3", {768, 1152}},
        {"4:3", {1152, 864}}, {"3:4", {864, 1152}}, {"16:9", {1344, 768}},
        {"9:16", {768, 1344}},
    }};
    constexpr std::array<std::pair<std::string_view, LocalImageSize>, 7> kLargeSizes{{
        {"1:1", {1280, 1280}}, {"3:2", {1440, 960}}, {"2:3", {960, 1440}},
        {"4:3", {1440, 1088}}, {"3:4", {1088, 1440}}, {"16:9", {1664, 928}},
        {"9:16", {928, 1664}},
    }};
    constexpr std::array<std::pair<std::string_view, LocalImageSize>, 7> kTwoKSizes{{
        {"1:1", {1536, 1536}}, {"3:2", {1728, 1152}}, {"2:3", {1152, 1728}},
        {"4:3", {1728, 1280}}, {"3:4", {1280, 1728}}, {"16:9", {1920, 1088}},
        {"9:16", {1088, 1920}},
    }};
    const auto* table = &kStandardSizes;
    if (resolution == "Compact")
        table = &kCompactSizes;
    else if (resolution == "Large")
        table = &kLargeSizes;
    else if (resolution == "2K")
        table = &kTwoKSizes;
    const auto it = std::ranges::find(*table, aspectRatio, &std::pair<std::string_view, LocalImageSize>::first);
    return it == table->end() ? (*table)[0].second : it->second;
}

int ImageSteps(const Graph::Node& node)
{
    const auto steps = ParseInt(Parameter(node, kImageSteps));
    return steps && *steps >= 1 && *steps <= kMaxLocalSteps ? static_cast<int>(*steps) : kDefaultLocalImageSteps;
}

float ImageLoraScale(const Graph::Node& node)
{
    float scale = 1.0f;
    if (!ParseStrictDecimalFloat(Parameter(node, kImageLoraScale), scale) ||
        !std::isfinite(scale) || scale < 0.0f || scale > 2.0f)
        return 1.0f;
    return scale;
}

int VideoSteps(const Graph::Node& node)
{
    const auto steps = ParseInt(Parameter(node, kVideoSteps));
    return steps && *steps >= 1 && *steps <= kMaxLocalSteps ? static_cast<int>(*steps) : 30;
}

int VideoDuration(const Graph::Node& node)
{
    const auto value = Parameter(node, kVideoDuration);
    const auto duration = ParseInt(value);
    const int maximum = Parameter(node, kVideoBackend) == kLocalVideoBackend ? 48 : kMaxVideoDuration;
    if (!duration || *duration < kMinVideoDuration || *duration > maximum)
        return kDefaultVideoDuration;
    return static_cast<int>(*duration);
}

float TextAreaHeight(const Graph::Node& node)
{
    const auto parameter = node.Parameters.find(kTextHeight);
    constexpr double defaultHeight = kDefaultTextHeight;
    const double height = parameter == node.Parameters.end() ? defaultHeight : parameter->second.AsFloat(defaultHeight);
    if (!std::isfinite(height))
        return kDefaultTextHeight;
    return static_cast<float>(std::clamp(height, static_cast<double>(kMinTextHeight),
                                        static_cast<double>(kMaxTextHeight)));
}

std::string OutputParameter(const Graph::Node& node)
{
    if (node.TypeId == kReference)
    {
        const auto file = Parameter(node, kFile);
        const auto version = Parameter(node, kReferenceVersion);
        return version.empty() ? file : PathToUtf8(SharedReferenceVersionPath(PathFromUtf8(file), version));
    }
    if (IsGenerator(node))
    {
        const auto active = Parameter(node, kActiveTake);
        return active.empty() ? Parameter(node, kResult) : active;
    }
    return {};
}

std::vector<std::string> OutputTakes(const Graph::Node& node)
{
    std::vector<std::string> takes;
    if (!IsGenerator(node))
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

UpscaleComparison ComparedTakes(const Graph::Node& node, const std::vector<std::string>& takes)
{
    const auto active = OutputParameter(node);
    UpscaleComparison latest;
    for (auto it = takes.rbegin(); it != takes.rend(); ++it)
    {
        const auto source = Parameter(node, "upscaleSource:" + *it);
        if (source.empty() || std::find(takes.begin(), it.base() - 1, source) == it.base() - 1)
            continue;
        if (*it == active || source == active)
            return {source, *it};
        if (latest.After.empty())
            latest = {source, *it};
    }
    return latest;
}

void RecordOutputTake(Graph::Node& node, const std::string& file, const std::string& original)
{
    const auto previous = Parameter(node, kResult);
    if (file.empty() || file == previous)
        return;
    if (!previous.empty())
        node.Parameters[kTakes].AsList().emplace_back(previous);
    if (!original.empty())
        node.Parameters["upscaleSource:" + file] = original;
    node.Parameters[kResult] = file;
    node.Parameters.erase(kActiveTake);
}

void ArrangeBoard(Graph::Model& graph, const std::string& mode, const NodeMeasure& measure)
{
    auto& data = graph.Extensions;
    const bool restoring = mode == "Custom";
    ArrangeFrames(graph, restoring);
    struct Group
    {
        std::string Id;
        std::array<std::vector<Graph::Node*>, 3> Rows;
    };
    std::vector<Group> groups;
    for (auto& node : graph.Nodes)
    {
        const auto x = "customX:" + node.Id;
        const auto y = "customY:" + node.Id;
        if (restoring)
        {
            if (data.contains(x) && data.contains(y))
            {
                node.PositionX = static_cast<float>(data.GetFloat(x));
                node.PositionY = static_cast<float>(data.GetFloat(y));
            }
            data.erase(x);
            data.erase(y);
            continue;
        }
        if (!data.contains(x))
        {
            data[x] = node.PositionX;
            data[y] = node.PositionY;
        }
        const auto id = Parameter(node, kFrame);
        auto group = std::ranges::find(groups, id, &Group::Id);
        if (group == groups.end())
        {
            groups.push_back({id, {}});
            group = groups.end() - 1;
        }
        const bool input = node.TypeId == kPrompt || node.TypeId == kNote;
        group->Rows[input ? 0 : (node.TypeId == kGenerateVideo || node.TypeId == kGenerate3D) ? 2 : 1].push_back(&node);
    }
    if (restoring)
        data.erase(kBoardLayout);
    else
        data[kBoardLayout] = mode;

    const bool strip = mode == "Strip";
    const bool verticalStrip = mode == "Vertical Strip";
    Mathematics::Vector3 stripHeights{};
    if (strip)
    {
        for (const auto& group : groups)
            for (size_t row = 0; row < group.Rows.size(); ++row)
                for (const auto* node : group.Rows[row])
                    stripHeights[row] = std::max(stripHeights[row], measure(*node).y);
    }
    float stripLeft = 32.0f;
    float top = 64.0f;
    auto snapGrid = [](float v) {
        constexpr float g = GraphNodeMetrics::kGridSizeGraph;
        return std::round(v / g) * g;
    };
    if (verticalStrip)
    {
        FlatMap<std::string, std::vector<std::string>> outgoing;
        for (const auto& link : graph.Links)
            outgoing.GetOrInsert(link.SourceNodeId).push_back(link.TargetNodeId);
        auto isLinked = [&outgoing](const std::string& fromId, const std::string& toId) {
            const auto* targets = outgoing.Find(fromId);
            if (!targets)
                return false;
            return std::ranges::find(*targets, toId) != targets->end();
        };
        Mathematics::Vector3 colWidths{};
        for (const auto& group : groups)
            for (size_t col = 0; col < group.Rows.size(); ++col)
                for (const auto* node : group.Rows[col])
                    colWidths[col] = std::max(colWidths[col], measure(*node).x);
        const float colGap = 60.0f;
        const float rowGap = 40.0f;
        const float groupGap = 100.0f;
        const Mathematics::Vector3 colX{
            snapGrid(40.0f),
            snapGrid(40.0f + (colWidths[0] > 0.0f ? colWidths[0] + colGap : 0.0f)),
            snapGrid(40.0f + (colWidths[0] > 0.0f ? colWidths[0] + colGap : 0.0f) +
                     (colWidths[1] > 0.0f ? colWidths[1] + colGap : 0.0f))
        };
        for (auto& group : groups)
        {
            const float groupTop = snapGrid(top);
            float maxBottom = groupTop;
            bool anyPlaced = false;
            for (size_t col = 0; col < group.Rows.size(); ++col)
            {
                auto& nodes = group.Rows[col];
                std::stable_sort(nodes.begin(), nodes.end(), [&data](const auto* a, const auto* b) {
                    return data.GetFloat("customY:" + a->Id) < data.GetFloat("customY:" + b->Id);
                });
            }
            // Pair each prompt horizontally with its downstream image/video outputs on the same row.
            const auto& col0 = group.Rows[0];
            const auto& col1 = group.Rows[1];
            const auto& col2 = group.Rows[2];
            size_t cursor1 = 0;
            size_t cursor2 = 0;
            std::vector<uint8_t> used1(col1.size(), 0);
            std::vector<uint8_t> used2(col2.size(), 0);
            float rowY = groupTop;
            auto placeRow = [&](Graph::Node* n0, Graph::Node* n1, Graph::Node* n2) {
                float rowH = 0.0f;
                const float y = snapGrid(rowY);
                if (n0)
                {
                    n0->PositionX = colX[0];
                    n0->PositionY = y;
                    rowH = std::max(rowH, measure(*n0).y);
                    anyPlaced = true;
                }
                if (n1)
                {
                    n1->PositionX = colX[1];
                    n1->PositionY = y;
                    rowH = std::max(rowH, measure(*n1).y);
                    anyPlaced = true;
                }
                if (n2)
                {
                    n2->PositionX = colX[2];
                    n2->PositionY = y;
                    rowH = std::max(rowH, measure(*n2).y);
                    anyPlaced = true;
                }
                if (rowH > 0.0f)
                {
                    maxBottom = std::max(maxBottom, y + rowH);
                    rowY = snapGrid(y + rowH + rowGap);
                }
            };
            for (Graph::Node* p : col0)
            {
                Graph::Node* match1 = nullptr;
                for (size_t j = 0; j < col1.size(); ++j)
                {
                    if (!used1[j] && isLinked(p->Id, col1[j]->Id))
                    {
                        used1[j] = 1;
                        match1 = col1[j];
                        break;
                    }
                }
                Graph::Node* match2 = nullptr;
                for (size_t k = 0; k < col2.size(); ++k)
                {
                    if (!used2[k] && (isLinked(p->Id, col2[k]->Id) ||
                                      (match1 && isLinked(match1->Id, col2[k]->Id))))
                    {
                        used2[k] = 1;
                        match2 = col2[k];
                        break;
                    }
                }
                if (!match1)
                {
                    while (cursor1 < col1.size() && used1[cursor1])
                        ++cursor1;
                    if (cursor1 < col1.size())
                    {
                        used1[cursor1] = 1;
                        match1 = col1[cursor1++];
                    }
                }
                if (!match2)
                {
                    while (cursor2 < col2.size() && used2[cursor2])
                        ++cursor2;
                    if (cursor2 < col2.size())
                    {
                        used2[cursor2] = 1;
                        match2 = col2[cursor2++];
                    }
                }
                placeRow(p, match1, match2);
            }
            for (size_t j = 0; j < col1.size(); ++j)
            {
                if (used1[j])
                    continue;
                Graph::Node* n1 = col1[j];
                used1[j] = 1;
                Graph::Node* match2 = nullptr;
                for (size_t k = 0; k < col2.size(); ++k)
                {
                    if (!used2[k] && isLinked(n1->Id, col2[k]->Id))
                    {
                        used2[k] = 1;
                        match2 = col2[k];
                        break;
                    }
                }
                placeRow(nullptr, n1, match2);
            }
            for (size_t k = 0; k < col2.size(); ++k)
            {
                if (!used2[k])
                    placeRow(nullptr, nullptr, col2[k]);
            }
            if (anyPlaced)
                top = snapGrid(maxBottom + groupGap);
        }
        return;
    }
    for (auto& group : groups)
    {
        float width = 0;
        Mathematics::Vector3 heights{};
        for (size_t row = 0; row < group.Rows.size(); ++row)
        {
            auto& nodes = group.Rows[row];
            std::stable_sort(nodes.begin(), nodes.end(), [&data](const auto* a, const auto* b) {
                return data.GetFloat("customX:" + a->Id) < data.GetFloat("customX:" + b->Id);
            });
            for (const auto* node : nodes)
            {
                const auto size = measure(*node);
                width = std::max(width, size.x);
                heights[row] = std::max(heights[row], size.y);
            }
        }
        const float start = snapGrid(top);
        float right = stripLeft + static_cast<float>(data.GetFloat("frameWidth:" + group.Id));
        const float stack = heights[0] + heights[1] + 60.0f;
        for (size_t row = 0; row < group.Rows.size(); ++row)
        {
            float left = snapGrid(stripLeft);
            for (auto* node : group.Rows[row])
            {
                node->PositionX = snapGrid(left + (!strip && row == 2 ? width + 80.0f : 0.0f));
                node->PositionY = snapGrid(strip ? top : start + (row == 1 ? heights[0] + 60.0f : 0.0f));
                right = std::max(right, left + width);
                left = snapGrid(left + (strip ? width + 40.0f : 2.0f * width + 160.0f));
            }
            if (strip && stripHeights[row] > 0)
                top = snapGrid(top + stripHeights[row] + 80.0f);
        }
        if (strip)
        {
            stripLeft = snapGrid(right + 100.0f);
            top = start;
            continue;
        }
        top += std::max(stack, heights[2]);
        top = snapGrid(std::max(top, start + static_cast<float>(data.GetFloat("frameHeight:" + group.Id))) + 140.0f);
    }
}

bool TakeChecked(const Graph::Node& node, const std::string& file)
{
    return node.Parameters.GetBool("checked:" + file);
}

void ToggleTakeCheck(Graph::Node& node, const std::string& file)
{
    if (TakeChecked(node, file))
        node.Parameters.erase("checked:" + file);
    else
        node.Parameters["checked:" + file] = true;
}

std::vector<std::string> CheckedGroupTakes(const Graph::Model& graph, const std::string& frame)
{
    std::vector<std::string> files;
    for (const auto& node : graph.Nodes)
    {
        if (frame.empty() || !IsGenerator(node) || node.TypeId == kGenerate3D || Parameter(node, kFrame) != frame)
            continue;
        for (const auto& file : OutputTakes(node))
        {
            if (TakeChecked(node, file) && std::ranges::find(files, file) == files.end())
                files.push_back(file);
        }
    }
    return files;
}

CanvasRun PlanGroupVideos(const Graph::Model& graph, const std::string& frame)
{
    CanvasRun batch;
    for (const auto& node : graph.Nodes)
    {
        if (frame.empty() || node.TypeId != kGenerateVideo || Parameter(node, kFrame) != frame)
            continue;
        auto run = PlanRun(graph, node.Id);
        if (!run.Error.empty())
            return run;
        batch.Tasks.push_back(std::move(run.Tasks.front()));
    }
    if (batch.Tasks.empty())
        batch.Error = "Add a video task to this group first.";
    return batch;
}

CanvasRun PlanRun(const Graph::Model& graph, const std::string& selectedOutput)
{
    FlatMap<std::string, Inputs> inputs;
    if (graph.KindId != kGraphKind || !CollectInputs(graph, selectedOutput, inputs))
        return {{}, "Check the prompt and reference connections. Each input accepts one wire."};

    std::vector<GenerationTask> pending;
    for (const auto& node : graph.Nodes)
    {
        if (!IsGenerator(node) || (!selectedOutput.empty() && node.Id != selectedOutput))
            continue;

        const auto& sources = inputs.GetOrInsert(node.Id);
        GenerationTask task;
        task.NodeId = node.Id;
        task.TaskName = Parameter(node, "title");
        task.Video = node.TypeId == kGenerateVideo;
        task.Model = node.TypeId == kGenerate3D;
        const auto upscale = Parameter(node, kAutoUpscale);
        for (const auto& preset : kUpscalers)
        {
            if (upscale == preset.Label)
                task.Upscaler = preset;
        }
        if (sources.Prompt)
            task.Prompt = Parameter(*sources.Prompt, kText);
        if (task.Model)
        {
            task.OhMyGame = Parameter(node, kModelBackend) == kOhMyGameModelBackend;
            if (TrimWhitespaceView(task.Prompt).empty() && !sources.Image)
                return {{}, selectedOutput.empty() ? "Connect a prompt or a reference image to every 3D generation task." :
                                                      "Connect a prompt or a reference image to the selected 3D generation task."};
            task.ModelTopology = Parameter(node, kModelTopology);
            if (std::ranges::find(kModelTopologies, task.ModelTopology) == kModelTopologies.end())
                task.ModelTopology = kModelTopologies.front();
            task.ModelRigging = Parameter(node, kModelRigging);
            if (std::ranges::find(kModelRiggings, task.ModelRigging) == kModelRiggings.end())
                task.ModelRigging = kModelRiggings.front();
            task.ModelAnimation = Parameter(node, kModelAnimation);
            if (std::ranges::find(kModelAnimations, task.ModelAnimation) == kModelAnimations.end())
                task.ModelAnimation = kModelAnimations.front();
            // Rigged animation requires a skeleton, so automatically enable Auto-Rig.
            if (task.ModelAnimation != "None")
                task.ModelRigging = "Auto-Rig";
            task.ModelFormat = Parameter(node, kModelFormat);
            if (std::ranges::find(kModelFormats, task.ModelFormat) == kModelFormats.end())
                task.ModelFormat = kModelFormats.front();
        }
        else if (TrimWhitespaceView(task.Prompt).empty())
            return {{}, selectedOutput.empty() ? "Connect a prompt with text to every generation task." :
                                                  "Connect a prompt with text to the selected generation task."};

        task.AspectRatio = Parameter(node, kRatio);
        if (task.Video)
        {
            const auto videoBackend = Parameter(node, kVideoBackend);
            task.OhMyGame = videoBackend == kOhMyGameVideoBackend;
            task.LocalVideo = videoBackend == kLocalVideoBackend;
            if (std::ranges::find(kVideoRatios, task.AspectRatio) == kVideoRatios.end())
                task.AspectRatio = kDefaultVideoRatio;
            task.Resolution = Parameter(node, kVideoResolution);
            if (std::ranges::find(kVideoResolutions, task.Resolution) == kVideoResolutions.end() ||
                (task.LocalVideo && task.Resolution == "2K"))
                task.Resolution = kVideoResolutions.front();
            if (task.LocalVideo)
            {
                if (Parameter(node, kVideoResolution) == "Max")
                    task.Resolution = "Max";
                task.Steps = VideoSteps(node);
            }
            task.Duration = VideoDuration(node);
        }
        else if (!task.Model)
        {
            if (task.AspectRatio.empty())
                task.AspectRatio = kDefaultRatio;
            task.Resolution = Parameter(node, kImageResolution);
            if (std::ranges::find(kImageResolutions, task.Resolution) == kImageResolutions.end())
                task.Resolution = kImageResolutions.front();
            const auto imageBackend = Parameter(node, kImageBackend);
            task.OhMyGame = imageBackend == kOhMyGameImageBackend;
            task.LocalImage = imageBackend == kLocalImageBackend;
            if (task.LocalImage)
            {
                task.Steps = ImageSteps(node);
                const auto loraPath = Parameter(node, kImageLoraPath);
                task.LoraPath = std::string(TrimWhitespaceView(loraPath));
                task.LoraScale = ImageLoraScale(node);
            }
        }
        if (sources.Image && sources.Image->TypeId == kGenerate)
        {
            if (selectedOutput.empty())
                task.UpstreamImageId = sources.Image->Id;
            else
            {
                task.Reference = PathFromUtf8(OutputParameter(*sources.Image));
                if (task.Reference.empty())
                    return {{}, "Run the upstream image task first, then rerun the selected output."};
            }
        }
        if (sources.Image && sources.Image->TypeId == kReference)
        {
            task.Reference = PathFromUtf8(OutputParameter(*sources.Image));
            if (task.Reference.empty())
                return {{}, "Choose a project image for each connected Reference Image task."};
        }
        pending.push_back(std::move(task));
    }

    CanvasRun run;
    if (pending.empty())
        return {{}, selectedOutput.empty() ? "Add a Generate Image or Generate Video task to run the workflow." :
                                             "Select a generation task to rerun it."};

    while (!pending.empty())
    {
        const auto ready = std::ranges::find_if(pending, [&run](const GenerationTask& task) {
            return task.UpstreamImageId.empty() ||
                std::ranges::any_of(run.Tasks, [&task](const GenerationTask& predecessor) {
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
