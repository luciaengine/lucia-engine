#pragma once

#include "Graph/GraphModel.h"
#include "Mathematics/Vector2.h"

#include <array>
#include <functional>
#include <utility>
#include <filesystem>
#include <string>
#include <vector>

namespace GameEngine::Editor::LucAi
{
inline constexpr char kGraphKind[] = "lucai_canvas";
inline constexpr char kPrompt[] = "Prompt";
inline constexpr char kReference[] = "ReferenceImage";
inline constexpr char kGenerate[] = "GenerateImage";
inline constexpr char kGenerateVideo[] = "GenerateVideo";
inline constexpr char kGenerate3D[] = "Generate3D";
inline constexpr char kPromptPort[] = "prompt";
inline constexpr char kReferencePort[] = "reference";
inline constexpr char kImagePort[] = "image";
inline constexpr char kVideoPort[] = "video";
inline constexpr char kModelPort[] = "model";
inline constexpr char kText[] = "text";
inline constexpr char kTextHeight[] = "textHeight";
inline constexpr float kDefaultTextHeight = 88.0f;
inline constexpr float kMinTextHeight = 48.0f;
inline constexpr float kMaxTextHeight = 4096.0f;
inline constexpr char kFile[] = "file";
inline constexpr char kReferenceVersion[] = "referenceVersion";
inline constexpr char kRatio[] = "ratio";
inline constexpr char kResult[] = "result";
inline constexpr char kActiveTake[] = "activeTake";
inline constexpr char kNote[] = "note";
inline constexpr char kAsset[] = "asset";
inline constexpr char kFrame[] = "frame";
inline constexpr char kFrames[] = "frames";
inline constexpr char kAutoUpscale[] = "autoUpscale";
inline constexpr char kTakes[] = "takes";
inline constexpr char kDefaultRatio[] = "1:1";

inline constexpr char kImageBackend[] = "imageBackend";
inline constexpr char kCloudImageBackend[] = "Gemini Cloud";
inline constexpr char kLocalImageBackend[] = "Qwen Image Local";
inline constexpr char kOhMyGameImageBackend[] = "OhMyGame";
inline constexpr char kImageResolution[] = "imageResolution";
inline constexpr std::array<std::string_view, 4> kImageResolutions{"Standard", "Compact", "Large", "2K"};
inline constexpr char kImageSteps[] = "imageSteps";
inline constexpr int kDefaultLocalImageSteps = 20;
inline constexpr char kImageLoraPath[] = "loraPath";
inline constexpr char kImageLoraScale[] = "loraScale";
inline constexpr std::array<std::string_view, 8> kImageLoraScales{"0.2", "0.4", "0.6", "0.8", "1.0", "1.2", "1.4", "1.6"};

inline constexpr char kVideoBackend[] = "videoBackend";
inline constexpr char kCloudVideoBackend[] = "MiniMax H3 Cloud";
inline constexpr char kLocalVideoBackend[] = "MiniMax H3 Local";
inline constexpr char kOhMyGameVideoBackend[] = "OhMyGame";
inline constexpr char kModelBackend[] = "modelBackend";
inline constexpr char kDefaultModelBackend[] = "Configured 3D Provider";
inline constexpr char kOhMyGameModelBackend[] = "OhMyGame";
inline constexpr char kVideoResolution[] = "resolution";
inline constexpr char kVideoDuration[] = "duration";
inline constexpr char kDefaultVideoRatio[] = "16:9";
inline constexpr char kModelTopology[] = "modelTopology";
inline constexpr char kModelRigging[] = "modelRigging";
inline constexpr char kModelAnimation[] = "modelAnimation";
inline constexpr char kModelFormat[] = "modelFormat";
inline constexpr std::array<std::string_view, 2> kModelTopologies{"Standard", "Low-Poly"};
inline constexpr std::array<std::string_view, 2> kModelRiggings{"None", "Auto-Rig"};
inline constexpr std::array<std::string_view, 5> kModelAnimations{"None", "Idle", "Walk", "Run", "Jump"};
inline constexpr std::array<std::string_view, 2> kModelFormats{"GLB", "FBX"};
inline constexpr std::array<std::string_view, 6> kVideoRatios{
    kDefaultVideoRatio, "21:9", "4:3", "1:1", "3:4", "9:16"};
inline constexpr std::array<std::string_view, 3> kVideoResolutions{"768P", "480P", "2K"};
inline constexpr int kMinVideoDuration = 4;
inline constexpr int kDefaultVideoDuration = 5;
inline constexpr int kMaxVideoDuration = 15;

struct UpscalePreset
{
    const char* Label;
    const char* Model;
    int Scale;
};

inline constexpr std::array<UpscalePreset, 5> kUpscalers{{
    {"Lanczos 2×", "", 2},
    {"AnimeVideo v3 2×", "realesr-animevideov3", 2},
    {"AnimeVideo v3 3×", "realesr-animevideov3", 3},
    {"AnimeVideo v3 4×", "realesr-animevideov3", 4},
    {"Real-ESRGAN Anime 4×", "realesrgan-x4plus-anime", 4},
}};

struct GenerationTask
{
    std::string NodeId;
    std::string Prompt;
    std::filesystem::path Reference;
    std::string UpstreamImageId;
    std::string AspectRatio;
    bool Video = false;
    bool LocalVideo = false;
    bool LocalImage = false;
    bool OhMyGame = false;
    bool Model = false;
    std::string LoraPath;
    float LoraScale = 1.0f;
    std::string TaskName;
    std::string ModelTopology;
    std::string ModelRigging;
    std::string ModelAnimation;
    std::string ModelFormat;
    std::string Resolution;
    int Duration = kDefaultVideoDuration;
    bool Upscale = false;
    UpscalePreset Upscaler{"", "", 0};
    std::string OriginalTake;
    int Steps = 30;
    bool Silent = false;
};

struct CanvasRun
{
    std::vector<GenerationTask> Tasks;
    std::string Error;
};

struct LocalImageSize
{
    int Width;
    int Height;
};

struct LocalVideoFraming
{
    int CanvasWidth;
    int CanvasHeight;
    int ContentWidth;
    int ContentHeight;
    int Left;
    int Top;
    int Frames;
};

inline constexpr char kVideoSteps[] = "steps";
inline constexpr int kMaxLocalSteps = 100;
inline constexpr char kBoardLayout[] = "boardLayout";
using NodeMeasure = std::function<Mathematics::Vector2(const Graph::Node&)>;
void ArrangeBoard(Graph::Model& graph, const std::string& mode, const NodeMeasure& measure);

LocalImageSize PlanLocalImageSize(std::string_view aspectRatio, std::string_view resolution = {});
int ImageSteps(const Graph::Node& node);
float ImageLoraScale(const Graph::Node& node);
int VideoSteps(const Graph::Node& node);
int LocalDurationLimit(const GenerationTask& task, int sourceWidth = 0, int sourceHeight = 0);

/// Choose a local model canvas and the undistorted region inside it.
LocalVideoFraming PlanLocalVideoFraming(const GenerationTask& task, int sourceWidth = 0, int sourceHeight = 0);

float VideoPreviewAspect(const Graph::Node& node);
bool IsGenerator(const Graph::Node& node);
int VideoDuration(const Graph::Node& node);
std::string Parameter(const Graph::Node& node, std::string_view key);
float TextAreaHeight(const Graph::Node& node);
std::string OutputParameter(const Graph::Node& node);
/// Historical takes in chronological order, followed by the current result.
std::vector<std::string> OutputTakes(const Graph::Node& node);
void RecordOutputTake(Graph::Node& node, const std::string& file, const std::string& original = {});
struct UpscaleComparison
{
    std::string Before;
    std::string After;
    bool operator==(const UpscaleComparison&) const = default;
};
UpscaleComparison ComparedTakes(const Graph::Node& node, const std::vector<std::string>& takes);
/// A selected run uses its upstream node’s saved result as a reference.
bool TakeChecked(const Graph::Node& node, const std::string& file);
void ToggleTakeCheck(Graph::Node& node, const std::string& file);
std::vector<std::string> CheckedGroupTakes(const Graph::Model& graph, const std::string& frame);
CanvasRun PlanGroupVideos(const Graph::Model& graph, const std::string& frame);
CanvasRun PlanRun(const Graph::Model& graph, const std::string& selectedOutput = {});
} // namespace GameEngine::Editor::LucAi
