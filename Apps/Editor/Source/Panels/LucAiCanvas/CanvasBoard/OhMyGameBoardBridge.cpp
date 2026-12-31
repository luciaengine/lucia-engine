#include "Panels/LucAiCanvas/CanvasBoard/OhMyGameBoardBridge.h"

#include "Panels/LucAiCanvas/CanvasWorkflow/CanvasWorkflow.h"
#include "Types/FlatMap.h"
#include "Types/FlatSet.h"
#include "Types/PathUtils.h"
#include "Types/StringUtils.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <filesystem>
#include <system_error>

namespace GameEngine::Editor::LucAi
{
namespace
{
using Json = nlohmann::json;

constexpr char kOhMyGameAssetFolder[] = "Assets/AIBoard/OhMyGame";
constexpr std::chrono::milliseconds kBoardCallTimeout = std::chrono::seconds(30);

std::string JsonString(const Json& obj, const char* key)
{
    if (!obj.is_object())
        return {};
    auto it = obj.find(key);
    return (it != obj.end() && it->is_string()) ? it->get<std::string>() : std::string();
}

float JsonFloat(const Json& obj, const char* key, float fallback)
{
    if (!obj.is_object())
        return fallback;
    auto it = obj.find(key);
    return (it != obj.end() && it->is_number()) ? it->get<float>() : fallback;
}

std::string SanitizeFilename(std::string_view raw)
{
    std::string out;
    out.reserve(raw.size());
    for (unsigned char ch : raw)
    {
        if (std::isalnum(ch) || ch == '-' || ch == '_' || ch == '.')
            out.push_back(static_cast<char>(ch));
        else
            out.push_back('_');
    }
    return out.empty() ? std::string("asset") : out;
}

bool IsImageExtension(std::string_view ext)
{
    return ext == ".png" || ext == ".jpg" || ext == ".jpeg" || ext == ".webp" || ext == ".gif" || ext == ".bmp";
}

bool IsInsideAssets(const std::filesystem::path& projectRoot, const std::filesystem::path& candidate)
{
    const std::filesystem::path assetsRoot = projectRoot / "Assets";
    std::error_code ec;
    const auto rel = std::filesystem::relative(candidate, assetsRoot, ec);
    return !ec && !rel.empty() && !rel.generic_string().starts_with("..");
}

std::string MaterializeAsset(const std::filesystem::path& projectRoot,
                             std::string_view assetId,
                             std::string_view relPath)
{
    if (projectRoot.empty() || relPath.empty())
        return {};

    std::error_code ec;
    const std::filesystem::path source = std::filesystem::weakly_canonical(projectRoot / PathFromUtf8(relPath), ec);
    if (ec || !std::filesystem::is_regular_file(source, ec))
        return {};

    const std::filesystem::path rootCanon = std::filesystem::weakly_canonical(projectRoot, ec);
    if (ec)
        return {};
    const auto relToRoot = std::filesystem::relative(source, rootCanon, ec);
    if (ec || relToRoot.generic_string().starts_with(".."))
        return {};

    if (IsInsideAssets(rootCanon, source))
        return relToRoot.generic_string();

    const std::filesystem::path targetDir = rootCanon / kOhMyGameAssetFolder;
    std::filesystem::create_directories(targetDir, ec);
    if (ec)
        return {};

    const std::string ext = source.extension().string();
    const std::string fileName = SanitizeFilename(assetId.empty() ? source.stem().string() : assetId) +
                                 (ext.empty() ? std::string() : ext);
    const std::filesystem::path target = targetDir / fileName;
    std::filesystem::copy_file(source, target, std::filesystem::copy_options::overwrite_existing, ec);
    if (ec)
        return {};

    return (std::filesystem::path(kOhMyGameAssetFolder) / fileName).generic_string();
}

void AddPort(Graph::Node& node, const char* id, Graph::PortDirection direction, const char* dataType, const char* label)
{
    Graph::Port port;
    port.Id = id;
    port.Direction = direction;
    port.DataType = dataType;
    port.DisplayName = label;
    node.Ports.push_back(std::move(port));
}

Graph::Node MakeNode(const std::string& id, const char* typeId, float x, float y)
{
    Graph::Node node;
    node.Id = id;
    node.TypeId = typeId;
    node.PositionX = x;
    node.PositionY = y;

    if (node.TypeId == kPrompt)
    {
        AddPort(node, kPromptPort, Graph::PortDirection::Out, "prompt", "Prompt");
    }
    else if (node.TypeId == kReference)
    {
        AddPort(node, kImagePort, Graph::PortDirection::Out, "image", "Image");
    }
    else if (node.TypeId == kGenerate)
    {
        AddPort(node, kPromptPort, Graph::PortDirection::In, "prompt", "Prompt");
        AddPort(node, kReferencePort, Graph::PortDirection::In, "image", "Reference");
        AddPort(node, kImagePort, Graph::PortDirection::Out, "image", "Image");
        node.Parameters[kRatio] = kDefaultRatio;
        node.Parameters[kImageBackend] = kOhMyGameImageBackend;
    }
    else if (node.TypeId == kGenerateVideo)
    {
        AddPort(node, kPromptPort, Graph::PortDirection::In, "prompt", "Prompt");
        AddPort(node, kReferencePort, Graph::PortDirection::In, "image", "First Frame");
        AddPort(node, kVideoPort, Graph::PortDirection::Out, "video", "Video");
        node.Parameters[kRatio] = kDefaultVideoRatio;
        node.Parameters[kVideoBackend] = kOhMyGameVideoBackend;
        node.Parameters[kVideoResolution] = std::string(kVideoResolutions.front());
        node.Parameters[kVideoDuration] = kDefaultVideoDuration;
    }
    else if (node.TypeId == kGenerate3D)
    {
        AddPort(node, kPromptPort, Graph::PortDirection::In, "prompt", "Prompt");
        AddPort(node, kReferencePort, Graph::PortDirection::In, "image", "Reference");
        AddPort(node, kModelPort, Graph::PortDirection::Out, "model", "Model");
        node.Parameters[kModelBackend] = kOhMyGameModelBackend;
        node.Parameters[kModelTopology] = std::string(kModelTopologies.front());
        node.Parameters[kModelRigging] = std::string(kModelRiggings.front());
        node.Parameters[kModelAnimation] = std::string(kModelAnimations.front());
        node.Parameters[kModelFormat] = std::string(kModelFormats.front());
    }
    return node;
}

bool HasEdge(const Graph::Model& model, const std::string& from, const std::string& to, const std::string& targetPort)
{
    return std::ranges::any_of(model.Links, [&](const Graph::Edge& edge) {
        return edge.SourceNodeId == from && edge.TargetNodeId == to && edge.TargetPortId == targetPort;
    });
}

std::string OutputPortForNode(const Graph::Node& node)
{
    if (node.TypeId == kPrompt)
        return kPromptPort;
    if (node.TypeId == kGenerateVideo)
        return kVideoPort;
    if (node.TypeId == kGenerate3D)
        return kModelPort;
    return kImagePort;
}
} // namespace

OhMyGameBoardSyncResult ImportOhMyGameBoardJson(std::string_view boardDataJson,
                                                 const std::filesystem::path& projectRoot,
                                                 Graph::Model& outBoard)
{
    OhMyGameBoardSyncResult result;
    const Json root = Json::parse(boardDataJson, nullptr, false);
    if (!root.is_object())
    {
        result.Error = "OhMyGame returned invalid board JSON.";
        return result;
    }

    const auto boardIt = root.find("board");
    if (boardIt == root.end() || !boardIt->is_object())
    {
        result.Error = "This project does not have an OhMyGame board yet.";
        return result;
    }

    const Json& board = *boardIt;
    result.BoardId = JsonString(board, "id");
    result.BoardName = JsonString(board, "name");

    FlatMap<std::string, std::string> assetPaths;
    if (auto assetsIt = root.find("assets"); assetsIt != root.end() && assetsIt->is_object())
    {
        for (const auto& [assetId, assetObj] : assetsIt->items())
        {
            if (assetObj.is_object())
            {
                const std::string p = JsonString(assetObj, "path");
                if (!p.empty())
                    assetPaths.InsertOrAssign(assetId, p);
            }
        }
    }

    Graph::Model imported;
    imported.KindId = kGraphKind;
    if (!result.BoardId.empty())
        imported.Extensions["ohmygameBoardId"] = result.BoardId;
    imported.Extensions["ohmygameBoardName"] =
        result.BoardName.empty() ? std::string("OhMyGame Board") : result.BoardName;

    FlatSet<std::string> knownIds;
    FlatMap<std::string, std::string> inlinePrompts;
    FlatMap<std::string, std::string> promptSourceLinks;
    FlatMap<std::string, std::string> refSourceLinks;

    if (auto nodesIt = board.find("nodes"); nodesIt != board.end() && nodesIt->is_array())
    {
        for (const Json& omgNode : *nodesIt)
        {
            if (!omgNode.is_object())
                continue;
            const std::string id = JsonString(omgNode, "id");
            const std::string type = JsonString(omgNode, "type");
            if (id.empty() || type.empty())
                continue;

            float posX = 0.0f;
            float posY = 0.0f;
            if (auto posIt = omgNode.find("position"); posIt != omgNode.end() && posIt->is_object())
            {
                posX = JsonFloat(*posIt, "x", 0.0f);
                posY = JsonFloat(*posIt, "y", 0.0f);
            }

            const Json data = (omgNode.contains("data") && omgNode["data"].is_object())
                                  ? omgNode["data"]
                                  : Json::object();
            const std::string title = JsonString(omgNode, "title");
            const std::string description = JsonString(omgNode, "description");
            const std::string promptText = JsonString(data, "prompt");
            const std::string assetId = JsonString(data, "assetId");
            std::string assetPath;
            if (!assetId.empty())
            {
                if (const std::string* found = assetPaths.Find(assetId))
                    assetPath = MaterializeAsset(projectRoot, assetId, *found);
            }
            if (assetPath.empty())
            {
                const std::string rawPath = JsonString(data, "path");
                if (!rawPath.empty())
                    assetPath = MaterializeAsset(projectRoot, id, rawPath);
            }

            const std::string promptSource = JsonString(data, "promptSource");
            if (!promptSource.empty())
                promptSourceLinks.InsertOrAssign(id, promptSource);
            const std::string source = JsonString(data, "source");
            if (!source.empty())
                refSourceLinks.InsertOrAssign(id, source);

            Graph::Node node;
            if (type == "text" || type == "document")
            {
                node = MakeNode(id, kPrompt, posX, posY);
                std::string text = JsonString(data, "text");
                if (text.empty())
                    text = JsonString(data, "content");
                if (text.empty())
                    text = description;
                if (text.empty())
                    text = title;
                node.Parameters[kText] = text;
                if (!title.empty())
                    node.Parameters["title"] = title;
            }
            else if (type == "image")
            {
                const bool isGenerator = !promptText.empty() || !JsonString(data, "model").empty() || !promptSource.empty();
                if (isGenerator)
                {
                    node = MakeNode(id, kGenerate, posX, posY);
                    if (!assetPath.empty())
                        node.Parameters[kResult] = assetPath;
                    const std::string aspect = JsonString(data, "aspectRatio");
                    if (!aspect.empty())
                        node.Parameters[kRatio] = aspect;
                    if (!promptText.empty())
                        inlinePrompts.InsertOrAssign(id, promptText);
                }
                else
                {
                    node = MakeNode(id, kReference, posX, posY);
                    if (!assetPath.empty())
                        node.Parameters[kFile] = assetPath;
                }
                if (!title.empty())
                    node.Parameters["title"] = title;
            }
            else if (type == "video")
            {
                node = MakeNode(id, kGenerateVideo, posX, posY);
                if (!assetPath.empty())
                    node.Parameters[kResult] = assetPath;
                const std::string aspect = JsonString(data, "aspectRatio");
                if (!aspect.empty())
                    node.Parameters[kRatio] = aspect;
                if (!promptText.empty())
                    inlinePrompts.InsertOrAssign(id, promptText);
                if (!title.empty())
                    node.Parameters["title"] = title;
            }
            else if (type == "model-3d" || type == "animate-3d")
            {
                node = MakeNode(id, kGenerate3D, posX, posY);
                if (!assetPath.empty())
                    node.Parameters[kResult] = assetPath;
                if (!promptText.empty())
                    inlinePrompts.InsertOrAssign(id, promptText);
                if (!title.empty())
                    node.Parameters["title"] = title;
            }
            else if (type == "file" || type == "asset")
            {
                const std::string ext = LowerCaseExtension(PathFromUtf8(assetPath));
                if (!assetPath.empty() && IsImageExtension(ext))
                {
                    node = MakeNode(id, kReference, posX, posY);
                    node.Parameters[kFile] = assetPath;
                    if (!title.empty())
                        node.Parameters["title"] = title;
                }
                else
                {
                    continue;
                }
            }
            else
            {
                continue;
            }

            knownIds.Insert(id);
            imported.Nodes.push_back(std::move(node));
        }
    }

    auto addEdge = [&](const std::string& fromId, const std::string& toId, const std::string& explicitPort = {}) {
        if (!knownIds.Contains(fromId) || !knownIds.Contains(toId) || fromId == toId)
            return;
        const Graph::Node* source = imported.FindNode(fromId);
        const Graph::Node* target = imported.FindNode(toId);
        if (!source || !target)
            return;
        if (!IsGenerator(*target))
            return;
        const std::string targetPort = !explicitPort.empty()
                                           ? explicitPort
                                           : (source->TypeId == kPrompt ? std::string(kPromptPort) : std::string(kReferencePort));
        if (HasEdge(imported, fromId, toId, targetPort))
            return;
        Graph::Edge edge;
        edge.Id = fromId + "_to_" + toId + "_" + targetPort;
        edge.SourceNodeId = fromId;
        edge.SourcePortId = OutputPortForNode(*source);
        edge.TargetNodeId = toId;
        edge.TargetPortId = targetPort;
        imported.Links.push_back(std::move(edge));
    };

    if (auto edgesIt = board.find("edges"); edgesIt != board.end() && edgesIt->is_array())
    {
        for (const Json& omgEdge : *edgesIt)
        {
            if (!omgEdge.is_object())
                continue;
            addEdge(JsonString(omgEdge, "source"), JsonString(omgEdge, "target"));
        }
    }
    for (const auto& [targetId, sourceId] : promptSourceLinks)
        addEdge(sourceId, targetId, kPromptPort);
    for (const auto& [targetId, sourceId] : refSourceLinks)
        addEdge(sourceId, targetId, kReferencePort);

    // Synthesize Prompt nodes for media nodes that carried an inline prompt without an incoming prompt edge.
    for (const auto& [targetId, promptText] : inlinePrompts)
    {
        const bool alreadyWired = std::ranges::any_of(imported.Links, [&](const Graph::Edge& edge) {
            return edge.TargetNodeId == targetId && edge.TargetPortId == kPromptPort;
        });
        if (alreadyWired)
            continue;
        const Graph::Node* target = imported.FindNode(targetId);
        if (!target)
            continue;
        const std::string promptId = targetId + "_prompt";
        if (knownIds.Contains(promptId))
            continue;
        Graph::Node promptNode = MakeNode(promptId, kPrompt, target->PositionX - 320.0f, target->PositionY);
        promptNode.Parameters[kText] = promptText;
        knownIds.Insert(promptId);
        imported.Nodes.push_back(std::move(promptNode));
        addEdge(promptId, targetId, kPromptPort);
    }

    result.NodeCount = imported.Nodes.size();
    result.EdgeCount = imported.Links.size();
    outBoard = std::move(imported);
    return result;
}

std::string BuildOhMyGameBoardEditsJson(const Graph::Model& board,
                                        const std::filesystem::path& /*projectRoot*/)
{
    Json edits = Json::array();

    for (const Graph::Node& node : board.Nodes)
    {
        Json op = Json::object();
        op["op"] = "add";
        op["id"] = node.Id;
        op["position"] = {{"x", node.PositionX}, {"y", node.PositionY}};
        if (const std::string title = Parameter(node, "title"); !title.empty())
            op["title"] = title;

        Json data = Json::object();
        if (node.TypeId == kPrompt)
        {
            op["type"] = "text";
            data["text"] = Parameter(node, kText);
        }
        else if (node.TypeId == kReference)
        {
            op["type"] = "image";
            if (const std::string file = OutputParameter(node); !file.empty())
                data["path"] = file;
        }
        else if (node.TypeId == kGenerate)
        {
            op["type"] = "image";
            if (const std::string ratio = Parameter(node, kRatio); !ratio.empty())
                data["aspectRatio"] = ratio;
            if (const std::string file = OutputParameter(node); !file.empty())
                data["path"] = file;
        }
        else if (node.TypeId == kGenerateVideo)
        {
            op["type"] = "video";
            if (const std::string ratio = Parameter(node, kRatio); !ratio.empty())
                data["aspectRatio"] = ratio;
            if (const std::string file = OutputParameter(node); !file.empty())
                data["path"] = file;
        }
        else if (node.TypeId == kGenerate3D)
        {
            op["type"] = "model-3d";
            if (const std::string file = OutputParameter(node); !file.empty())
                data["path"] = file;
        }
        else
        {
            continue;
        }

        op["data"] = std::move(data);
        edits.push_back(std::move(op));
    }

    for (const Graph::Edge& edge : board.Links)
    {
        if (edge.SourceNodeId.empty() || edge.TargetNodeId.empty())
            continue;
        Json op = {
            {"op", "connect"},
            {"from", edge.SourceNodeId},
            {"to", edge.TargetNodeId},
        };
        if (!edge.TargetPortId.empty())
            op["input"] = edge.TargetPortId;
        edits.push_back(std::move(op));
    }

    return edits.dump();
}

OhMyGameBoardSyncResult PullOhMyGameBoard(const Editor::OhMyGame::Endpoint& endpoint,
                                          const std::filesystem::path& projectRoot,
                                          std::string_view boardId,
                                          Graph::Model& outBoard,
                                          const std::atomic<bool>* cancel)
{
    Json input = Json::object();
    if (!boardId.empty())
        input["board"] = boardId;

    const Editor::OhMyGame::CallResult call = Editor::OhMyGame::CallAndWait(
        endpoint, "canvas_board", input.dump(), projectRoot, /*approveYes=*/false, kBoardCallTimeout, cancel);
    if (!call.Ok)
    {
        OhMyGameBoardSyncResult failed;
        failed.Error = call.Cancelled ? "Pull cancelled."
                                      : (!call.ErrorMessage.empty() ? call.ErrorMessage
                                                                    : "Failed to read board from OhMyGame.");
        return failed;
    }
    return ImportOhMyGameBoardJson(call.DataJson, projectRoot, outBoard);
}

std::string PushOhMyGameBoard(const Editor::OhMyGame::Endpoint& endpoint,
                              const std::filesystem::path& projectRoot,
                              std::string_view boardId,
                              const Graph::Model& board,
                              const std::atomic<bool>* cancel)
{
    const std::string editsJson = BuildOhMyGameBoardEditsJson(board, projectRoot);
    const Json edits = Json::parse(editsJson, nullptr, false);
    if (!edits.is_array() || edits.empty())
        return "Add at least one node before pushing to OhMyGame.";

    Json input = {{"edits", edits}};
    if (!boardId.empty())
        input["board"] = boardId;

    const Editor::OhMyGame::CallResult call = Editor::OhMyGame::CallAndWait(
        endpoint, "canvas_edit", input.dump(), projectRoot, /*approveYes=*/false, kBoardCallTimeout, cancel);
    if (!call.Ok)
    {
        return call.Cancelled ? "Push cancelled."
                              : (!call.ErrorMessage.empty() ? call.ErrorMessage
                                                            : "Failed to push board to OhMyGame.");
    }
    return {};
}
} // namespace GameEngine::Editor::LucAi
