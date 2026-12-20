#include "CanvasBoardTransfer.h"

#include "Panels/LucAiCanvas/CanvasWorkflow/CanvasWorkflow.h"
#include "Panels/LucAiCanvas/Generation/CanvasImageGenerator.h"
#include "AssetCore/GUID.h"
#include "FileSystem/FileSystem.h"
#include "FileSystem/SharedFileRead.h"
#include "Image/ImageHeader.h"
#include "Types/Base64.h"
#include "Types/ByteBuffer.h"
#include "Types/FlatMap.h"
#include "Types/FlatSet.h"
#include "Types/PathUtils.h"
#include "Types/StringUtils.h"

namespace GameEngine::Editor::LucAi
{
namespace
{
constexpr auto kImages = "lucAiPortableImagesV1";
constexpr size_t kMaxDocumentBytes = 256u << 20;
using Replacements = FlatMap<std::string, std::string>;

FlatSet<std::string> BoardImages(const Graph::Model& graph)
{
    FlatSet<std::string> files;
    const auto add = [&files](const std::string& path) {
        if (!ImageMime(PathFromUtf8(path)).empty())
            files.Insert(path);
    };
    for (const auto& node : graph.Nodes)
    {
        if (node.TypeId == kAsset || node.TypeId == kReference)
            add(Parameter(node, kFile));
        if (node.TypeId == kReference || IsGenerator(node))
            add(OutputParameter(node));
        for (const auto& file : OutputTakes(node))
        {
            add(file);
            add(Parameter(node, "upscaleSource:" + file));
        }
    }
    return files;
}

bool IsBoardImage(const std::filesystem::path& path, std::span<const uint8_t> bytes)
{
    const auto format = Image::ReadImageFileFormat(bytes);
    const auto mime = ImageMime(path);
    // The pixel decoder handles PNG and JPEG. WebP travels in its original RIFF container.
    if (mime == "image/webp")
        return format == Image::ImageFileFormat::Webp;
    const auto header = Image::ReadImageHeader(bytes);
    return header.Valid && header.WithinDecoderLimits && ((mime == "image/png" && format == Image::ImageFileFormat::Png) ||
           (mime == "image/jpeg" && format == Image::ImageFileFormat::Jpeg));
}

Replacements ImportedPaths(const Graph::Model& model, const FlatSet<std::string>& files)
{
    Replacements paths;
    for (const auto& file : files)
        paths.InsertOrAssign(file, "Assets/LucAI/Generated/image-" + GUID::Generate().ToCompactString() +
                                   LowerCaseExtension(PathFromUtf8(file)));
    for (const auto& node : model.Nodes)
    {
        if (node.TypeId != kReference || Parameter(node, kReferenceVersion).empty())
            continue;
        const auto* imported = paths.Find(Parameter(node, kFile));
        if (imported && files.Contains(OutputParameter(node)))
        {
            const auto version = SharedReferenceVersionPath(PathFromUtf8(*imported), Parameter(node, kReferenceVersion));
            paths.InsertOrAssign(OutputParameter(node), PathToUtf8(version));
        }
    }
    return paths;
}

void RemapImage(Graph::GraphValue& field, const Replacements& paths)
{
    if (const auto* old = field.TryString())
        if (const auto* replacement = paths.Find(*old))
            field = *replacement;
}

void RemapBoard(Graph::Model& graph, const Replacements& paths)
{
    for (auto& node : graph.Nodes)
    {
        if (node.TypeId == kAsset || node.TypeId == kReference)
        {
            if (auto file = node.Parameters.find(kFile); file != node.Parameters.end())
                RemapImage(file->second, paths);
        }
        if (!IsGenerator(node))
            continue;
        for (const auto& take : OutputTakes(node))
        {
            const auto* moved = paths.Find(take);
            if (const auto original = Parameter(node, "upscaleSource:" + take); !original.empty())
            {
                const auto* before = paths.Find(original);
                node.Parameters.erase("upscaleSource:" + take);
                node.Parameters["upscaleSource:" + (moved ? *moved : take)] = before ? *before : original;
            }
            if (moved && TakeChecked(node, take))
            {
                node.Parameters.erase("checked:" + take);
                node.Parameters["checked:" + *moved] = true;
            }
        }
        for (const auto* key : {kResult, kActiveTake})
            if (auto field = node.Parameters.find(key); field != node.Parameters.end())
                RemapImage(field->second, paths);
        if (auto takes = node.Parameters.find(kTakes); takes != node.Parameters.end())
            if (auto* list = takes->second.TryList())
                for (auto& take : *list)
                    RemapImage(take, paths);
    }
}

struct ImportedFiles
{
    std::vector<std::filesystem::path> Files;
    ~ImportedFiles()
    {
        std::error_code error;
        for (const auto& file : Files)
            std::filesystem::remove(file, error);
    }
};
}

std::string ExportCanvasBoard(const Graph::Model& board, const std::filesystem::path& project,
                              const std::filesystem::path& destination)
{
    Graph::Model copy = board;
    auto& images = copy.Extensions[kImages].AsObject();
    images.clear();
    size_t remaining = kMaxDocumentBytes;
    for (const auto& file : BoardImages(board))
    {
        const auto path = ResolveCanvasOutput(project, PathFromUtf8(file));
        ByteBuffer bytes;
        if (path.empty() || !ReadFileBytesShared(path, bytes, remaining / 4 * 3) ||
            !IsBoardImage(path, {bytes.Data(), bytes.Size()}))
            return "Could not include " + file + ". Check the image and the 256 MiB board file limit.";
        auto encoded = Base64Encode(bytes.Data(), bytes.Size());
        remaining -= encoded.size();
        images[file] = std::move(encoded);
    }
    const auto document = Graph::ToJson(copy);
    if (document.size() > kMaxDocumentBytes)
        return "The exported board exceeds 256 MiB.";
    if (!FileSystem::ReplaceFileContents(destination, document))
        return "Could not write the exported board. Choose a writable folder.";
    return {};
}

std::string ImportCanvasBoard(const std::filesystem::path& source, const std::filesystem::path& project,
                              Graph::Model& board)
{
    Graph::Model imported;
    {
        ByteBuffer bytes;
        if (!ReadFileBytesShared(source, bytes, kMaxDocumentBytes) || bytes.Size() == 0 ||
            !Graph::FromJson({reinterpret_cast<const char*>(bytes.Data()), bytes.Size()}, imported) ||
            imported.KindId != kGraphKind)
            return "Choose an AI Board .graph file up to 256 MiB.";
    }
    const auto files = BoardImages(imported);
    const auto envelope = imported.Extensions.find(kImages);
    if (envelope == imported.Extensions.end())
    {
        for (const auto& file : files)
        {
            std::error_code error;
            if (!std::filesystem::is_regular_file(ResolveCanvasOutput(project, PathFromUtf8(file)), error))
                return "This graph has no embedded images. Use Export on the source Mac.";
        }
        board = std::move(imported);
        return {};
    }
    const auto* images = envelope->second.TryObject();
    if (!images || images->size() != files.Size())
        return "The portable board has an incomplete image list.";
    const auto paths = ImportedPaths(imported, files);
    ImportedFiles rollback;
    for (const auto& file : files)
    {
        const auto entry = images->find(file);
        if (entry == images->end() || !entry->second.TryString())
            return "The portable board is missing " + file + ".";
        const auto decoded = Base64Decode(*entry->second.TryString());
        if (!decoded || !IsBoardImage(PathFromUtf8(file), *decoded))
            return "Invalid embedded image: " + file;
        const auto target = ResolveCanvasAsset(project, PathFromUtf8(*paths.Find(file)));
        std::error_code error;
        if (target.empty() || std::filesystem::exists(target, error) || error)
            return "Could not create a new asset for " + file;
        std::filesystem::create_directories(target.parent_path(), error);
        if (error || !FileSystem::ReplaceFileContents(target, {reinterpret_cast<const char*>(decoded->data()), decoded->size()}))
            return "Could not write an imported image. Check project permissions.";
        rollback.Files.push_back(target);
    }
    imported.Extensions.erase(kImages);
    RemapBoard(imported, paths);
    board = std::move(imported);
    rollback.Files.clear();
    return {};
}
}
